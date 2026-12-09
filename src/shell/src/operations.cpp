#include "winbutler/shell/operations.h"

#include "registry.h"

#include <Windows.h>
#include <knownfolders.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <optional>
#include <sstream>
#include <string_view>
#include <vector>

namespace winbutler::shell {

namespace {

using internal::CreateRegistryKey;
using internal::DeleteRegistryTree;
using internal::DeleteRegistryValue;
using internal::JoinRegistryPath;
using internal::KeyExists;
using internal::NormalizeClsid;
using internal::RegistryKey;
using internal::RegistryValue;
using internal::WriteRegistryValue;

constexpr wchar_t kBlockedPath[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Blocked";
constexpr wchar_t kClassesPath[] = L"Software\\Classes";
constexpr char kBackupHeader[] = "WINBUTLER_CONTEXT_MENU_BACKUP_V1";
constexpr char kBatchHeader[] = "WINBUTLER_CONTEXT_MENU_BATCH_V1";

struct KeyRecord {
    std::wstring relativePath;
    std::vector<RegistryValue> values;
};

struct KeySnapshot {
    Hive hive = Hive::CurrentUser;
    std::wstring path;
    bool existed = false;
    std::vector<KeyRecord> keys;
};

struct ParsedBackup {
    std::string kind;
    std::string stableId;
    Hive hive = Hive::CurrentUser;
    std::wstring targetPath;
    bool existed = false;
    std::string originalHash;
    std::string expectedAfterHash;
    std::vector<KeyRecord> keys;
};

std::wstring Join(const std::wstring& left, const std::wstring& right) {
    return JoinRegistryPath(left, right);
}

HKEY RootHandle(Hive hive) {
    return hive == Hive::CurrentUser ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
}

bool ParseHivePath(
    const std::string& registryPath, Hive* hive, std::wstring* path, std::string* error) {
    if (registryPath.rfind("HKCU\\", 0) == 0) {
        *hive = Hive::CurrentUser;
        *path = ToWide(registryPath.substr(5));
        return true;
    }
    if (registryPath.rfind("HKLM\\", 0) == 0) {
        *hive = Hive::LocalMachine;
        *path = ToWide(registryPath.substr(5));
        return true;
    }
    if (error != nullptr) {
        *error = "菜单项没有可用的 HKCU/HKLM 注册表目标。";
    }
    return false;
}

bool IsSafeRelativePath(const std::wstring& path) {
    if (path.empty() || path.size() > 1024 || path.front() == L'\\' || path.back() == L'\\') {
        return false;
    }
    if (path.find(L"..") != std::wstring::npos) {
        return false;
    }
    for (const wchar_t ch : path) {
        if (ch < 0x20) {
            return false;
        }
    }
    return true;
}

bool IsAllowedTargetPath(const std::wstring& path) {
    if (!IsSafeRelativePath(path)) {
        return false;
    }
    if (path == kBlockedPath) {
        return true;
    }
    if (path.rfind(L"Software\\Classes\\", 0) != 0) {
        return false;
    }
    std::wstring lower = path;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    if (lower.find(L"\\clsid\\") != std::wstring::npos) {
        return false;
    }
    return lower.find(L"\\shell\\") != std::wstring::npos ||
        lower.find(L"\\shellex\\contextmenuhandlers\\") != std::wstring::npos;
}

std::wstring SceneRoot(MenuScene scene) {
    switch (scene) {
        case MenuScene::File:
            return L"*";
        case MenuScene::AllFilesystemObjects:
            return L"AllFilesystemObjects";
        case MenuScene::Directory:
            return L"Directory";
        case MenuScene::DirectoryBackground:
            return L"Directory\\Background";
        case MenuScene::Drive:
            return L"Drive";
        case MenuScene::Folder:
            return L"Folder";
        case MenuScene::DesktopBackground:
            return L"DesktopBackground";
        default:
            return {};
    }
}

std::vector<BYTE> WideBytes(const std::wstring& value) {
    const auto* begin = reinterpret_cast<const BYTE*>(value.data());
    return std::vector<BYTE>(begin, begin + value.size() * sizeof(wchar_t));
}

std::wstring BytesWide(const std::vector<BYTE>& bytes) {
    if (bytes.empty()) {
        return {};
    }
    return std::wstring(
        reinterpret_cast<const wchar_t*>(bytes.data()),
        bytes.size() / sizeof(wchar_t));
}

std::vector<BYTE> StringBytes(const std::string& value) {
    return std::vector<BYTE>(value.begin(), value.end());
}

std::string BytesString(const std::vector<BYTE>& value) {
    return std::string(value.begin(), value.end());
}

std::string Base64Encode(const std::vector<BYTE>& input) {
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string output;
    output.reserve(((input.size() + 2) / 3) * 4);
    for (std::size_t index = 0; index < input.size(); index += 3) {
        const std::size_t remaining = input.size() - index;
        const unsigned int a = input[index];
        const unsigned int b = remaining > 1 ? input[index + 1] : 0;
        const unsigned int c = remaining > 2 ? input[index + 2] : 0;
        output.push_back(alphabet[(a >> 2) & 0x3f]);
        output.push_back(alphabet[((a & 0x03) << 4) | ((b >> 4) & 0x0f)]);
        output.push_back(remaining > 1 ? alphabet[((b & 0x0f) << 2) | ((c >> 6) & 0x03)] : '=');
        output.push_back(remaining > 2 ? alphabet[c & 0x3f] : '=');
    }
    return output;
}

std::vector<BYTE> Base64Decode(std::string_view input) {
    static const std::string alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<BYTE> output;
    int bits = 0;
    int accumulator = 0;
    for (const char ch : input) {
        if (ch == '=') {
            break;
        }
        const std::size_t value = alphabet.find(ch);
        if (value == std::string::npos) {
            continue;
        }
        accumulator = (accumulator << 6) | static_cast<int>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            output.push_back(static_cast<BYTE>((accumulator >> bits) & 0xff));
        }
    }
    return output;
}

std::string HexEncode(const std::vector<BYTE>& data) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(data.size() * 2);
    for (const BYTE byte : data) {
        result.push_back(digits[(byte >> 4) & 0x0f]);
        result.push_back(digits[byte & 0x0f]);
    }
    return result;
}

std::vector<BYTE> HexDecode(std::string_view data) {
    std::vector<BYTE> result;
    result.reserve(data.size() / 2);
    auto nibble = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') {
            return ch - '0';
        }
        if (ch >= 'a' && ch <= 'f') {
            return ch - 'a' + 10;
        }
        if (ch >= 'A' && ch <= 'F') {
            return ch - 'A' + 10;
        }
        return -1;
    };
    for (std::size_t index = 0; index + 1 < data.size(); index += 2) {
        const int high = nibble(data[index]);
        const int low = nibble(data[index + 1]);
        if (high < 0 || low < 0) {
            return {};
        }
        result.push_back(static_cast<BYTE>((high << 4) | low));
    }
    return result;
}

std::string KeyToken(const std::wstring& relativePath) {
    return relativePath.empty() ? "-" : Base64Encode(WideBytes(relativePath));
}

std::wstring KeyTokenValue(const std::string& token) {
    return token == "-" ? std::wstring{} : BytesWide(Base64Decode(token));
}

void CaptureKeyTree(
    HKEY root,
    const std::wstring& path,
    const std::wstring& relativePath,
    KeySnapshot& snapshot,
    int depth) {
    if (depth > 12) {
        return;
    }
    const RegistryKey key = RegistryKey::OpenRead(root, path);
    if (!key.valid()) {
        return;
    }
    if (relativePath.empty()) {
        snapshot.existed = true;
    }
    KeyRecord record;
    record.relativePath = relativePath;
    record.values = key.Values();
    std::sort(record.values.begin(), record.values.end(), [](const RegistryValue& left, const RegistryValue& right) {
        if (left.name != right.name) {
            return left.name < right.name;
        }
        return left.type < right.type;
    });
    snapshot.keys.push_back(std::move(record));
    for (const std::wstring& child : key.Subkeys()) {
        CaptureKeyTree(root, Join(path, child), relativePath.empty() ? child : Join(relativePath, child), snapshot, depth + 1);
    }
}

KeySnapshot CaptureSnapshot(Hive hive, const std::wstring& path) {
    KeySnapshot snapshot;
    snapshot.hive = hive;
    snapshot.path = path;
    CaptureKeyTree(RootHandle(hive), path, L"", snapshot, 0);
    return snapshot;
}

void MixHash(std::uint64_t* hash, const void* data, std::size_t size) {
    const auto* bytes = static_cast<const BYTE*>(data);
    for (std::size_t index = 0; index < size; ++index) {
        *hash ^= bytes[index];
        *hash *= 1099511628211ull;
    }
}

std::uint64_t HashSnapshot(const KeySnapshot& snapshot) {
    if (!snapshot.existed) {
        return 0;
    }
    std::uint64_t hash = 1469598103934665603ull;
    auto keys = snapshot.keys;
    std::sort(keys.begin(), keys.end(), [](const KeyRecord& left, const KeyRecord& right) {
        return left.relativePath < right.relativePath;
    });
    for (const KeyRecord& key : keys) {
        MixHash(&hash, L"K", sizeof(wchar_t));
        MixHash(&hash, key.relativePath.data(), key.relativePath.size() * sizeof(wchar_t));
        auto values = key.values;
        std::sort(values.begin(), values.end(), [](const RegistryValue& left, const RegistryValue& right) {
            if (left.name != right.name) {
                return left.name < right.name;
            }
            return left.type < right.type;
        });
        for (const RegistryValue& value : values) {
            MixHash(&hash, L"V", sizeof(wchar_t));
            MixHash(&hash, value.name.data(), value.name.size() * sizeof(wchar_t));
            MixHash(&hash, &value.type, sizeof(value.type));
            if (!value.data.empty()) {
                MixHash(&hash, value.data.data(), value.data.size());
            }
        }
    }
    return hash;
}

std::string HashText(const KeySnapshot& snapshot) {
    std::ostringstream output;
    output << std::hex << std::setw(16) << std::setfill('0') << HashSnapshot(snapshot);
    return output.str();
}

std::string HashText(std::uint64_t hash) {
    std::ostringstream output;
    output << std::hex << std::setw(16) << std::setfill('0') << hash;
    return output.str();
}

bool ValueMatches(const RegistryValue& actual, const ContextMenuValueChange& expected) {
    return actual.type == expected.type && actual.data == expected.data;
}

std::optional<RegistryValue> FindValue(
    const std::vector<RegistryValue>& values, const std::wstring& name) {
    const auto found = std::find_if(values.begin(), values.end(), [&](const RegistryValue& value) {
        return value.name == name;
    });
    return found == values.end() ? std::nullopt : std::optional<RegistryValue>(*found);
}

bool RestoreSnapshot(const KeySnapshot& snapshot, std::string* error) {
    const LSTATUS deleteStatus = DeleteRegistryTree(RootHandle(snapshot.hive), snapshot.path);
    if (deleteStatus != ERROR_SUCCESS && deleteStatus != ERROR_FILE_NOT_FOUND &&
        deleteStatus != ERROR_PATH_NOT_FOUND) {
        if (error != nullptr) {
            *error = "无法清理目标注册表项，Win32 错误 " + std::to_string(deleteStatus);
        }
        return false;
    }
    if (!snapshot.existed) {
        return true;
    }

    HKEY root = nullptr;
    LSTATUS status = CreateRegistryKey(RootHandle(snapshot.hive), snapshot.path, &root);
    if (root != nullptr) {
        RegCloseKey(root);
    }
    if (status != ERROR_SUCCESS) {
        if (error != nullptr) {
            *error = "无法重建目标注册表项，Win32 错误 " + std::to_string(status);
        }
        return false;
    }
    for (const KeyRecord& key : snapshot.keys) {
        const std::wstring path = key.relativePath.empty() ? snapshot.path : Join(snapshot.path, key.relativePath);
        HKEY handle = nullptr;
        status = CreateRegistryKey(RootHandle(snapshot.hive), path, &handle);
        if (handle != nullptr) {
            RegCloseKey(handle);
        }
        if (status != ERROR_SUCCESS) {
            if (error != nullptr) {
                *error = "无法重建注册表子项，Win32 错误 " + std::to_string(status);
            }
            return false;
        }
        for (const RegistryValue& value : key.values) {
            status = WriteRegistryValue(
                RootHandle(snapshot.hive), path, value.name, value.type, value.data);
            if (status != ERROR_SUCCESS) {
                if (error != nullptr) {
                    *error = "无法恢复注册表值，Win32 错误 " + std::to_string(status);
                }
                return false;
            }
        }
    }
    return true;
}

std::wstring BackupDirectory() {
    PWSTR localAppData = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &localAppData))) {
        std::wstring result = JoinRegistryPath(localAppData, L"WinButler\\backups");
        CoTaskMemFree(localAppData);
        std::error_code error;
        std::filesystem::create_directories(result, error);
        return result;
    }
    return {};
}

std::uint64_t HashWideForBackup(const std::wstring& value) {
    std::uint64_t hash = 1469598103934665603ull;
    for (const wchar_t ch : value) {
        hash ^= static_cast<unsigned char>(ch & 0xff);
        hash *= 1099511628211ull;
        hash ^= static_cast<unsigned char>((ch >> 8) & 0xff);
        hash *= 1099511628211ull;
    }
    return hash;
}

std::string MakeBackupPath(const std::string& stableId) {
    const std::wstring directory = BackupDirectory();
    if (directory.empty()) {
        return {};
    }
    static std::atomic<std::uint64_t> sequence{0};
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    std::ostringstream hash;
    hash << std::hex << std::setw(16) << std::setfill('0') << HashWideForBackup(ToWide(stableId));
    const std::wstring file =
        L"context-menu-" + std::to_wstring(now) + L"-" + std::to_wstring(sequence.fetch_add(1)) +
        L"-" + ToWide(hash.str()) + L".wbcm";
    return ToUtf8(std::filesystem::path(directory) / file);
}

std::string MakeBatchManifestPath() {
    const std::wstring directory = BackupDirectory();
    if (directory.empty()) {
        return {};
    }
    static std::atomic<std::uint64_t> sequence{0};
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const std::wstring file =
        L"context-menu-batch-" + std::to_wstring(now) + L"-" +
        std::to_wstring(sequence.fetch_add(1)) + L".wbcmb";
    return ToUtf8(std::filesystem::path(directory) / file);
}

bool WriteBatchManifest(
    const std::string& manifestPath,
    const std::vector<std::string>& backupPaths,
    std::string* error) {
    if (manifestPath.empty() || backupPaths.empty()) {
        if (error != nullptr) {
            *error = "批次清单缺少备份路径。";
        }
        return false;
    }
    std::ofstream stream(std::filesystem::path(ToWide(manifestPath)), std::ios::binary | std::ios::trunc);
    if (!stream) {
        if (error != nullptr) {
            *error = "无法创建批次清单文件。";
        }
        return false;
    }
    const auto created = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    stream << kBatchHeader << '\n';
    stream << "created " << created << '\n';
    stream << "count " << backupPaths.size() << '\n';
    for (const std::string& path : backupPaths) {
        stream << "backup " << Base64Encode(StringBytes(path)) << '\n';
    }
    if (!stream) {
        if (error != nullptr) {
            *error = "写入批次清单失败。";
        }
        return false;
    }
    return true;
}

bool ReadBatchManifest(
    const std::string& manifestPath,
    std::vector<std::string>* backupPaths,
    std::string* error) {
    std::ifstream stream(std::filesystem::path(ToWide(manifestPath)), std::ios::binary);
    if (!stream) {
        if (error != nullptr) {
            *error = "批次清单不存在或无法读取。";
        }
        return false;
    }
    std::string header;
    if (!std::getline(stream, header) || header != kBatchHeader) {
        if (error != nullptr) {
            *error = "批次清单格式不受支持。";
        }
        return false;
    }
    backupPaths->clear();
    std::string line;
    while (std::getline(stream, line)) {
        std::istringstream parts(line);
        std::string tag;
        parts >> tag;
        if (tag == "backup") {
            std::string encoded;
            parts >> encoded;
            const std::string path = BytesString(Base64Decode(encoded));
            if (!path.empty()) {
                backupPaths->push_back(path);
            }
        }
    }
    if (backupPaths->empty()) {
        if (error != nullptr) {
            *error = "批次清单不包含可恢复的备份。";
        }
        return false;
    }
    return true;
}

std::string JsonEscape(const std::string& value) {
    std::string result;
    result.reserve(value.size() + 8);
    for (const char ch : value) {
        switch (ch) {
            case '\\':
                result += "\\\\";
                break;
            case '"':
                result += "\\\"";
                break;
            case '\n':
                result += "\\n";
                break;
            case '\r':
                result += "\\r";
                break;
            case '\t':
                result += "\\t";
                break;
            default:
                result.push_back(ch);
                break;
        }
    }
    return result;
}

bool AppendAuditLog(
    const char* action,
    const std::string& manifestPath,
    std::size_t count,
    bool ok,
    const std::string& message,
    std::string* error) {
    const std::wstring backupDirectory = BackupDirectory();
    if (backupDirectory.empty()) {
        if (error != nullptr) {
            *error = "无法确定本地审计日志目录。";
        }
        return false;
    }
    const std::filesystem::path logDirectory =
        std::filesystem::path(backupDirectory).parent_path() / L"logs";
    std::error_code filesystemError;
    std::filesystem::create_directories(logDirectory, filesystemError);
    if (filesystemError) {
        if (error != nullptr) {
            *error = "无法创建本地审计日志目录。";
        }
        return false;
    }
    std::ofstream stream(logDirectory / L"audit.jsonl", std::ios::binary | std::ios::app);
    if (!stream) {
        if (error != nullptr) {
            *error = "无法写入本地审计日志。";
        }
        return false;
    }
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    stream << "{\"time\":" << now
           << ",\"action\":\"" << JsonEscape(action)
           << "\",\"manifest\":\"" << JsonEscape(manifestPath)
           << "\",\"count\":" << count
           << ",\"ok\":" << (ok ? "true" : "false")
           << ",\"message\":\"" << JsonEscape(message)
           << "\"}\n";
    if (!stream) {
        if (error != nullptr) {
            *error = "写入本地审计日志失败。";
        }
        return false;
    }
    return true;
}

bool RollbackAppliedBackups(
    const std::vector<std::string>& backupPaths,
    std::string* error) {
    for (auto iterator = backupPaths.rbegin(); iterator != backupPaths.rend(); ++iterator) {
        const ContextMenuChangeResult restore = RestoreContextMenuBackup(*iterator);
        if (!restore.ok) {
            if (error != nullptr) {
                *error = "回滚批次时恢复 " + *iterator + " 失败：" + restore.message;
            }
            return false;
        }
    }
    return true;
}

bool WriteBackup(
    const ContextMenuChangePlan& plan,
    const KeySnapshot& snapshot,
    const std::string& expectedAfterHash,
    std::string* error) {
    if (plan.backupPath.empty()) {
        if (error != nullptr) {
            *error = "无法确定备份文件位置。";
        }
        return false;
    }
    std::ofstream stream(std::filesystem::path(ToWide(plan.backupPath)), std::ios::binary | std::ios::trunc);
    if (!stream) {
        if (error != nullptr) {
            *error = "无法创建注册表备份文件。";
        }
        return false;
    }
    stream << kBackupHeader << '\n';
    stream << "kind " << Base64Encode(StringBytes(ContextMenuOperationName(plan.kind))) << '\n';
    stream << "stableId " << Base64Encode(StringBytes(plan.stableId)) << '\n';
    stream << "hive " << (snapshot.hive == Hive::CurrentUser ? "HKCU" : "HKLM") << '\n';
    stream << "targetPath " << Base64Encode(WideBytes(snapshot.path)) << '\n';
    stream << "existed " << (snapshot.existed ? 1 : 0) << '\n';
    stream << "originalHash " << HashText(snapshot) << '\n';
    stream << "expectedAfterHash " << expectedAfterHash << '\n';
    for (const KeyRecord& key : snapshot.keys) {
        const std::string keyToken = KeyToken(key.relativePath);
        stream << "K " << keyToken << '\n';
        for (const RegistryValue& value : key.values) {
            stream << "V "
                   << keyToken << ' '
                   << Base64Encode(WideBytes(value.name)) << ' '
                   << value.type << ' '
                   << HexEncode(value.data) << '\n';
        }
    }
    if (!stream) {
        if (error != nullptr) {
            *error = "写入注册表备份文件失败。";
        }
        return false;
    }
    return true;
}

bool ReadBackup(const std::string& backupPath, ParsedBackup* backup, std::string* error) {
    std::ifstream stream(std::filesystem::path(ToWide(backupPath)), std::ios::binary);
    if (!stream) {
        if (error != nullptr) {
            *error = "备份文件不存在或无法读取。";
        }
        return false;
    }
    std::string header;
    if (!std::getline(stream, header) || header != kBackupHeader) {
        if (error != nullptr) {
            *error = "备份文件格式不受支持。";
        }
        return false;
    }
    *backup = {};
    std::string line;
    std::map<std::string, std::size_t> keyIndexes;
    while (std::getline(stream, line)) {
        std::istringstream parts(line);
        std::string tag;
        parts >> tag;
        if (tag == "kind") {
            std::string encoded;
            parts >> encoded;
            backup->kind = BytesString(Base64Decode(encoded));
        } else if (tag == "stableId") {
            std::string encoded;
            parts >> encoded;
            backup->stableId = BytesString(Base64Decode(encoded));
        } else if (tag == "hive") {
            std::string hive;
            parts >> hive;
            backup->hive = hive == "HKLM" ? Hive::LocalMachine : Hive::CurrentUser;
        } else if (tag == "targetPath") {
            std::string encoded;
            parts >> encoded;
            backup->targetPath = BytesWide(Base64Decode(encoded));
        } else if (tag == "existed") {
            parts >> backup->existed;
        } else if (tag == "originalHash") {
            parts >> backup->originalHash;
        } else if (tag == "expectedAfterHash") {
            parts >> backup->expectedAfterHash;
        } else if (tag == "K") {
            std::string encoded;
            parts >> encoded;
            KeyRecord record;
            record.relativePath = KeyTokenValue(encoded);
            backup->keys.push_back(std::move(record));
            keyIndexes[encoded] = backup->keys.size() - 1;
        } else if (tag == "V") {
            std::string keyEncoded;
            std::string nameEncoded;
            std::string typeText;
            std::string dataText;
            parts >> keyEncoded >> nameEncoded >> typeText >> dataText;
            if (keyIndexes.find(keyEncoded) == keyIndexes.end()) {
                continue;
            }
            RegistryValue value;
            value.name = BytesWide(Base64Decode(nameEncoded));
            value.type = static_cast<DWORD>(std::stoul(typeText));
            value.data = HexDecode(dataText);
            backup->keys[keyIndexes[keyEncoded]].values.push_back(std::move(value));
        }
    }
    if (backup->targetPath.empty()) {
        if (error != nullptr) {
            *error = "备份文件缺少目标注册表项。";
        }
        return false;
    }
    return true;
}

ContextMenuChangePlan BasePlan(
    const MenuItem& item,
    ContextMenuOperationKind kind,
    const std::string& title) {
    ContextMenuChangePlan plan;
    plan.kind = kind;
    plan.stableId = item.stableId;
    plan.title = title;
    plan.permission = "当前用户注册表，不需要管理员权限。";
    plan.recoveryPath = "执行前保存目标注册表树快照；失败自动回滚，成功后可在本地备份中恢复。";
    return plan;
}

bool FinishPlan(
    ContextMenuChangePlan* plan,
    Hive hive,
    const std::wstring& path,
    std::string* error) {
    if (!IsAllowedTargetPath(path)) {
        if (error != nullptr) {
            *error = "目标注册表路径不在本期允许的上下文菜单写入白名单中。";
        }
        return false;
    }
    const KeySnapshot snapshot = CaptureSnapshot(hive, path);
    plan->targetHive = HiveName(hive);
    plan->targetPath = ToUtf8(path);
    plan->target = plan->targetHive + "\\" + plan->targetPath;
    plan->targetExisted = snapshot.existed;
    plan->originalHash = HashText(snapshot);
    plan->snapshotSummary = snapshot.existed
        ? "目标注册表树存在，保存 " + std::to_string(snapshot.keys.size()) + " 个子项/键快照。"
        : "目标注册表项不存在；恢复时将删除新建的目标项。";
    plan->backupPath = MakeBackupPath(plan->stableId);
    plan->allowed = true;
    return true;
}

void AddValueChange(
    ContextMenuChangePlan* plan,
    const std::wstring& relativeKey,
    const std::wstring& valueName,
    DWORD type,
    const std::vector<BYTE>& data,
    const std::string& description) {
    plan->values.push_back({
        ToUtf8(relativeKey),
        ToUtf8(valueName),
        static_cast<std::uint32_t>(type),
        data,
        false,
    });
    plan->changes.push_back(description);
}

void AddRemoveValue(
    ContextMenuChangePlan* plan,
    const std::wstring& relativeKey,
    const std::wstring& valueName,
    const std::string& description) {
    plan->values.push_back({
        ToUtf8(relativeKey),
        ToUtf8(valueName),
        0,
        {},
        true,
    });
    plan->changes.push_back(description);
}

}  // namespace

std::string ContextMenuOperationName(ContextMenuOperationKind kind) {
    switch (kind) {
        case ContextMenuOperationKind::Enable:
            return "Enable";
        case ContextMenuOperationKind::Disable:
            return "Disable";
        case ContextMenuOperationKind::Edit:
            return "Edit";
        case ContextMenuOperationKind::Rename:
            return "Rename";
        case ContextMenuOperationKind::ChangeIcon:
            return "ChangeIcon";
        case ContextMenuOperationKind::EditCommand:
            return "EditCommand";
        case ContextMenuOperationKind::CreateCustom:
            return "CreateCustom";
        case ContextMenuOperationKind::DeleteOwned:
            return "DeleteOwned";
        case ContextMenuOperationKind::ExportBackup:
            return "ExportBackup";
        case ContextMenuOperationKind::RestoreBackup:
            return "RestoreBackup";
    }
    return "Unknown";
}

ContextMenuChangePlan PrepareContextMenuChange(
    const MenuItem& item,
    const ContextMenuOperationRequest& request) {
    std::string error;
    ContextMenuChangePlan plan = BasePlan(item, request.kind, ContextMenuOperationName(request.kind));
    Hive hive = item.hive;
    std::wstring target;

    switch (request.kind) {
        case ContextMenuOperationKind::Enable:
        case ContextMenuOperationKind::Disable: {
            if (item.kind == MenuItemKind::ShellVerb) {
                if (item.hive != Hive::CurrentUser) {
                    plan.error = "机器级 Shell 命令项需要管理员权限；本期不直接修改 HKLM。";
                    return plan;
                }
                target = ToWide(item.registryPath.substr(5));
                plan.title = request.kind == ContextMenuOperationKind::Disable
                    ? "禁用 Shell 命令项"
                    : "启用 Shell 命令项";
                plan.effect = request.kind == ContextMenuOperationKind::Disable
                    ? "设置 LegacyDisable；资源管理器刷新后隐藏该项。"
                    : "删除 LegacyDisable；资源管理器刷新后恢复该项。";
                if (request.kind == ContextMenuOperationKind::Disable) {
                    AddValueChange(
                        &plan,
                        L"",
                        L"LegacyDisable",
                        REG_SZ,
                        {0, 0},
                        "设置 LegacyDisable = REG_SZ 空字符串");
                } else {
                    AddRemoveValue(&plan, L"", L"LegacyDisable", "删除 LegacyDisable 注册表值");
                }
            } else if (item.kind == MenuItemKind::ContextMenuHandler ||
                       item.kind == MenuItemKind::PackagedComCommand) {
                if (NormalizeClsid(ToWide(item.clsid)).empty()) {
                    plan.error = "该扩展没有有效 CLSID，不能使用 Blocked 列表切换。";
                    return plan;
                }
                hive = Hive::CurrentUser;
                target = kBlockedPath;
                plan.title = request.kind == ContextMenuOperationKind::Disable
                    ? "禁用 Shell 扩展"
                    : "启用 Shell 扩展";
                plan.effect = request.kind == ContextMenuOperationKind::Disable
                    ? "在 HKCU Blocked 列表添加 CLSID；资源管理器重启后可能隐藏该扩展。"
                    : "从 HKCU Blocked 列表删除 CLSID；资源管理器重启后可能恢复该扩展。";
                if (request.kind == ContextMenuOperationKind::Disable) {
                    AddValueChange(
                        &plan,
                        L"",
                        ToWide(item.clsid),
                        REG_SZ,
                        {0, 0},
                        "设置 HKCU Blocked CLSID 值");
                } else {
                    AddRemoveValue(&plan, L"", ToWide(item.clsid), "删除 HKCU Blocked CLSID 值");
                }
            } else {
                plan.error = "该菜单来源本期只读，不能切换启用状态。";
                return plan;
            }
            break;
        }
        case ContextMenuOperationKind::Rename:
        case ContextMenuOperationKind::ChangeIcon:
        case ContextMenuOperationKind::EditCommand: {
            if (item.kind != MenuItemKind::ShellVerb || item.hive != Hive::CurrentUser) {
                plan.error = "仅当前用户 Shell 命令项支持改名、改图标和编辑命令。";
                return plan;
            }
            if (request.kind == ContextMenuOperationKind::EditCommand) {
                if (request.command.empty() || request.command.size() > 4096) {
                    plan.error = "命令不能为空且不能超过 4096 个 UTF-8 字节。";
                    return plan;
                }
                target = ToWide(item.registryPath.substr(5)) + L"\\command";
                plan.title = "编辑 Shell 命令";
                plan.effect = "修改 Command 默认值；不会执行命令。";
                AddValueChange(
                    &plan, L"", L"", REG_SZ, WideBytes(ToWide(request.command)), "设置 Command 默认值");
            } else {
                target = ToWide(item.registryPath.substr(5));
                if (request.kind == ContextMenuOperationKind::Rename) {
                    if (request.displayName.empty() || request.displayName.size() > 256) {
                        plan.error = "显示名称不能为空且不能超过 256 个 UTF-8 字节。";
                        return plan;
                    }
                    plan.title = "重命名 Shell 命令项";
                    plan.effect = "修改 MUIVerb；不会修改命令或注册表项名称。";
                    AddValueChange(
                        &plan,
                        L"",
                        L"MUIVerb",
                        REG_SZ,
                        WideBytes(ToWide(request.displayName)),
                        "设置 MUIVerb 显示名称");
                } else {
                    if (request.icon.empty() || request.icon.size() > 1024) {
                        plan.error = "图标位置不能为空且不能超过 1024 个 UTF-8 字节。";
                        return plan;
                    }
                    plan.title = "更改 Shell 命令图标";
                    plan.effect = "修改 Icon 值；资源管理器刷新后使用新图标。";
                    AddValueChange(
                        &plan,
                        L"",
                        L"Icon",
                        REG_SZ,
                        WideBytes(ToWide(request.icon)),
                        "设置 Icon 注册表值");
                }
            }
            break;
        }
        case ContextMenuOperationKind::Edit: {
            if (item.kind != MenuItemKind::ShellVerb || item.hive != Hive::CurrentUser) {
                plan.error = "仅当前用户 Shell 命令项支持编辑。";
                return plan;
            }
            if (request.displayName.empty() && request.icon.empty() && request.command.empty()) {
                plan.error = "编辑至少需要提供名称、图标或命令中的一项。";
                return plan;
            }
            if (!request.displayName.empty() && request.displayName.size() > 256) {
                plan.error = "显示名称不能超过 256 个 UTF-8 字节。";
                return plan;
            }
            if (request.icon.size() > 1024 || request.command.size() > 4096) {
                plan.error = "图标或命令超过允许长度。";
                return plan;
            }
            target = ToWide(item.registryPath.substr(5));
            plan.title = "编辑 Shell 命令项";
            plan.effect = "仅修改预览中列出的注册表值；不会执行命令。";
            if (!request.displayName.empty()) {
                AddValueChange(
                    &plan, L"", L"MUIVerb", REG_SZ, WideBytes(ToWide(request.displayName)), "修改显示名称");
            }
            if (!request.icon.empty()) {
                AddValueChange(
                    &plan, L"", L"Icon", REG_SZ, WideBytes(ToWide(request.icon)), "修改图标位置");
            }
            if (!request.command.empty()) {
                AddValueChange(
                    &plan,
                    L"command",
                    L"",
                    REG_SZ,
                    WideBytes(ToWide(request.command)),
                    "修改 Command 默认值");
            }
            break;
        }
        case ContextMenuOperationKind::CreateCustom: {
            const std::wstring sceneRoot = SceneRoot(request.scene);
            if (sceneRoot.empty()) {
                plan.error = "当前场景不支持自定义添加。";
                return plan;
            }
            if (request.displayName.empty() || request.displayName.size() > 256 ||
                request.command.empty() || request.command.size() > 4096) {
                plan.error = "自定义项需要有效显示名称和命令。";
                return plan;
            }
            const std::wstring keyName =
                L"WinButler." + std::to_wstring(GetTickCount64());
            target = Join(kClassesPath, sceneRoot + L"\\shell\\" + keyName);
            plan.title = "添加自定义 Shell 命令项";
            plan.effect = "创建 WinButler 自建项，仅保存名称、图标和命令文本，不执行命令。";
            AddValueChange(
                &plan, L"", L"MUIVerb", REG_SZ, WideBytes(ToWide(request.displayName)), "设置显示名称");
            AddValueChange(
                &plan, L"", L"WinButlerManaged", REG_SZ, WideBytes(L"1"), "写入 WinButler 管理标记");
            if (!request.icon.empty()) {
                AddValueChange(
                    &plan, L"", L"Icon", REG_SZ, WideBytes(ToWide(request.icon)), "设置图标位置");
            }
            AddValueChange(
                &plan,
                L"command",
                L"",
                REG_SZ,
                WideBytes(ToWide(request.command)),
                "创建 command 子项并设置命令文本");
            break;
        }
        case ContextMenuOperationKind::DeleteOwned: {
            if (item.kind != MenuItemKind::ShellVerb || item.hive != Hive::CurrentUser ||
                item.registryPath.find("\\shell\\WinButler.") == std::string::npos) {
                plan.error = "只允许删除 WinButler 自建且带管理标记的 Shell 命令项。";
                return plan;
            }
            target = ToWide(item.registryPath.substr(5));
            const RegistryKey key = RegistryKey::OpenRead(RootHandle(item.hive), target);
            if (!key.valid() || key.StringValue(L"WinButlerManaged").value_or(L"") != L"1") {
                plan.error = "目标项没有 WinButlerManaged 标记，不能删除。";
                return plan;
            }
            plan.title = "删除 WinButler 自建项";
            plan.effect = "删除整个 WinButler 自建注册表项；恢复备份可重建。";
            plan.deleteKey = true;
            plan.changes.push_back("删除目标注册表树");
            break;
        }
        case ContextMenuOperationKind::ExportBackup:
            if (item.registryPath.empty()) {
                plan.error = "文件系统来源没有注册表备份。";
                return plan;
            }
            if (!ParseHivePath(item.registryPath, &hive, &target, &error)) {
                plan.error = error;
                return plan;
            }
            plan.title = "导出注册表恢复备份";
            plan.effect = "只读取目标注册表树并写入本地备份文件，不修改系统。";
            plan.permission = "只读导出，不需要管理员权限。";
            break;
        case ContextMenuOperationKind::RestoreBackup:
            plan.error = "恢复操作必须使用已有备份文件。";
            return plan;
    }

    if (!FinishPlan(&plan, hive, target, &error)) {
        plan.error = error;
        return plan;
    }
    if (request.kind == ContextMenuOperationKind::ExportBackup) {
        plan.values.clear();
        plan.deleteKey = false;
        plan.expectedAfterHash = plan.originalHash;
    }
    return plan;
}

ContextMenuChangeResult ApplyContextMenuChange(const ContextMenuChangePlan& plan) {
    ContextMenuChangeResult result;
    result.backupPath = plan.backupPath;
    if (!plan.allowed) {
        result.message = plan.error.empty() ? "变更计划不可执行。" : plan.error;
        return result;
    }
    Hive hive = Hive::CurrentUser;
    if (plan.targetHive == "HKLM") {
        hive = Hive::LocalMachine;
    }
    const std::wstring target = ToWide(plan.targetPath);
    if (!IsAllowedTargetPath(target)) {
        result.message = "目标路径未通过写入白名单校验。";
        return result;
    }

    const KeySnapshot original = CaptureSnapshot(hive, target);
    if (HashText(original) != plan.originalHash) {
        result.message = "目标注册表在预览后发生变化，已中止写入；请重新扫描并预览。";
        return result;
    }
    std::string backupError;
    if (!WriteBackup(plan, original, plan.expectedAfterHash, &backupError)) {
        result.message = backupError;
        return result;
    }

    if (plan.kind == ContextMenuOperationKind::ExportBackup) {
        result.ok = true;
        result.message = "已导出恢复备份。";
        result.verification = "备份写入完成，未修改系统。";
        result.changes = plan.changes;
        return result;
    }

    if (plan.deleteKey) {
        const LSTATUS status = DeleteRegistryTree(RootHandle(hive), target);
        if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND && status != ERROR_PATH_NOT_FOUND) {
            result.message = "删除注册表项失败，Win32 错误 " + std::to_string(status);
            return result;
        }
    } else {
        for (const ContextMenuValueChange& change : plan.values) {
            const std::wstring relative = ToWide(change.relativeKey);
            const std::wstring path = relative.empty() ? target : Join(target, relative);
            if (change.remove && !KeyExists(RootHandle(hive), path)) {
                continue;
            }
            HKEY handle = nullptr;
            const LSTATUS createStatus = CreateRegistryKey(RootHandle(hive), path, &handle);
            if (handle != nullptr) {
                RegCloseKey(handle);
            }
            if (createStatus != ERROR_SUCCESS) {
                result.message = "创建目标注册表键失败，Win32 错误 " + std::to_string(createStatus);
                break;
            }
            const std::wstring name = ToWide(change.valueName);
            const LSTATUS status = change.remove
                ? DeleteRegistryValue(RootHandle(hive), path, name)
                : WriteRegistryValue(
                      RootHandle(hive),
                      path,
                      name,
                      static_cast<DWORD>(change.type),
                      change.data);
            if (status != ERROR_SUCCESS && !(change.remove && status == ERROR_FILE_NOT_FOUND)) {
                result.message = "写入注册表值失败，Win32 错误 " + std::to_string(status);
                break;
            }
        }
    }

    bool verified = result.message.empty();
    if (verified && plan.deleteKey) {
        verified = !KeyExists(RootHandle(hive), target);
    } else if (verified) {
        for (const ContextMenuValueChange& change : plan.values) {
            const std::wstring path = change.relativeKey.empty()
                ? target
                : Join(target, ToWide(change.relativeKey));
            const RegistryKey key = RegistryKey::OpenRead(RootHandle(hive), path);
            const auto actual = key.valid() ? FindValue(key.Values(), ToWide(change.valueName)) : std::nullopt;
            if (change.remove) {
                if (actual.has_value()) {
                    verified = false;
                    break;
                }
            } else if (!actual.has_value() || !ValueMatches(*actual, change)) {
                verified = false;
                break;
            }
        }
    }

    const KeySnapshot after = CaptureSnapshot(hive, target);
    if (!verified) {
        std::string rollbackError;
        const bool rolledBack = RestoreSnapshot(original, &rollbackError);
        result.rolledBack = rolledBack;
        result.message = rolledBack
            ? "写入后回读验证失败，已自动回滚。"
            : "写入后回读验证失败，自动回滚也失败：" + rollbackError;
        return result;
    }

    const std::string afterHash = HashText(after);
    std::string updateError;
    if (!WriteBackup(plan, original, afterHash, &updateError)) {
        std::string rollbackError;
        const bool rolledBack = RestoreSnapshot(original, &rollbackError);
        result.rolledBack = rolledBack;
        result.message = rolledBack
            ? "写入完成但备份验证信息保存失败，已自动回滚。"
            : "写入完成但备份验证信息保存失败，自动回滚也失败：" + rollbackError;
        return result;
    }
    result.ok = true;
    result.message = "写入完成并通过回读验证。";
    result.verification = "目标值已回读匹配，目标树哈希已写入备份。";
    result.changes = plan.changes;
    return result;
}

ContextMenuChangeResult RestoreContextMenuBackup(const std::string& backupPath) {
    ContextMenuChangeResult result;
    ParsedBackup backup;
    std::string error;
    if (!ReadBackup(backupPath, &backup, &error)) {
        result.message = error;
        return result;
    }
    if (backup.expectedAfterHash.size() != 16 ||
        !std::all_of(backup.expectedAfterHash.begin(), backup.expectedAfterHash.end(), [](char ch) {
            return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
        })) {
        result.message = "备份未包含完成后的树哈希，拒绝在无法确认外部变化时恢复。";
        return result;
    }
    const KeySnapshot current = CaptureSnapshot(backup.hive, backup.targetPath);
    if (!backup.expectedAfterHash.empty() && HashText(current) != backup.expectedAfterHash) {
        result.message = "备份对应的注册表项在写入后被其他程序修改，已拒绝恢复。";
        return result;
    }
    KeySnapshot original;
    original.hive = backup.hive;
    original.path = backup.targetPath;
    original.existed = backup.existed;
    original.keys = backup.keys;
    if (!RestoreSnapshot(original, &error)) {
        result.message = error;
        return result;
    }
    result.ok = true;
    result.backupPath = backupPath;
    result.message = "已从备份恢复原始注册表树。";
    result.verification = "恢复后重新读取目标树并确认存在性。";
    return result;
}

ContextMenuBatchResult ApplyContextMenuChangeBatch(
    const std::vector<ContextMenuChangePlan>& plans) {
    ContextMenuBatchResult result;
    if (plans.empty()) {
        result.message = "批次中没有可应用的更改。";
        return result;
    }
    for (const ContextMenuChangePlan& plan : plans) {
        if (plan.kind == ContextMenuOperationKind::ExportBackup ||
            plan.kind == ContextMenuOperationKind::RestoreBackup) {
            result.message = "导出和恢复操作不能加入写入批次。";
            return result;
        }
        if (!plan.allowed) {
            result.message = plan.error.empty() ? "批次包含不可执行的更改。" : plan.error;
            return result;
        }
    }

    std::vector<std::string> appliedBackups;
    for (const ContextMenuChangePlan& plan : plans) {
        const ContextMenuChangeResult applied = ApplyContextMenuChange(plan);
        if (!applied.ok) {
            std::string rollbackError;
            const bool rolledBack =
                appliedBackups.empty() || RollbackAppliedBackups(appliedBackups, &rollbackError);
            result.rolledBack = !appliedBackups.empty() && rolledBack;
            result.backupPaths = appliedBackups;
            result.message = applied.message;
            if (!appliedBackups.empty()) {
                result.message += rolledBack
                    ? " 已逆序回滚本批次先前成功的更改。"
                    : " 批次回滚失败：" + rollbackError;
            }
            return result;
        }
        if (!applied.backupPath.empty()) {
            appliedBackups.push_back(applied.backupPath);
        }
        result.changes.insert(
            result.changes.end(), applied.changes.begin(), applied.changes.end());
    }

    const std::string manifestPath = MakeBatchManifestPath();
    std::string manifestError;
    if (manifestPath.empty() || !WriteBatchManifest(manifestPath, appliedBackups, &manifestError)) {
        std::string rollbackError;
        const bool rolledBack = RollbackAppliedBackups(appliedBackups, &rollbackError);
        result.rolledBack = rolledBack;
        result.backupPaths = appliedBackups;
        result.message = manifestError.empty() ? "无法创建批次清单。" : manifestError;
        result.message += rolledBack
            ? " 已逆序回滚本批次更改。"
            : " 批次回滚失败：" + rollbackError;
        return result;
    }

    result.ok = true;
    result.manifestPath = manifestPath;
    result.backupPaths = appliedBackups;
    result.message = "批次写入完成并通过逐项回读验证。";
    result.verification = std::to_string(plans.size()) +
        " 项更改已提交，批次清单和逐项注册表树快照已保存。";
    std::string auditError;
    if (!AppendAuditLog(
            "apply-batch",
            manifestPath,
            plans.size(),
            true,
            result.message,
            &auditError)) {
        result.verification += " 审计日志写入失败：" + auditError;
    }
    return result;
}

ContextMenuBatchResult UndoContextMenuChangeBatch(const std::string& manifestPath) {
    ContextMenuBatchResult result;
    result.manifestPath = manifestPath;
    std::vector<std::string> backupPaths;
    std::string error;
    if (!ReadBatchManifest(manifestPath, &backupPaths, &error)) {
        result.message = error;
        return result;
    }
    result.backupPaths = backupPaths;
    for (auto iterator = backupPaths.rbegin(); iterator != backupPaths.rend(); ++iterator) {
        const ContextMenuChangeResult restored = RestoreContextMenuBackup(*iterator);
        if (!restored.ok) {
            result.message =
                "撤销批次时恢复 " + *iterator + " 失败：" + restored.message;
            std::string auditError;
            AppendAuditLog(
                "undo-batch",
                manifestPath,
                backupPaths.size(),
                false,
                result.message,
                &auditError);
            return result;
        }
        result.changes.push_back("恢复批次备份：" + *iterator);
    }
    result.ok = true;
    result.message = "已按逆序恢复上一批次的全部注册表树快照。";
    result.verification = "恢复前已校验每个目标的写入后哈希；外部修改会阻止自动恢复。";
    std::string auditError;
    if (!AppendAuditLog(
            "undo-batch",
            manifestPath,
            backupPaths.size(),
            true,
            result.message,
            &auditError)) {
        result.verification += " 审计日志写入失败：" + auditError;
    }
    return result;
}

std::string ExportContextMenuBackup(const MenuItem& item, std::string* error) {
    ContextMenuOperationRequest request;
    request.kind = ContextMenuOperationKind::ExportBackup;
    ContextMenuChangePlan plan = PrepareContextMenuChange(item, request);
    if (!plan.allowed) {
        if (error != nullptr) {
            *error = plan.error;
        }
        return {};
    }
    ContextMenuChangeResult result = ApplyContextMenuChange(plan);
    if (!result.ok) {
        if (error != nullptr) {
            *error = result.message;
        }
        return {};
    }
    return result.backupPath;
}

bool CopyTextToClipboard(const std::wstring& text) {
    if (!OpenClipboard(nullptr)) {
        return false;
    }
    EmptyClipboard();
    const std::size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (memory == nullptr) {
        CloseClipboard();
        return false;
    }
    void* destination = GlobalLock(memory);
    if (destination == nullptr) {
        GlobalFree(memory);
        CloseClipboard();
        return false;
    }
    std::memcpy(destination, text.c_str(), bytes);
    GlobalUnlock(memory);
    if (SetClipboardData(CF_UNICODETEXT, memory) == nullptr) {
        GlobalFree(memory);
        CloseClipboard();
        return false;
    }
    CloseClipboard();
    return true;
}

bool OpenRegistryLocation(const MenuItem& item, std::string* error) {
    if (item.registryPath.empty()) {
        if (error != nullptr) {
            *error = "该菜单项没有注册表位置。";
        }
        return false;
    }
    CopyTextToClipboard(ToWide(item.registryPath));
    const HINSTANCE launched = ShellExecuteW(
        nullptr, L"open", L"regedit.exe", nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(launched) <= 32) {
        if (error != nullptr) {
            *error = "无法启动注册表编辑器。";
        }
        return false;
    }
    if (error != nullptr) {
        *error = "注册表路径已复制；注册表编辑器已打开，可在地址栏粘贴路径。";
    }
    return true;
}

bool OpenItemFileLocation(const MenuItem& item, std::string* error) {
    std::wstring path = ToWide(item.sourcePath.empty() ? item.executablePath : item.sourcePath);
    if (path.empty()) {
        if (error != nullptr) {
            *error = "该菜单项没有可定位的文件或快捷方式。";
        }
        return false;
    }
    std::error_code filesystemError;
    if (!std::filesystem::exists(path, filesystemError)) {
        if (error != nullptr) {
            *error = "目标文件不存在：" + item.sourcePath;
        }
        return false;
    }
    if (std::filesystem::is_directory(path, filesystemError)) {
        const HINSTANCE launched = ShellExecuteW(
            nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(launched) <= 32) {
            if (error != nullptr) {
                *error = "无法打开目标文件夹。";
            }
            return false;
        }
        return true;
    }
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &pidl, 0, nullptr)) && pidl != nullptr) {
        const HRESULT result = SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
        CoTaskMemFree(pidl);
        if (SUCCEEDED(result)) {
            return true;
        }
    }
    const HINSTANCE launched = ShellExecuteW(
        nullptr, L"open", L"explorer.exe", (L"/select,\"" + path + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(launched) <= 32) {
        if (error != nullptr) {
            *error = "无法在资源管理器中定位目标文件。";
        }
        return false;
    }
    return true;
}

}  // namespace winbutler::shell
