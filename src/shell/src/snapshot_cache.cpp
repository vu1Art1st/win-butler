#include "winbutler/shell/snapshot_cache.h"

#include <Windows.h>
#include <shlobj.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string_view>
#include <vector>

namespace winbutler::shell {

namespace {

constexpr char kCacheMagic[] = "WBCMSNP1";
constexpr std::uint32_t kCacheFormatVersion = 1;
constexpr char kScannerVersion[] = "2026-11-29.pulse-phase-a";
constexpr std::uint64_t kMaxCacheBytes = 64ull * 1024ull * 1024ull;
constexpr std::uint32_t kMaxItems = 5000;
constexpr std::uint32_t kMaxDiagnostics = 10000;
constexpr std::uint32_t kMaxFeatures = 256;
constexpr std::uint32_t kMaxStrings = 4096;
constexpr std::uint32_t kMaxStringBytes = 1024 * 1024;
constexpr std::size_t kMaxFingerprintKeys = 60000;
constexpr std::size_t kMaxFingerprintValues = 600000;

class BinaryWriter {
public:
    void U8(std::uint8_t value) {
        bytes_.push_back(value);
    }

    void U32(std::uint32_t value) {
        const auto* begin = reinterpret_cast<const std::uint8_t*>(&value);
        bytes_.insert(bytes_.end(), begin, begin + sizeof(value));
    }

    void U64(std::uint64_t value) {
        const auto* begin = reinterpret_cast<const std::uint8_t*>(&value);
        bytes_.insert(bytes_.end(), begin, begin + sizeof(value));
    }

    void I32(std::int32_t value) {
        const auto* begin = reinterpret_cast<const std::uint8_t*>(&value);
        bytes_.insert(bytes_.end(), begin, begin + sizeof(value));
    }

    void Bool(bool value) {
        U8(value ? 1 : 0);
    }

    void String(const std::string& value) {
        const std::uint32_t size =
            static_cast<std::uint32_t>(std::min<std::size_t>(value.size(), kMaxStringBytes));
        U32(size);
        bytes_.insert(bytes_.end(), value.begin(), value.begin() + size);
    }

    const std::vector<std::uint8_t>& Bytes() const {
        return bytes_;
    }

private:
    std::vector<std::uint8_t> bytes_;
};

class BinaryReader {
public:
    explicit BinaryReader(const std::vector<std::uint8_t>& bytes) : bytes_(bytes) {}

    bool U8(std::uint8_t* value) {
        return Read(value, sizeof(*value));
    }

    bool U32(std::uint32_t* value) {
        return Read(value, sizeof(*value));
    }

    bool U64(std::uint64_t* value) {
        return Read(value, sizeof(*value));
    }

    bool I32(std::int32_t* value) {
        return Read(value, sizeof(*value));
    }

    bool Bool(bool* value) {
        std::uint8_t raw = 0;
        if (!U8(&raw) || raw > 1) {
            return false;
        }
        *value = raw != 0;
        return true;
    }

    bool String(std::string* value) {
        std::uint32_t size = 0;
        if (!U32(&size) || size > kMaxStringBytes || offset_ + size > bytes_.size()) {
            return false;
        }
        value->assign(
            reinterpret_cast<const char*>(bytes_.data() + offset_),
            static_cast<std::size_t>(size));
        offset_ += size;
        return true;
    }

    bool AtEnd() const {
        return offset_ == bytes_.size();
    }

private:
    bool Read(void* destination, std::size_t size) {
        if (offset_ + size > bytes_.size()) {
            return false;
        }
        std::memcpy(destination, bytes_.data() + offset_, size);
        offset_ += size;
        return true;
    }

    const std::vector<std::uint8_t>& bytes_;
    std::size_t offset_ = 0;
};

template <typename Enum>
void WriteEnum(BinaryWriter& writer, Enum value) {
    writer.U32(static_cast<std::uint32_t>(value));
}

template <typename Enum>
bool ReadEnum(BinaryReader& reader, Enum* value, std::uint32_t maximum) {
    std::uint32_t raw = 0;
    if (!reader.U32(&raw) || raw > maximum) {
        return false;
    }
    *value = static_cast<Enum>(raw);
    return true;
}

void WriteDiagnostic(BinaryWriter& writer, const Diagnostic& diagnostic) {
    writer.String(diagnostic.code);
    writer.String(diagnostic.message);
    WriteEnum(writer, diagnostic.severity);
    WriteEnum(writer, diagnostic.category);
}

bool ReadDiagnostic(BinaryReader& reader, Diagnostic* diagnostic) {
    return reader.String(&diagnostic->code) && reader.String(&diagnostic->message) &&
        ReadEnum(reader, &diagnostic->severity, 2) &&
        ReadEnum(reader, &diagnostic->category, 4);
}

void WriteStringVector(BinaryWriter& writer, const std::vector<std::string>& values) {
    const std::uint32_t count =
        static_cast<std::uint32_t>(std::min<std::size_t>(values.size(), kMaxStrings));
    writer.U32(count);
    for (std::uint32_t index = 0; index < count; ++index) {
        writer.String(values[index]);
    }
}

bool ReadStringVector(BinaryReader& reader, std::vector<std::string>* values) {
    std::uint32_t count = 0;
    if (!reader.U32(&count) || count > kMaxStrings) {
        return false;
    }
    values->clear();
    values->reserve(count);
    for (std::uint32_t index = 0; index < count; ++index) {
        std::string value;
        if (!reader.String(&value)) {
            return false;
        }
        values->push_back(std::move(value));
    }
    return true;
}

void WriteCapabilities(BinaryWriter& writer, const ItemCapabilities& capabilities) {
    writer.Bool(capabilities.canInspect);
    writer.Bool(capabilities.canEnable);
    writer.Bool(capabilities.canDisable);
    writer.Bool(capabilities.canEdit);
    writer.Bool(capabilities.canRename);
    writer.Bool(capabilities.canChangeIcon);
    writer.Bool(capabilities.canDelete);
    writer.Bool(capabilities.canReorder);
    writer.Bool(capabilities.canOpenRegistry);
    writer.Bool(capabilities.canOpenFile);
    writer.Bool(capabilities.canExportBackup);
    writer.Bool(capabilities.canRestoreBackup);
    writer.Bool(capabilities.requiresElevation);
    writer.Bool(capabilities.requiresExplorerRestart);
}

bool ReadCapabilities(BinaryReader& reader, ItemCapabilities* capabilities) {
    return reader.Bool(&capabilities->canInspect) &&
        reader.Bool(&capabilities->canEnable) &&
        reader.Bool(&capabilities->canDisable) &&
        reader.Bool(&capabilities->canEdit) &&
        reader.Bool(&capabilities->canRename) &&
        reader.Bool(&capabilities->canChangeIcon) &&
        reader.Bool(&capabilities->canDelete) &&
        reader.Bool(&capabilities->canReorder) &&
        reader.Bool(&capabilities->canOpenRegistry) &&
        reader.Bool(&capabilities->canOpenFile) &&
        reader.Bool(&capabilities->canExportBackup) &&
        reader.Bool(&capabilities->canRestoreBackup) &&
        reader.Bool(&capabilities->requiresElevation) &&
        reader.Bool(&capabilities->requiresExplorerRestart);
}

void WriteShellCapabilities(BinaryWriter& writer, const ShellCapabilities& capabilities) {
    writer.Bool(capabilities.canScanReadOnly);
    writer.Bool(capabilities.canSwitchMenuStyle);
    writer.Bool(capabilities.canModifyItems);
    writer.Bool(capabilities.canModifyCurrentUserItems);
    writer.Bool(capabilities.canModifyMachineItems);
    writer.Bool(capabilities.canCreateCustomItems);
    writer.Bool(capabilities.canDeleteOwnedItems);
    writer.Bool(capabilities.canExportBackup);
    writer.Bool(capabilities.canRestoreBackup);
    writer.Bool(capabilities.canOpenRegistry);
    writer.Bool(capabilities.canOpenFile);
    writer.Bool(capabilities.canRestartExplorer);
}

bool ReadShellCapabilities(BinaryReader& reader, ShellCapabilities* capabilities) {
    return reader.Bool(&capabilities->canScanReadOnly) &&
        reader.Bool(&capabilities->canSwitchMenuStyle) &&
        reader.Bool(&capabilities->canModifyItems) &&
        reader.Bool(&capabilities->canModifyCurrentUserItems) &&
        reader.Bool(&capabilities->canModifyMachineItems) &&
        reader.Bool(&capabilities->canCreateCustomItems) &&
        reader.Bool(&capabilities->canDeleteOwnedItems) &&
        reader.Bool(&capabilities->canExportBackup) &&
        reader.Bool(&capabilities->canRestoreBackup) &&
        reader.Bool(&capabilities->canOpenRegistry) &&
        reader.Bool(&capabilities->canOpenFile) &&
        reader.Bool(&capabilities->canRestartExplorer);
}

void WriteMenuItem(BinaryWriter& writer, const MenuItem& item) {
    writer.String(item.stableId);
    writer.String(item.displayName);
    WriteEnum(writer, item.scene);
    WriteEnum(writer, item.kind);
    WriteEnum(writer, item.category);
    WriteEnum(writer, item.friendlyNameSource);
    WriteEnum(writer, item.registrationView);
    WriteEnum(writer, item.supportStatus);
    writer.String(item.supportReason);
    WriteEnum(writer, item.hive);
    writer.String(item.registryPath);
    writer.String(item.sourcePath);
    writer.String(item.clsid);
    writer.String(item.handler);
    writer.String(item.packageFullName);
    writer.String(item.packageFamilyName);
    writer.String(item.executablePath);
    writer.String(item.command);
    writer.String(item.icon);
    writer.String(item.iconLocation);
    writer.String(item.iconSource);
    writer.String(item.iconPngPath);
    writer.String(item.publisher);
    writer.String(item.version);
    writer.String(item.extensionType);
    writer.String(item.parentStableId);
    writer.String(item.submenuSource);
    writer.I32(item.menuDepth);
    writer.Bool(item.hasSubmenu);
    WriteEnum(writer, item.state);
    writer.String(item.stateEvidence);
    WriteStringVector(writer, item.visibilityConditions);
    WriteStringVector(writer, item.rawRegistryData);
    writer.Bool(item.requiresElevation);
    WriteCapabilities(writer, item.capabilities);
    WriteStringVector(writer, item.itemTypes);
    writer.U32(static_cast<std::uint32_t>(
        std::min<std::size_t>(item.diagnostics.size(), kMaxDiagnostics)));
    const std::uint32_t diagnosticCount = static_cast<std::uint32_t>(
        std::min<std::size_t>(item.diagnostics.size(), kMaxDiagnostics));
    for (std::uint32_t index = 0; index < diagnosticCount; ++index) {
        WriteDiagnostic(writer, item.diagnostics[index]);
    }
}

bool ReadMenuItem(BinaryReader& reader, MenuItem* item) {
    if (!reader.String(&item->stableId) || !reader.String(&item->displayName) ||
        !ReadEnum(reader, &item->scene, 13) ||
        !ReadEnum(reader, &item->kind, 7) ||
        !ReadEnum(reader, &item->category, 2) ||
        !ReadEnum(reader, &item->friendlyNameSource, 14) ||
        !ReadEnum(reader, &item->registrationView, 4) ||
        !ReadEnum(reader, &item->supportStatus, 5) ||
        !reader.String(&item->supportReason) ||
        !ReadEnum(reader, &item->hive, 1) ||
        !reader.String(&item->registryPath) ||
        !reader.String(&item->sourcePath) ||
        !reader.String(&item->clsid) ||
        !reader.String(&item->handler) ||
        !reader.String(&item->packageFullName) ||
        !reader.String(&item->packageFamilyName) ||
        !reader.String(&item->executablePath) ||
        !reader.String(&item->command) ||
        !reader.String(&item->icon) ||
        !reader.String(&item->iconLocation) ||
        !reader.String(&item->iconSource) ||
        !reader.String(&item->iconPngPath) ||
        !reader.String(&item->publisher) ||
        !reader.String(&item->version) ||
        !reader.String(&item->extensionType) ||
        !reader.String(&item->parentStableId) ||
        !reader.String(&item->submenuSource) ||
        !reader.I32(&item->menuDepth) ||
        !reader.Bool(&item->hasSubmenu) ||
        !ReadEnum(reader, &item->state, 3) ||
        !reader.String(&item->stateEvidence) ||
        !ReadStringVector(reader, &item->visibilityConditions) ||
        !ReadStringVector(reader, &item->rawRegistryData) ||
        !reader.Bool(&item->requiresElevation) ||
        !ReadCapabilities(reader, &item->capabilities) ||
        !ReadStringVector(reader, &item->itemTypes)) {
        return false;
    }

    std::uint32_t diagnosticCount = 0;
    if (!reader.U32(&diagnosticCount) || diagnosticCount > kMaxDiagnostics) {
        return false;
    }
    item->diagnostics.clear();
    item->diagnostics.reserve(diagnosticCount);
    for (std::uint32_t index = 0; index < diagnosticCount; ++index) {
        Diagnostic diagnostic;
        if (!ReadDiagnostic(reader, &diagnostic)) {
            return false;
        }
        item->diagnostics.push_back(std::move(diagnostic));
    }
    return true;
}

void WriteFeature(BinaryWriter& writer, const ContextMenuFeature& feature) {
    writer.String(feature.id);
    writer.String(feature.name);
    WriteEnum(writer, feature.status);
    writer.String(feature.note);
}

bool ReadFeature(BinaryReader& reader, ContextMenuFeature* feature) {
    return reader.String(&feature->id) &&
        reader.String(&feature->name) &&
        ReadEnum(reader, &feature->status, 5) &&
        reader.String(&feature->note);
}

std::filesystem::path CachePath() {
    PWSTR localAppData = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &localAppData))) {
        return {};
    }
    std::filesystem::path path(localAppData);
    CoTaskMemFree(localAppData);
    return path / L"WinButler" / L"cache" / L"context-menu" / L"snapshot-v1.bin";
}

bool ReadFileBytes(const std::filesystem::path& path, std::vector<std::uint8_t>* bytes, std::string* error) {
    std::error_code filesystemError;
    const std::uintmax_t size = std::filesystem::file_size(path, filesystemError);
    if (filesystemError || size == 0 || size > kMaxCacheBytes) {
        if (error != nullptr) {
            *error = "扫描快照缓存不存在、为空或超过大小上限。";
        }
        return false;
    }
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        if (error != nullptr) {
            *error = "无法读取扫描快照缓存。";
        }
        return false;
    }
    bytes->resize(static_cast<std::size_t>(size));
    stream.read(reinterpret_cast<char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
    if (!stream) {
        if (error != nullptr) {
            *error = "扫描快照缓存读取不完整。";
        }
        return false;
    }
    return true;
}

void Mix(std::uint64_t* hash, const void* data, std::size_t size) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (std::size_t index = 0; index < size; ++index) {
        *hash ^= bytes[index];
        *hash *= 1099511628211ull;
    }
}

void MixWide(std::uint64_t* hash, const std::wstring& value) {
    Mix(hash, value.data(), value.size() * sizeof(wchar_t));
}

struct FingerprintBudget {
    std::size_t keys = 0;
    std::size_t values = 0;
    bool limited = false;
};

void FingerprintRegistryTree(
    HKEY root,
    const std::wstring& path,
    REGSAM view,
    int depth,
    std::uint64_t* hash,
    FingerprintBudget* budget) {
    if (depth > 12 || budget->keys >= kMaxFingerprintKeys) {
        budget->limited = true;
        return;
    }
    HKEY key = nullptr;
    const LSTATUS openStatus =
        RegOpenKeyExW(root, path.c_str(), 0, KEY_READ | view, &key);
    if (openStatus != ERROR_SUCCESS || key == nullptr) {
        Mix(hash, &openStatus, sizeof(openStatus));
        return;
    }

    ++budget->keys;
    MixWide(hash, path);
    FILETIME lastWrite{};
    DWORD subkeyCount = 0;
    DWORD maxSubkeyLength = 0;
    DWORD valueCount = 0;
    DWORD maxValueNameLength = 0;
    DWORD maxValueDataLength = 0;
    const LSTATUS infoStatus = RegQueryInfoKeyW(
        key,
        nullptr,
        nullptr,
        nullptr,
        &subkeyCount,
        &maxSubkeyLength,
        nullptr,
        &valueCount,
        &maxValueNameLength,
        &maxValueDataLength,
        nullptr,
        &lastWrite);
    Mix(hash, &infoStatus, sizeof(infoStatus));
    Mix(hash, &lastWrite, sizeof(lastWrite));

    if (maxValueNameLength > 0 && budget->values < kMaxFingerprintValues) {
        std::vector<wchar_t> name(maxValueNameLength + 2);
        for (DWORD index = 0; index < valueCount && budget->values < kMaxFingerprintValues; ++index) {
            DWORD nameLength = static_cast<DWORD>(name.size());
            DWORD type = 0;
            DWORD dataSize = std::min<DWORD>(maxValueDataLength, 64);
            std::vector<BYTE> data(std::max<DWORD>(dataSize, 1));
            LSTATUS status = RegEnumValueW(
                key,
                index,
                name.data(),
                &nameLength,
                nullptr,
                &type,
                data.data(),
                &dataSize);
            if (status == ERROR_MORE_DATA) {
                status = ERROR_SUCCESS;
                dataSize = static_cast<DWORD>(data.size());
            }
            Mix(hash, &status, sizeof(status));
            Mix(hash, name.data(), static_cast<std::size_t>(nameLength) * sizeof(wchar_t));
            Mix(hash, &type, sizeof(type));
            Mix(hash, &dataSize, sizeof(dataSize));
            if (status == ERROR_SUCCESS && dataSize > 0) {
                Mix(hash, data.data(), std::min<std::size_t>(dataSize, data.size()));
            }
            ++budget->values;
        }
    }

    if (maxSubkeyLength > 0) {
        std::vector<wchar_t> child(maxSubkeyLength + 2);
        for (DWORD index = 0; index < subkeyCount && budget->keys < kMaxFingerprintKeys; ++index) {
            DWORD childLength = static_cast<DWORD>(child.size());
            const LSTATUS status = RegEnumKeyExW(
                key,
                index,
                child.data(),
                &childLength,
                nullptr,
                nullptr,
                nullptr,
                nullptr);
            Mix(hash, &status, sizeof(status));
            if (status != ERROR_SUCCESS) {
                continue;
            }
            const std::wstring childPath =
                path.empty() ? std::wstring(child.data(), childLength)
                             : path + L"\\" + std::wstring(child.data(), childLength);
            FingerprintRegistryTree(root, childPath, view, depth + 1, hash, budget);
        }
    }
    RegCloseKey(key);
}

}  // namespace

bool LoadContextMenuSnapshotCache(ContextMenuSnapshotCache* cache, std::string* error) {
    if (cache == nullptr) {
        return false;
    }
    const std::filesystem::path path = CachePath();
    std::vector<std::uint8_t> bytes;
    if (path.empty() || !ReadFileBytes(path, &bytes, error)) {
        return false;
    }
    BinaryReader reader(bytes);
    std::string magic;
    std::uint32_t formatVersion = 0;
    std::string scannerVersion;
    if (!reader.String(&magic) || magic != kCacheMagic ||
        !reader.U32(&formatVersion) || formatVersion != kCacheFormatVersion ||
        !reader.String(&scannerVersion) || scannerVersion != kScannerVersion) {
        if (error != nullptr) {
            *error = "扫描快照缓存版本已过期。";
        }
        return false;
    }

    ContextMenuSnapshotCache loaded;
    if (!reader.U64(&loaded.fingerprint) || !reader.U64(&loaded.savedAtUnixSeconds)) {
        return false;
    }
    ScanResult& snapshot = loaded.snapshot;
    std::uint32_t itemCount = 0;
    std::uint32_t diagnosticCount = 0;
    std::uint32_t featureCount = 0;
    if (!reader.U32(&itemCount) || itemCount > kMaxItems ||
        !reader.U32(&diagnosticCount) || diagnosticCount > kMaxDiagnostics ||
        !reader.U32(&featureCount) || featureCount > kMaxFeatures) {
        return false;
    }
    snapshot.items.reserve(itemCount);
    for (std::uint32_t index = 0; index < itemCount; ++index) {
        MenuItem item;
        if (!ReadMenuItem(reader, &item)) {
            return false;
        }
        snapshot.items.push_back(std::move(item));
    }
    snapshot.diagnostics.reserve(diagnosticCount);
    for (std::uint32_t index = 0; index < diagnosticCount; ++index) {
        Diagnostic diagnostic;
        if (!ReadDiagnostic(reader, &diagnostic)) {
            return false;
        }
        snapshot.diagnostics.push_back(std::move(diagnostic));
    }
    snapshot.featureMatrix.reserve(featureCount);
    for (std::uint32_t index = 0; index < featureCount; ++index) {
        ContextMenuFeature feature;
        if (!ReadFeature(reader, &feature)) {
            return false;
        }
        snapshot.featureMatrix.push_back(std::move(feature));
    }
    if (!ReadEnum(reader, &snapshot.status, 3) ||
        !reader.U64(&snapshot.elapsedMilliseconds) ||
        !reader.U32(&snapshot.packageCandidates) ||
        !reader.U32(&snapshot.packagesWithContextMenus) ||
        !ReadEnum(reader, &snapshot.systemTheme, 2) ||
        !ReadEnum(reader, &snapshot.menuStyle.style, 3) ||
        !reader.Bool(&snapshot.menuStyle.primaryClassicOverridePresent) ||
        !reader.Bool(&snapshot.menuStyle.secondaryClassicOverridePresent) ||
        !reader.String(&snapshot.menuStyle.primaryClsid) ||
        !reader.String(&snapshot.menuStyle.secondaryClsid) ||
        !reader.String(&snapshot.menuStyle.evidence) ||
        !reader.Bool(&snapshot.menuStyle.changeRequiresExplorerRestart) ||
        !ReadShellCapabilities(reader, &snapshot.capabilities) ||
        !reader.AtEnd()) {
        return false;
    }
    *cache = std::move(loaded);
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

bool SaveContextMenuSnapshotCache(
    const ScanResult& snapshot,
    std::uint64_t fingerprint,
    std::string* error) {
    const std::filesystem::path path = CachePath();
    if (path.empty()) {
        if (error != nullptr) {
            *error = "无法确定本地缓存目录。";
        }
        return false;
    }
    std::error_code filesystemError;
    std::filesystem::create_directories(path.parent_path(), filesystemError);
    if (filesystemError) {
        if (error != nullptr) {
            *error = "无法创建本地缓存目录。";
        }
        return false;
    }

    BinaryWriter writer;
    writer.String(kCacheMagic);
    writer.U32(kCacheFormatVersion);
    writer.String(kScannerVersion);
    writer.U64(fingerprint);
    writer.U64(static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count()));
    const std::uint32_t itemCount =
        static_cast<std::uint32_t>(std::min<std::size_t>(snapshot.items.size(), kMaxItems));
    const std::uint32_t diagnosticCount = static_cast<std::uint32_t>(
        std::min<std::size_t>(snapshot.diagnostics.size(), kMaxDiagnostics));
    const std::uint32_t featureCount = static_cast<std::uint32_t>(
        std::min<std::size_t>(snapshot.featureMatrix.size(), kMaxFeatures));
    writer.U32(itemCount);
    writer.U32(diagnosticCount);
    writer.U32(featureCount);
    for (std::uint32_t index = 0; index < itemCount; ++index) {
        WriteMenuItem(writer, snapshot.items[index]);
    }
    for (std::uint32_t index = 0; index < diagnosticCount; ++index) {
        WriteDiagnostic(writer, snapshot.diagnostics[index]);
    }
    for (std::uint32_t index = 0; index < featureCount; ++index) {
        WriteFeature(writer, snapshot.featureMatrix[index]);
    }
    WriteEnum(writer, snapshot.status);
    writer.U64(snapshot.elapsedMilliseconds);
    writer.U32(static_cast<std::uint32_t>(std::min<std::size_t>(
        snapshot.packageCandidates, std::numeric_limits<std::uint32_t>::max())));
    writer.U32(static_cast<std::uint32_t>(std::min<std::size_t>(
        snapshot.packagesWithContextMenus, std::numeric_limits<std::uint32_t>::max())));
    WriteEnum(writer, snapshot.systemTheme);
    WriteEnum(writer, snapshot.menuStyle.style);
    writer.Bool(snapshot.menuStyle.primaryClassicOverridePresent);
    writer.Bool(snapshot.menuStyle.secondaryClassicOverridePresent);
    writer.String(snapshot.menuStyle.primaryClsid);
    writer.String(snapshot.menuStyle.secondaryClsid);
    writer.String(snapshot.menuStyle.evidence);
    writer.Bool(snapshot.menuStyle.changeRequiresExplorerRestart);
    WriteShellCapabilities(writer, snapshot.capabilities);

    const std::filesystem::path temporary =
        path.parent_path() /
        (path.filename().wstring() + L".tmp-" + std::to_wstring(GetCurrentProcessId()));
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        if (!stream) {
            if (error != nullptr) {
                *error = "无法创建扫描快照缓存临时文件。";
            }
            return false;
        }
        stream.write(
            reinterpret_cast<const char*>(writer.Bytes().data()),
            static_cast<std::streamsize>(writer.Bytes().size()));
        stream.flush();
        if (!stream) {
            stream.close();
            std::filesystem::remove(temporary, filesystemError);
            if (error != nullptr) {
                *error = "写入扫描快照缓存失败。";
            }
            return false;
        }
    }
    if (!MoveFileExW(
            temporary.c_str(),
            path.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::filesystem::remove(temporary, filesystemError);
        if (error != nullptr) {
            *error = "原子替换扫描快照缓存失败。";
        }
        return false;
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

bool DeleteContextMenuSnapshotCache(std::string* error) {
    const std::filesystem::path path = CachePath();
    if (path.empty()) {
        return true;
    }
    std::error_code filesystemError;
    std::filesystem::remove(path, filesystemError);
    if (filesystemError) {
        if (error != nullptr) {
            *error = "无法删除扫描快照缓存。";
        }
        return false;
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

std::uint64_t ComputeContextMenuSnapshotFingerprint(std::string* error) {
    std::uint64_t hash = 1469598103934665603ull;
    Mix(&hash, kScannerVersion, sizeof(kScannerVersion) - 1);
    constexpr std::array<std::wstring_view, 11> paths{{
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Blocked",
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved",
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts",
        L"Software\\Classes\\*",
        L"Software\\Classes\\AllFilesystemObjects",
        L"Software\\Classes\\Directory",
        L"Software\\Classes\\Drive",
        L"Software\\Classes\\Folder",
        L"Software\\Classes\\DesktopBackground",
        L"Software\\Classes\\SystemFileAssociations",
        L"Software\\Classes\\PackagedCom",
    }};
    FingerprintBudget budget;
    for (const HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        Mix(&hash, &root, sizeof(root));
        for (const std::wstring_view path : paths) {
            FingerprintRegistryTree(
                root,
                std::wstring(path),
                KEY_WOW64_64KEY,
                0,
                &hash,
                &budget);
            FingerprintRegistryTree(
                root,
                std::wstring(path),
                KEY_WOW64_32KEY,
                0,
                &hash,
                &budget);
        }
    }
    Mix(&hash, &budget.limited, sizeof(budget.limited));
    if (error != nullptr) {
        error->clear();
    }
    return hash;
}

}  // namespace winbutler::shell
