#include "winbutler/shell/catalog.h"

#include "manifest.h"
#include "registry.h"

#include <Windows.h>
#include <knownfolders.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>

namespace winbutler::shell {

namespace {

using internal::JoinRegistryPath;
using internal::KeyExists;
using internal::NormalizeClsid;
using internal::OpenReadStatus;
using internal::ParseContextMenuManifest;
using internal::ReadStringValue;
using internal::RegistryKey;
using internal::RegistryValue;
using internal::ValueExists;

constexpr wchar_t kClasses[] = L"Software\\Classes";
constexpr wchar_t kBlocked[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Blocked";
constexpr wchar_t kApproved[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved";
constexpr wchar_t kPackagedCom[] = L"Software\\Classes\\PackagedCom\\Package";
constexpr wchar_t kPersonalize[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
constexpr wchar_t kSystemFileAssociations[] = L"Software\\Classes\\SystemFileAssociations";
constexpr wchar_t kApplications[] = L"Software\\Classes\\Applications";
constexpr wchar_t kIeMenuExt[] = L"Software\\Microsoft\\Internet Explorer\\MenuExt";
constexpr wchar_t kPackageRepository[] =
    L"Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\PackageRepository\\Packages";

constexpr std::array<const wchar_t*, 2> kClassicMenuClsids{{
    L"{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}",
    L"{51668040-5e31-4023-bbe3-149163bd80f1}",
}};

struct SceneRoot {
    MenuScene scene;
    const wchar_t* relativePath;
};

constexpr std::array<SceneRoot, 7> kSceneRoots{{
    {MenuScene::File, L"*"},
    {MenuScene::AllFilesystemObjects, L"AllFilesystemObjects"},
    {MenuScene::Directory, L"Directory"},
    {MenuScene::DirectoryBackground, L"Directory\\Background"},
    {MenuScene::Drive, L"Drive"},
    {MenuScene::Folder, L"Folder"},
    {MenuScene::DesktopBackground, L"DesktopBackground"},
}};

constexpr std::array<Hive, 2> kHives{{Hive::CurrentUser, Hive::LocalMachine}};

HKEY RootHandle(Hive hive) {
    return hive == Hive::CurrentUser ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
}

std::wstring Join(const std::wstring& left, const std::wstring& right) {
    return JoinRegistryPath(left, right);
}

std::wstring TrimText(const std::wstring& value) {
    const auto first = std::find_if_not(value.begin(), value.end(), [](wchar_t ch) {
        return std::iswspace(ch) != 0;
    });
    const auto last = std::find_if_not(value.rbegin(), value.rend(), [](wchar_t ch) {
        return std::iswspace(ch) != 0;
    }).base();
    return first >= last ? std::wstring{} : std::wstring(first, last);
}

bool StartsWithInsensitive(const std::wstring& value, std::wstring_view prefix) {
    if (value.size() < prefix.size()) {
        return false;
    }
    for (std::size_t index = 0; index < prefix.size(); ++index) {
        if (std::towlower(value[index]) != std::towlower(prefix[index])) {
            return false;
        }
    }
    return true;
}

std::wstring ResolveShellString(const std::wstring& raw) {
    std::wstring value = TrimText(raw);
    if (value.empty()) {
        return {};
    }
    if (value.front() == L'@') {
        std::vector<wchar_t> buffer(4096);
        if (SUCCEEDED(SHLoadIndirectString(value.c_str(), buffer.data(), static_cast<UINT>(buffer.size()), nullptr))) {
            const std::wstring resolved = TrimText(buffer.data());
            if (!resolved.empty()) {
                return resolved;
            }
        }
    }
    return internal::ExpandEnvironment(value);
}

std::wstring ResolvePackageDisplayString(
    const std::wstring& packageFullName,
    const std::wstring& identityName,
    const std::wstring& raw) {
    std::wstring value = TrimText(raw);
    if (value.rfind(L"ms-resource:", 0) == 0 && !packageFullName.empty() && !identityName.empty()) {
        std::wstring resource = value.substr(12);
        std::wstring path = resource.rfind(L"Resources/", 0) == 0
            ? resource
            : L"Resources/" + resource;
        const std::wstring source =
            L"@{" + packageFullName + L"?ms-resource://" + identityName + L"/" + path + L"}";
        std::vector<wchar_t> buffer(4096);
        if (SUCCEEDED(SHLoadIndirectString(source.c_str(), buffer.data(), static_cast<UINT>(buffer.size()), nullptr))) {
            const std::wstring resolved = TrimText(buffer.data());
            if (!resolved.empty() && resolved.rfind(L"ms-resource:", 0) != 0) {
                return resolved;
            }
        }
    }
    return ResolveShellString(value);
}

std::wstring FileVersionString(const std::wstring& path, const wchar_t* field) {
    if (path.empty()) {
        return {};
    }
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
    if (size == 0) {
        return {};
    }
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data())) {
        return {};
    }

    struct Translation {
        WORD language;
        WORD codepage;
    };
    Translation* translation = nullptr;
    UINT translationBytes = 0;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translation), &translationBytes) ||
        translation == nullptr || translationBytes < sizeof(Translation)) {
        return {};
    }

    std::wostringstream query;
    query << L"\\StringFileInfo\\" << std::hex << std::setw(4) << std::setfill(L'0')
          << translation[0].language << std::setw(4) << translation[0].codepage << L"\\" << field;
    wchar_t* text = nullptr;
    UINT textBytes = 0;
    if (!VerQueryValueW(data.data(), query.str().c_str(), reinterpret_cast<void**>(&text), &textBytes) ||
        text == nullptr || textBytes == 0) {
        return {};
    }
    return TrimText(text);
}

std::wstring StripOuterQuotes(std::wstring value) {
    value = TrimText(value);
    if (value.size() >= 2 && value.front() == L'"' && value.back() == L'"') {
        return value.substr(1, value.size() - 2);
    }
    return value;
}

std::wstring ExecutableFromCommand(const std::wstring& command) {
    const std::wstring value = TrimText(command);
    if (value.empty()) {
        return {};
    }
    std::wstring executable;
    if (value.front() == L'"') {
        const std::size_t close = value.find(L'"', 1);
        if (close != std::wstring::npos) {
            executable = value.substr(1, close - 1);
        }
    } else {
        const std::size_t end = value.find_first_of(L" \t\r\n");
        executable = value.substr(0, end);
    }
    executable = StripOuterQuotes(internal::ExpandEnvironment(executable));
    if (executable.find(L'\\') == std::wstring::npos && executable.find(L'/') == std::wstring::npos) {
        std::vector<wchar_t> buffer(MAX_PATH);
        const DWORD length = SearchPathW(nullptr, executable.c_str(), nullptr, static_cast<DWORD>(buffer.size()), buffer.data(), nullptr);
        if (length > 0 && length < buffer.size()) {
            executable.assign(buffer.data(), length);
        }
    }
    return executable;
}

std::wstring FileNameText(const std::wstring& path) {
    if (path.empty()) {
        return {};
    }
    const std::filesystem::path value(path);
    std::wstring name = value.filename().wstring();
    if (name.empty()) {
        name = value.root_name().wstring();
    }
    return name;
}

struct ResolvedDisplayName {
    std::wstring value;
    FriendlyNameSource source = FriendlyNameSource::Unknown;
};

ResolvedDisplayName ResolvePreferredName(
    const std::wstring& preferred,
    FriendlyNameSource preferredSource,
    const std::wstring& secondary,
    FriendlyNameSource secondarySource,
    const std::wstring& executable,
    const std::wstring& genericFallback) {
    const std::wstring first = ResolveShellString(preferred);
    if (!first.empty()) {
        return {first, preferredSource};
    }
    const std::wstring second = ResolveShellString(secondary);
    if (!second.empty()) {
        return {second, secondarySource};
    }
    if (!executable.empty()) {
        const std::wstring description = FileVersionString(executable, L"FileDescription");
        if (!description.empty()) {
            return {description, FriendlyNameSource::CommandFileDescription};
        }
        const std::wstring fileName = FileNameText(executable);
        if (!fileName.empty()) {
            return {fileName, FriendlyNameSource::CommandFileName};
        }
    }
    return {genericFallback, FriendlyNameSource::Unknown};
}

std::wstring AssociatedTypeName(const std::wstring& extension) {
    if (extension.empty()) {
        return {};
    }
    DWORD length = 0;
    AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_FRIENDLYDOCNAME, extension.c_str(), nullptr, nullptr, &length);
    if (length == 0) {
        return {};
    }
    std::vector<wchar_t> buffer(length + 1);
    if (FAILED(AssocQueryStringW(
            ASSOCF_NONE, ASSOCSTR_FRIENDLYDOCNAME, extension.c_str(), nullptr, buffer.data(), &length))) {
        return {};
    }
    return TrimText(buffer.data());
}

std::wstring RegistryTypeName(DWORD type) {
    switch (type) {
        case REG_SZ:
            return L"REG_SZ";
        case REG_EXPAND_SZ:
            return L"REG_EXPAND_SZ";
        case REG_MULTI_SZ:
            return L"REG_MULTI_SZ";
        case REG_DWORD:
            return L"REG_DWORD";
        case REG_QWORD:
            return L"REG_QWORD";
        case REG_BINARY:
            return L"REG_BINARY";
        case REG_NONE:
            return L"REG_NONE";
        default:
            return L"REG_TYPE_" + std::to_wstring(type);
    }
}

std::string RegistryValueDataText(const RegistryValue& value) {
    if (value.data.empty()) {
        return {};
    }
    if (value.type == REG_SZ || value.type == REG_EXPAND_SZ || value.type == REG_MULTI_SZ) {
        const wchar_t* text = reinterpret_cast<const wchar_t*>(value.data.data());
        const std::size_t characters = value.data.size() / sizeof(wchar_t);
        std::wstring data(text, characters);
        while (!data.empty() && data.back() == L'\0') {
            data.pop_back();
        }
        if (value.type == REG_MULTI_SZ) {
            std::replace(data.begin(), data.end(), L'\0', L'|');
        }
        return ToUtf8(data);
    }
    if (value.type == REG_DWORD && value.data.size() >= sizeof(DWORD)) {
        DWORD number = 0;
        std::memcpy(&number, value.data.data(), sizeof(number));
        return std::to_string(number);
    }
    if (value.type == REG_QWORD && value.data.size() >= sizeof(ULONGLONG)) {
        ULONGLONG number = 0;
        std::memcpy(&number, value.data.data(), sizeof(number));
        return std::to_string(number);
    }
    std::ostringstream output;
    for (std::size_t index = 0; index < value.data.size(); ++index) {
        if (index != 0) {
            output << ' ';
        }
        output << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned int>(value.data[index]);
    }
    return output.str();
}

std::vector<std::string> RawRegistryValues(const RegistryKey& key) {
    std::vector<std::string> result;
    for (const RegistryValue& value : key.Values()) {
        const std::string name = value.name.empty() ? "(Default)" : ToUtf8(value.name);
        std::string line = name + " [" + ToUtf8(RegistryTypeName(value.type)) + "] = ";
        line += RegistryValueDataText(value);
        result.push_back(std::move(line));
    }
    std::sort(result.begin(), result.end());
    return result;
}

struct IconSpec {
    std::wstring path;
    int index = 0;
};

bool IsAppExecutionAliasPath(const std::wstring& path) {
    std::wstring lower = path;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return lower.find(L"\\appdata\\local\\microsoft\\windowsapps\\") != std::wstring::npos;
}

IconSpec ParseIconLocation(const std::wstring& raw) {
    std::wstring value = TrimText(raw);
    if (value.empty()) {
        return {};
    }
    if (value.size() >= 2 && value.front() == L'"' && value.back() == L'"') {
        value = value.substr(1, value.size() - 2);
    }
    const std::size_t comma = value.rfind(L',');
    if (comma != std::wstring::npos) {
        const std::wstring suffix = TrimText(value.substr(comma + 1));
        if (!suffix.empty() &&
            std::all_of(suffix.begin(), suffix.end(), [](wchar_t ch) { return std::iswdigit(ch) != 0; })) {
            value = value.substr(0, comma);
            try {
                return {StripOuterQuotes(internal::ExpandEnvironment(value)), std::stoi(suffix)};
            } catch (...) {
            }
        }
    }
    return {StripOuterQuotes(internal::ExpandEnvironment(value)), 0};
}

std::uint64_t HashWide(std::wstring_view value) {
    std::uint64_t hash = 1469598103934665603ull;
    for (const wchar_t ch : value) {
        const auto bytes = static_cast<std::uint16_t>(ch);
        hash ^= static_cast<unsigned char>(bytes & 0xffu);
        hash *= 1099511628211ull;
        hash ^= static_cast<unsigned char>((bytes >> 8u) & 0xffu);
        hash *= 1099511628211ull;
    }
    return hash;
}

class IconMaterializer {
public:
    IconMaterializer() {
        CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&factory_));
        PWSTR localAppData = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &localAppData))) {
            cacheDirectory_ = std::filesystem::path(localAppData) / L"WinButler" / L"cache" / L"icons";
            CoTaskMemFree(localAppData);
            std::error_code error;
            std::filesystem::create_directories(cacheDirectory_, error);
        }
    }

    std::string Materialize(const std::wstring& iconLocation, const std::wstring& fallbackPath) {
        if (cacheDirectory_.empty()) {
            return {};
        }
        IconSpec spec = ParseIconLocation(iconLocation);
        if (IsAppExecutionAliasPath(spec.path)) {
            spec.path.clear();
        }
        std::wstring safeFallback = fallbackPath;
        if (IsAppExecutionAliasPath(safeFallback)) {
            safeFallback.clear();
        }
        if (!spec.path.empty()) {
            const std::filesystem::path path(spec.path);
            std::wstring extension = path.extension().wstring();
            std::transform(extension.begin(), extension.end(), extension.begin(), [](wchar_t ch) {
                return static_cast<wchar_t>(std::towlower(ch));
            });
            if ((extension == L".png" || extension == L".jpg" || extension == L".jpeg") &&
                std::filesystem::exists(path)) {
                return ToUtf8(spec.path);
            }
        }

        const std::wstring key =
            L"v2|" + spec.path + L"|" + std::to_wstring(spec.index) + L"|" + safeFallback;
        const std::wstring cachePath = (cacheDirectory_ / (std::to_wstring(HashWide(key)) + L".png")).wstring();
        if (std::filesystem::exists(cachePath)) {
            return ToUtf8(cachePath);
        }
        if (!factory_) {
            return {};
        }

        HICON hIcon = nullptr;
        if (!spec.path.empty() && std::filesystem::exists(spec.path)) {
            HICON hSmall = nullptr;
            if (ExtractIconExW(spec.path.c_str(), spec.index, &hIcon, &hSmall, 1) == 0) {
                hIcon = nullptr;
            }
            if (hSmall != nullptr) {
                DestroyIcon(hSmall);
            }
        }
        if (hIcon == nullptr && !safeFallback.empty()) {
            SHFILEINFOW info{};
            if (SHGetFileInfoW(
                    safeFallback.c_str(),
                    0,
                    &info,
                    sizeof(info),
                    SHGFI_ICON | SHGFI_LARGEICON)) {
                hIcon = info.hIcon;
            }
        }
        if (hIcon == nullptr) {
            SHFILEINFOW info{};
            if (SHGetFileInfoW(
                    L"file.txt",
                    FILE_ATTRIBUTE_NORMAL,
                    &info,
                    sizeof(info),
                    SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES)) {
                hIcon = info.hIcon;
            }
        }
        if (hIcon == nullptr) {
            return {};
        }

        Microsoft::WRL::ComPtr<IWICBitmap> bitmap;
        HRESULT status = factory_->CreateBitmapFromHICON(hIcon, &bitmap);
        DestroyIcon(hIcon);
        if (FAILED(status)) {
            return {};
        }
        Microsoft::WRL::ComPtr<IWICStream> stream;
        status = factory_->CreateStream(&stream);
        if (FAILED(status)) {
            return {};
        }
        status = stream->InitializeFromFilename(cachePath.c_str(), GENERIC_WRITE);
        if (FAILED(status)) {
            return {};
        }
        Microsoft::WRL::ComPtr<IWICBitmapEncoder> encoder;
        status = factory_->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
        if (FAILED(status)) {
            return {};
        }
        status = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
        if (FAILED(status)) {
            return {};
        }
        Microsoft::WRL::ComPtr<IWICBitmapFrameEncode> frame;
        Microsoft::WRL::ComPtr<IPropertyBag2> properties;
        status = encoder->CreateNewFrame(&frame, &properties);
        if (FAILED(status)) {
            return {};
        }
        status = frame->Initialize(properties.Get());
        if (SUCCEEDED(status)) {
            status = frame->WriteSource(bitmap.Get(), nullptr);
        }
        if (SUCCEEDED(status)) {
            status = frame->Commit();
        }
        if (SUCCEEDED(status)) {
            status = encoder->Commit();
        }
        if (FAILED(status)) {
            std::error_code error;
            std::filesystem::remove(cachePath, error);
            return {};
        }
        return ToUtf8(cachePath);
    }

private:
    Microsoft::WRL::ComPtr<IWICImagingFactory> factory_;
    std::filesystem::path cacheDirectory_;
};

void ApplyCommonCapabilities(MenuItem& item) {
    item.capabilities.canOpenRegistry = !item.registryPath.empty();
    item.capabilities.canOpenFile = !item.executablePath.empty();
    item.capabilities.canExportBackup = item.capabilities.canOpenRegistry;
    item.capabilities.canRestoreBackup = false;
}

std::vector<ContextMenuFeature> BuildFeatureMatrix() {
    const bool iePresent = KeyExists(HKEY_CURRENT_USER, kIeMenuExt) || KeyExists(HKEY_LOCAL_MACHINE, kIeMenuExt);
    return {
        {"discover.core-scenes", "文件、文件夹、背景、驱动器扫描", FeatureStatus::Implemented,
         "按 HKCU/HKLM 分别保留实际注册来源和适用对象。"},
        {"discover.shell-verb", "Shell 命令项（Shell verb）", FeatureStatus::Implemented,
         "读取 MUIVerb、默认值、命令、图标、可见条件和原始注册值。"},
        {"discover.shellex", "经典 Shell 扩展", FeatureStatus::Implemented,
         "解析 ContextMenuHandlers、CLSID、COM 服务器、Approved/Blocked 证据。"},
        {"discover.packaged-com", "Windows 11 现代菜单 Packaged COM", FeatureStatus::Partial,
         "可发现并读取 Blocked 证据；当前 Windows API 无法确认资源管理器最终可见性，状态保持未知。"},
        {"discover.modern-ui-capture", "Windows 11 当前可见现代菜单捕获", FeatureStatus::Implemented,
         "用户确认并在 Explorer 打开菜单后，通过 Windows UI Automation 只读读取当前可见项；不点击或执行命令。"},
        {"discover.file-types", "文件类型与 ProgID 扩展", FeatureStatus::Implemented,
         "扫描 SystemFileAssociations、扩展名类和关联 ProgID 的 shell/ContextMenuHandlers。"},
        {"discover.new", "新建菜单（New）", FeatureStatus::Partial,
         "只读发现 ShellNew 注册项；新增、编辑和删除留待后续期。"},
        {"discover.send-to", "发送到（Send To）", FeatureStatus::Partial,
         "只读发现当前用户 SendTo 快捷方式；安全写入留待后续期。"},
        {"discover.open-with", "打开方式（Open With）", FeatureStatus::Partial,
         "只读发现 Applications 下的 Shell 命令项；文件类型关联编辑留待后续期。"},
        {"discover.winx", "WinX 菜单", FeatureStatus::Partial,
         "只读发现当前用户 WinX 快捷方式；快捷方式维护留待后续期。"},
        {"discover.ie", "Internet Explorer 菜单", iePresent ? FeatureStatus::Partial : FeatureStatus::NotApplicable,
         iePresent ? "系统仍保留 IE MenuExt，只读展示；写入未开放。" : "当前系统未发现 IE MenuExt 注册。"},
        {"manage.enable-disable", "启用、禁用", FeatureStatus::Implemented,
         "当前用户 Shell 命令项使用 LegacyDisable；Shell 扩展和 Packaged COM 使用 HKCU Blocked。现代菜单效果标记未知。"},
        {"manage.edit", "改名、改图标、编辑命令", FeatureStatus::Implemented,
         "仅对当前用户 Shell 命令项开放；先预览、备份、回读验证。"},
        {"manage.custom-add", "自定义添加", FeatureStatus::Implemented,
         "写入 HKCU\\Software\\Classes 下允许的场景，并带 WinButler 管理标记。"},
        {"manage.delete", "删除", FeatureStatus::Partial,
         "仅允许删除 WinButler 自建且带管理标记的项；未知或系统项不盲目删除。"},
        {"manage.export-restore", "导出备份与恢复", FeatureStatus::Implemented,
         "写入前保存精确注册表树快照；恢复前比较当前树，发现外部变化即中止。"},
        {"navigate.registry-file", "打开注册表项与文件位置", FeatureStatus::Partial,
         "文件位置通过 Shell 定位；Regedit 没有文档化路径参数，本期复制精确路径并打开注册表编辑器。"},
        {"ui.search-filter-details", "搜索、筛选、详情", FeatureStatus::Implemented,
         "真实扫描快照驱动，支持类别、场景、状态和诊断详情。"},
        {"style.switch", "Windows 11 菜单样式切换", FeatureStatus::Later,
         "按开发计划在第 3 期实现两个 CLSID 的检测、快照和恢复。"},
        {"manage.batch", "批量启用与禁用", FeatureStatus::Later,
         "第 2 期先完成单项事务；批量操作在审计与并发校验稳定后开放。"},
        {"manage.reorder", "任意调整菜单顺序", FeatureStatus::UnsupportedByApi,
         "Windows Shell 不提供可靠的跨来源排序 API；只读取 Position 等现有值。"},
        {"manage.system-delete", "永久删除系统或第三方项", FeatureStatus::UnsupportedByApi,
         "没有足够恢复保证，产品仅提供可逆隐藏；删除限制为 WinButler 自建项。"},
    };
}

void AddDiagnostic(
    ScanResult& result,
    std::string code,
    std::string message,
    DiagnosticSeverity severity = DiagnosticSeverity::Warning,
    DiagnosticCategory category = DiagnosticCategory::General) {
    result.diagnostics.push_back({std::move(code), std::move(message), severity, category});
}

void AddItemDiagnostic(
    MenuItem& item,
    std::string code,
    std::string message,
    DiagnosticSeverity severity = DiagnosticSeverity::Warning,
    DiagnosticCategory category = DiagnosticCategory::General) {
    item.diagnostics.push_back({std::move(code), std::move(message), severity, category});
}

void RecordReadAccessDiagnostics(ScanResult& result) {
    const std::array<std::pair<HKEY, std::wstring>, 8> roots{{
        {HKEY_CURRENT_USER, kClasses},
        {HKEY_LOCAL_MACHINE, kClasses},
        {HKEY_CURRENT_USER, kBlocked},
        {HKEY_LOCAL_MACHINE, kBlocked},
        {HKEY_CURRENT_USER, kApproved},
        {HKEY_LOCAL_MACHINE, kApproved},
        {HKEY_CURRENT_USER, kPackagedCom},
        {HKEY_LOCAL_MACHINE, kPackagedCom},
    }};
    for (const auto& [root, path] : roots) {
        const LSTATUS status = OpenReadStatus(root, path);
        if (status == ERROR_ACCESS_DENIED) {
            AddDiagnostic(
                result,
                "registry-access-denied",
                ToUtf8(path),
                DiagnosticSeverity::Error,
                DiagnosticCategory::Permission);
        }
    }
}

std::wstring DefaultValue(const RegistryKey& key) {
    return key.StringValue(nullptr).value_or(L"");
}

std::optional<std::string> BlockedEvidence(const std::wstring& clsid) {
    if (clsid.empty()) {
        return std::nullopt;
    }
    const std::wstring withoutBraces =
        (clsid.size() >= 2 && clsid.front() == L'{' && clsid.back() == L'}')
            ? clsid.substr(1, clsid.size() - 2)
            : clsid;
    for (const Hive hive : kHives) {
        if (ValueExists(RootHandle(hive), kBlocked, clsid.c_str()) ||
            ValueExists(RootHandle(hive), kBlocked, withoutBraces.c_str())) {
            return "Blocked（" + HiveName(hive) + "）";
        }
    }
    return std::nullopt;
}

std::wstring ApprovedName(const std::wstring& clsid) {
    if (clsid.empty()) {
        return {};
    }
    for (const Hive hive : kHives) {
        const auto value = ReadStringValue(RootHandle(hive), kApproved, clsid.c_str());
        if (value.has_value() && !value->empty()) {
            return *value;
        }
    }
    return {};
}

std::wstring ResolveComServer(const std::wstring& clsid) {
    if (clsid.empty()) {
        return {};
    }
    const std::wstring clsidRoot = Join(kClasses, L"CLSID\\" + clsid);
    const std::array<const wchar_t*, 2> serverKeys{{L"InprocServer32", L"LocalServer32"}};
    for (const Hive hive : kHives) {
        for (const wchar_t* serverKey : serverKeys) {
            const std::wstring path = Join(clsidRoot, serverKey);
            const auto value = ReadStringValue(RootHandle(hive), path, nullptr);
            if (value.has_value() && !value->empty()) {
                return internal::ExpandEnvironment(*value);
            }
        }
    }
    return {};
}

std::wstring PackageFamilyName(const std::wstring& packageFullName) {
    const std::size_t first = packageFullName.find(L'_');
    const std::size_t last = packageFullName.rfind(L'_');
    if (first == std::wstring::npos || last == std::wstring::npos || first == last) {
        return packageFullName;
    }
    return packageFullName.substr(0, first) + L"_" + packageFullName.substr(last + 1);
}

std::wstring PackageInstallLocation(const std::wstring& packageFullName) {
    const std::wstring repositoryPath = Join(kPackageRepository, packageFullName);
    auto location = ReadStringValue(HKEY_CLASSES_ROOT, repositoryPath, L"Path");
    if (location.has_value() && !location->empty()) {
        return *location;
    }
    for (const Hive hive : kHives) {
        location = ReadStringValue(RootHandle(hive), repositoryPath, L"Path");
        if (location.has_value() && !location->empty()) {
            return *location;
        }
    }
    return {};
}

SystemTheme ReadSystemTheme() {
    const RegistryKey personalize = RegistryKey::OpenRead(HKEY_CURRENT_USER, kPersonalize);
    if (!personalize.valid()) {
        return SystemTheme::Unknown;
    }
    const auto appsUseLightTheme = personalize.DwordValue(L"AppsUseLightTheme");
    if (!appsUseLightTheme.has_value()) {
        return SystemTheme::Unknown;
    }
    return *appsUseLightTheme == 0 ? SystemTheme::Dark : SystemTheme::Light;
}

MenuStyleSnapshot ReadMenuStyleSnapshot() {
    MenuStyleSnapshot snapshot;
    snapshot.primaryClsid = ToUtf8(kClassicMenuClsids[0]);
    snapshot.secondaryClsid = ToUtf8(kClassicMenuClsids[1]);
    snapshot.primaryClassicOverridePresent =
        KeyExists(HKEY_CURRENT_USER, Join(kClasses, L"CLSID\\" + std::wstring(kClassicMenuClsids[0]) + L"\\InprocServer32"));
    snapshot.secondaryClassicOverridePresent =
        KeyExists(HKEY_CURRENT_USER, Join(kClasses, L"CLSID\\" + std::wstring(kClassicMenuClsids[1]) + L"\\InprocServer32"));

    if (snapshot.primaryClassicOverridePresent && snapshot.secondaryClassicOverridePresent) {
        snapshot.style = MenuStyle::Classic;
        snapshot.evidence = "HKCU 中两个经典上下文菜单覆盖 CLSID 均存在";
    } else if (snapshot.primaryClassicOverridePresent || snapshot.secondaryClassicOverridePresent) {
        snapshot.style = MenuStyle::Mixed;
        snapshot.evidence = "HKCU 中仅检测到一个经典上下文菜单覆盖 CLSID";
    } else {
        snapshot.style = MenuStyle::Modern;
        snapshot.evidence = "HKCU 中未检测到经典上下文菜单覆盖 CLSID";
    }
    return snapshot;
}

MenuScene SceneFromManifestType(const std::wstring& type) {
    std::wstring lower = type;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    if (lower == L"directory") {
        return MenuScene::Directory;
    }
    if (lower == L"drive") {
        return MenuScene::Drive;
    }
    if (lower == L"folder") {
        return MenuScene::Folder;
    }
    if (lower.find(L"background") != std::wstring::npos) {
        return MenuScene::DirectoryBackground;
    }
    return MenuScene::File;
}

std::string StableId(std::string_view prefix, std::string_view hive, std::string_view scene, std::string_view value) {
    std::ostringstream stream;
    stream << prefix << '|' << hive << '|' << scene << '|' << value;
    return stream.str();
}

void AppendRawValues(
    std::vector<std::string>& target, const RegistryKey& key, const std::string& prefix = {}) {
    for (std::string value : RawRegistryValues(key)) {
        if (!prefix.empty()) {
            value = prefix + value;
        }
        target.push_back(std::move(value));
    }
}

void ScanVerbContainer(
    ScanResult& result,
    Hive hive,
    const std::wstring& shellPath,
    MenuScene scene,
    const std::wstring& extensionType,
    MenuItemKind kind = MenuItemKind::ShellVerb,
    std::string parentStableId = {},
    int menuDepth = 0,
    const std::set<std::wstring>* onlyNames = nullptr) {
    const RegistryKey shellKey = RegistryKey::OpenRead(RootHandle(hive), shellPath);
    if (!shellKey.valid()) {
        return;
    }

    for (const std::wstring& verbName : shellKey.Subkeys()) {
        if (onlyNames != nullptr && onlyNames->find(verbName) == onlyNames->end()) {
            continue;
        }
        const std::wstring verbPath = Join(shellPath, verbName);
        const RegistryKey verbKey = RegistryKey::OpenRead(RootHandle(hive), verbPath);
        if (!verbKey.valid()) {
            continue;
        }

        const RegistryKey commandKey = RegistryKey::OpenRead(RootHandle(hive), Join(verbPath, L"Command"));
        const std::wstring command = commandKey.valid() ? DefaultValue(commandKey) : std::wstring{};
        const std::wstring executable = ExecutableFromCommand(command);
        const std::wstring muiVerb = verbKey.StringValue(L"MUIVerb").value_or(L"");
        const std::wstring defaultValue = DefaultValue(verbKey);
        std::wstring genericFallback = kind == MenuItemKind::OpenWith ? L"打开方式命令" : L"Shell 命令项";
        if (!extensionType.empty()) {
            genericFallback += L"（" + extensionType + L"）";
        }
        const ResolvedDisplayName resolved = ResolvePreferredName(
            muiVerb,
            FriendlyNameSource::MuiVerb,
            defaultValue,
            FriendlyNameSource::DefaultValue,
            executable,
            genericFallback);

        MenuItem item;
        item.displayName = ToUtf8(resolved.value);
        item.friendlyNameSource = resolved.source;
        item.scene = scene;
        item.kind = kind;
        item.category = MenuCategory::Classic;
        item.registrationView = RegistrationView::Native64;
        item.hive = hive;
        item.registryPath = HiveName(hive) + "\\" + ToUtf8(verbPath);
        item.extensionType = ToUtf8(extensionType);
        item.parentStableId = parentStableId;
        item.menuDepth = menuDepth;
        item.command = ToUtf8(command);
        item.executablePath = ToUtf8(executable);
        item.handler = ToUtf8(verbKey.StringValue(L"DelegateExecute").value_or(L""));
        item.iconLocation = ToUtf8(verbKey.StringValue(L"Icon").value_or(executable));
        item.icon = item.iconLocation;
        item.iconSource = verbKey.HasValue(L"Icon") ? "Shell 命令 Icon 值" : (executable.empty() ? "通用 Shell 图标" : "命令可执行文件");
        item.requiresElevation = hive == Hive::LocalMachine;
        item.capabilities.requiresExplorerRestart = true;
        ApplyCommonCapabilities(item);
        const std::wstring extendedSubCommands = TrimText(
            internal::ExpandEnvironment(verbKey.StringValue(L"ExtendedSubCommandsKey").value_or(L"")));
        const std::wstring subCommands = TrimText(
            internal::ExpandEnvironment(verbKey.StringValue(L"SubCommands").value_or(L"")));
        item.hasSubmenu = !extendedSubCommands.empty() || !subCommands.empty();
        item.submenuSource = !extendedSubCommands.empty()
            ? ToUtf8(extendedSubCommands)
            : (!subCommands.empty() ? ToUtf8(subCommands) : "");

        if (verbKey.HasValue(L"LegacyDisable")) {
            item.state = EffectiveState::Disabled;
            item.stateEvidence = "LegacyDisable 注册表值存在";
        } else if (verbKey.HasValue(L"ProgrammaticAccessOnly")) {
            item.state = EffectiveState::Conditional;
            item.stateEvidence = "ProgrammaticAccessOnly 注册表值存在";
        } else if (verbKey.HasValue(L"Extended")) {
            item.state = EffectiveState::Conditional;
            item.stateEvidence = "Extended 注册表值存在";
        } else if (verbKey.HasValue(L"AppliesTo")) {
            item.state = EffectiveState::Conditional;
            item.stateEvidence = "AppliesTo 注册表值存在";
        } else {
            item.state = EffectiveState::Enabled;
            item.stateEvidence = "未发现 LegacyDisable 或条件可见值；资源管理器实际可见性未单独探测";
        }

        for (const wchar_t* condition : {L"Extended", L"AppliesTo", L"ProgrammaticAccessOnly", L"MultiSelectModel"}) {
            if (verbKey.HasValue(condition)) {
                item.visibilityConditions.push_back(ToUtf8(condition));
            }
        }

        const bool managed = verbName.rfind(L"WinButler.", 0) == 0 &&
            verbKey.StringValue(L"WinButlerManaged").value_or(L"") == L"1";
        if (hive == Hive::CurrentUser) {
            item.supportStatus = SupportStatus::Supported;
            item.supportReason = "当前用户 Shell 命令项可安全预览、备份、写入和回读验证。";
            item.capabilities.canEnable = true;
            item.capabilities.canDisable = true;
            item.capabilities.canEdit = true;
            item.capabilities.canRename = true;
            item.capabilities.canChangeIcon = true;
            item.capabilities.canDelete = managed;
            item.capabilities.canRestoreBackup = true;
        } else {
            item.supportStatus = SupportStatus::RequiresElevation;
            item.supportReason = "机器级注册项只读展示；本期不启动提权代理，不直接修改 HKLM。";
            item.capabilities.requiresElevation = true;
        }

        AppendRawValues(item.rawRegistryData, verbKey);
        if (commandKey.valid()) {
            AppendRawValues(item.rawRegistryData, commandKey, "Command\\");
        }
        item.stableId = StableId("verb", HiveName(hive), SceneName(scene), item.registryPath);
        const std::string parentId = item.stableId;
        const std::size_t parentIndex = result.items.size();
        result.items.push_back(std::move(item));
        if (menuDepth >= 4 || (extendedSubCommands.empty() && subCommands.empty())) {
            continue;
        }
        const std::size_t beforeChildren = result.items.size();
        if (!extendedSubCommands.empty()) {
            std::wstring relative = extendedSubCommands;
            while (!relative.empty() && (relative.front() == L'\\' || relative.front() == L'/')) {
                relative.erase(relative.begin());
            }
            std::wstring childPath = relative.rfind(kClasses, 0) == 0
                ? relative
                : Join(kClasses, relative);
            std::wstring childShell = Join(childPath, L"Shell");
            if (KeyExists(RootHandle(hive), childShell)) {
                ScanVerbContainer(
                    result,
                    hive,
                    childShell,
                    scene,
                    extensionType,
                    kind,
                    parentId,
                    menuDepth + 1);
            }
        }
        if (!subCommands.empty()) {
            std::set<std::wstring> names;
            std::size_t start = 0;
            while (start <= subCommands.size()) {
                const std::size_t end = subCommands.find(L';', start);
                const std::wstring token = TrimText(
                    subCommands.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start));
                if (!token.empty()) {
                    names.insert(token);
                }
                if (end == std::wstring::npos) {
                    break;
                }
                start = end + 1;
            }
            if (!names.empty()) {
                ScanVerbContainer(
                    result,
                    hive,
                    Join(verbPath, L"Shell"),
                    scene,
                    extensionType,
                    kind,
                    parentId,
                    menuDepth + 1,
                    &names);
            }
        }
        result.items[parentIndex].hasSubmenu = result.items.size() > beforeChildren;
    }
}

void ScanShellVerbs(ScanResult& result) {
    for (const Hive hive : kHives) {
        for (const SceneRoot& scene : kSceneRoots) {
            ScanVerbContainer(
                result,
                hive,
                Join(kClasses, Join(scene.relativePath, L"shell")),
                scene.scene,
                {});
        }
    }
}

void ScanShellExContainer(
    ScanResult& result,
    Hive hive,
    const std::wstring& handlerPath,
    MenuScene scene,
    const std::wstring& extensionType) {
    const RegistryKey handlers = RegistryKey::OpenRead(RootHandle(hive), handlerPath);
    if (!handlers.valid()) {
        return;
    }

    for (const std::wstring& handlerName : handlers.Subkeys()) {
                const std::wstring itemPath = Join(handlerPath, handlerName);
                const RegistryKey handlerKey = RegistryKey::OpenRead(RootHandle(hive), itemPath);
                if (!handlerKey.valid()) {
                    continue;
                }

                const std::wstring rawClsid =
                    DefaultValue(handlerKey).empty() ? handlerName : DefaultValue(handlerKey);
                const std::wstring clsid = NormalizeClsid(rawClsid);
                const std::wstring approved = ApprovedName(clsid);
                const std::wstring server = ResolveComServer(clsid);
                const std::wstring approvedName = ResolveShellString(approved);
                const std::wstring serverDescription = FileVersionString(server, L"FileDescription");
                const std::wstring serverFile = FileNameText(server);

                MenuItem item;
                if (!approvedName.empty()) {
                    item.displayName = ToUtf8(approvedName);
                    item.friendlyNameSource = FriendlyNameSource::ApprovedList;
                } else if (!serverDescription.empty()) {
                    item.displayName = ToUtf8(serverDescription);
                    item.friendlyNameSource = FriendlyNameSource::ComServerDescription;
                } else if (!serverFile.empty()) {
                    item.displayName = ToUtf8(serverFile);
                    item.friendlyNameSource = FriendlyNameSource::ComServerFileName;
                } else {
                    item.displayName = "未知 Shell 扩展";
                    item.friendlyNameSource = FriendlyNameSource::Unknown;
                }
                item.scene = scene;
                item.kind = MenuItemKind::ContextMenuHandler;
                item.category = MenuCategory::Classic;
                item.registrationView = RegistrationView::Native64;
                item.hive = hive;
                item.registryPath = HiveName(hive) + "\\" + ToUtf8(itemPath);
                item.extensionType = ToUtf8(extensionType);
                item.clsid = ToUtf8(clsid);
                item.handler = ToUtf8(handlerName);
                item.executablePath = ToUtf8(server);
                const auto defaultIcon = ReadStringValue(
                    RootHandle(hive), Join(kClasses, L"CLSID\\" + clsid + L"\\DefaultIcon"), nullptr);
                item.iconLocation = ToUtf8(defaultIcon.value_or(server));
                item.icon = item.iconLocation;
                item.iconSource = defaultIcon.has_value()
                    ? "CLSID DefaultIcon"
                    : (server.empty() ? "通用 Shell 扩展图标" : "COM 服务器文件");
                item.requiresElevation = hive == Hive::LocalMachine;
                item.capabilities.requiresExplorerRestart = true;
                ApplyCommonCapabilities(item);
                const auto blocked = BlockedEvidence(clsid);
                item.state = blocked.has_value() ? EffectiveState::Disabled : EffectiveState::Unknown;
                item.stateEvidence = blocked.has_value()
                    ? *blocked
                    : "已发现注册项，但未在 HKCU/HKLM Blocked 列表中找到该 CLSID；不能仅凭注册值判断资源管理器实际可见性";
                item.stableId = StableId(
                    "shellex", HiveName(hive), SceneName(scene),
                    clsid.empty()
                        ? item.registryPath
                        : (extensionType.empty() ? item.clsid : item.extensionType + "|" + item.clsid));
                if (clsid.empty()) {
                    AddItemDiagnostic(
                        item,
                        "invalid-clsid",
                        "ContextMenuHandlers value is not a CLSID.",
                        DiagnosticSeverity::Warning,
                        DiagnosticCategory::DataIntegrity);
                    item.state = EffectiveState::Unknown;
                    item.stateEvidence = "ContextMenuHandlers 默认值或项名不是有效 CLSID";
                } else if (item.executablePath.empty()) {
                    AddItemDiagnostic(
                        item,
                        "missing-com-server",
                        "CLSID has no readable InprocServer32 or LocalServer32.",
                        DiagnosticSeverity::Warning,
                        DiagnosticCategory::MissingResource);
                }
                if (clsid.empty()) {
                    item.supportStatus = SupportStatus::ReadOnly;
                    item.supportReason = "CLSID 无效或缺失；本期只读展示并保留诊断，不提供写入。";
                    item.capabilities.canEnable = false;
                    item.capabilities.canDisable = false;
                    item.capabilities.canRestoreBackup = false;
                } else if (hive == Hive::CurrentUser) {
                    item.supportStatus = SupportStatus::Supported;
                    item.supportReason =
                        "当前用户可通过 HKCU Shell Extensions\\Blocked 启用或禁用，写入前保存原值并回读验证。";
                    item.capabilities.canEnable = !clsid.empty();
                    item.capabilities.canDisable = !clsid.empty();
                    item.capabilities.canRestoreBackup = !clsid.empty();
                } else {
                    item.supportStatus = SupportStatus::Unknown;
                    item.supportReason =
                        "机器级注册项通过当前用户 Blocked 列表切换；资源管理器最终可见性仍需重启后确认。";
                    item.capabilities.canEnable = !clsid.empty();
                    item.capabilities.canDisable = !clsid.empty();
                    item.capabilities.canRestoreBackup = !clsid.empty();
                }
                AppendRawValues(item.rawRegistryData, handlerKey);
                result.items.push_back(std::move(item));
    }
}

void ScanShellEx(ScanResult& result) {
    for (const Hive hive : kHives) {
        for (const SceneRoot& scene : kSceneRoots) {
            ScanShellExContainer(
                result,
                hive,
                Join(kClasses, Join(scene.relativePath, L"shellex\\ContextMenuHandlers")),
                scene.scene,
                {});
        }
    }
}

void ScanPackagedCom(ScanResult& result) {
    std::set<std::wstring> packageNames;
    std::set<std::string> emittedStableIds;
    for (const Hive hive : kHives) {
        const RegistryKey packages = RegistryKey::OpenRead(RootHandle(hive), kPackagedCom);
        if (!packages.valid()) {
            continue;
        }
        for (const std::wstring& packageName : packages.Subkeys()) {
            packageNames.insert(packageName);
        }
    }

    for (const std::wstring& packageFullName : packageNames) {
        ++result.packageCandidates;
        const std::wstring installLocation = PackageInstallLocation(packageFullName);
        if (installLocation.empty()) {
            AddDiagnostic(
                result,
                "package-location-missing",
                ToUtf8(packageFullName),
                DiagnosticSeverity::Warning,
                DiagnosticCategory::MissingResource);
            continue;
        }

        const std::wstring manifestPath =
            Join(installLocation, L"AppxManifest.xml");
        const auto manifest = ParseContextMenuManifest(manifestPath);
        if (!manifest.parsed) {
            AddDiagnostic(
                result,
                "manifest-unreadable",
                ToUtf8(manifestPath),
                DiagnosticSeverity::Warning,
                DiagnosticCategory::DataIntegrity);
            continue;
        }
        if (!manifest.declaresContextMenus) {
            continue;
        }
        ++result.packagesWithContextMenus;

        std::set<std::wstring> manifestClsids;
        for (const std::wstring& rawClsid : manifest.clsidValues) {
            const std::wstring normalized = NormalizeClsid(rawClsid);
            if (!normalized.empty()) {
                manifestClsids.insert(normalized);
            }
        }

        const std::wstring classRoot = Join(kPackagedCom, packageFullName + L"\\Class");
        const RegistryKey classes = RegistryKey::OpenRead(HKEY_LOCAL_MACHINE, classRoot);
        if (!classes.valid()) {
            const RegistryKey userClasses = RegistryKey::OpenRead(HKEY_CURRENT_USER, classRoot);
            if (!userClasses.valid()) {
                continue;
            }
        }

        for (const Hive hive : kHives) {
            const RegistryKey classKeyRoot = RegistryKey::OpenRead(RootHandle(hive), classRoot);
            if (!classKeyRoot.valid()) {
                continue;
            }
            for (const std::wstring& className : classKeyRoot.Subkeys()) {
                const std::wstring clsid = NormalizeClsid(className);
                if (clsid.empty() || manifestClsids.find(clsid) == manifestClsids.end()) {
                    continue;
                }

                const std::wstring classPath = Join(classRoot, className);
                const RegistryKey classKey = RegistryKey::OpenRead(RootHandle(hive), classPath);
                const std::wstring dllPath =
                    classKey.StringValue(L"DllPath").value_or(
                        classKey.StringValue(L"InprocServerDllPath_x64").value_or(L""));
                const DWORD serverId = classKey.DwordValue(L"ServerId").value_or(0);
                const std::wstring serverPath = Join(kPackagedCom, packageFullName + L"\\Server\\" + std::to_wstring(serverId));
                const RegistryKey serverKey = RegistryKey::OpenRead(RootHandle(hive), serverPath);
                const std::wstring serverDisplay =
                    serverKey.StringValue(L"DisplayName").value_or(
                        serverKey.StringValue(L"ApplicationDisplayName").value_or(L""));

                std::vector<internal::ContextMenuVerb> matchingVerbs;
                for (const auto& verb : manifest.verbs) {
                    if (NormalizeClsid(verb.clsid) == clsid) {
                        matchingVerbs.push_back(verb);
                    }
                }
                if (matchingVerbs.empty()) {
                    matchingVerbs.push_back({L"", clsid, L"*"});
                }

                std::map<std::pair<int, std::wstring>, std::vector<std::wstring>> groupedVerbs;
                for (const auto& verb : matchingVerbs) {
                    groupedVerbs[{
                        static_cast<int>(SceneFromManifestType(verb.itemType)),
                        verb.id
                    }].push_back(verb.itemType);
                }

                for (const auto& [groupKey, itemTypes] : groupedVerbs) {
                    const MenuScene scene = static_cast<MenuScene>(groupKey.first);
                    const std::wstring& verbId = groupKey.second;
                    const std::wstring manifestName =
                        ResolvePackageDisplayString(packageFullName, manifest.identityName, manifest.displayName);
                    const std::wstring resolvedServerDisplay = ResolveShellString(serverDisplay);
                    MenuItem item;
                    if (!manifestName.empty()) {
                        item.displayName = ToUtf8(manifestName);
                        item.friendlyNameSource = FriendlyNameSource::PackageDisplayName;
                    } else if (!resolvedServerDisplay.empty()) {
                        item.displayName = ToUtf8(resolvedServerDisplay);
                        item.friendlyNameSource = FriendlyNameSource::ServerDisplayName;
                    } else {
                        item.displayName = "现代上下文菜单扩展";
                        item.friendlyNameSource = FriendlyNameSource::Unknown;
                    }
                    item.scene = scene;
                    item.kind = MenuItemKind::PackagedComCommand;
                    item.category = MenuCategory::Modern;
                    item.registrationView = RegistrationView::PackageManifest;
                    item.hive = hive;
                    item.registryPath = HiveName(hive) + "\\" + ToUtf8(classPath);
                    item.clsid = ToUtf8(clsid);
                    item.handler = ToUtf8(verbId);
                    item.packageFullName = ToUtf8(packageFullName);
                    item.packageFamilyName = ToUtf8(PackageFamilyName(packageFullName));
                    item.command = ToUtf8(verbId);
                    std::set<std::wstring> uniqueItemTypes(itemTypes.begin(), itemTypes.end());
                    for (const std::wstring& itemType : uniqueItemTypes) {
                        item.itemTypes.push_back(ToUtf8(itemType));
                    }
                    if (!dllPath.empty()) {
                        const std::wstring executable = Join(installLocation, dllPath);
                        item.executablePath = ToUtf8(executable);
                        if (!std::filesystem::exists(std::filesystem::path(executable))) {
                            AddItemDiagnostic(
                                item,
                                "package-file-missing",
                                "Packaged COM DLL path does not exist.",
                                DiagnosticSeverity::Warning,
                                DiagnosticCategory::MissingResource);
                        }
                    } else {
                        AddItemDiagnostic(
                            item,
                            "package-dll-missing",
                            "PackagedCom class has no DllPath.",
                            DiagnosticSeverity::Warning,
                            DiagnosticCategory::MissingResource);
                    }
                    const std::wstring packageLogo =
                        manifest.logo.empty() ? std::wstring{} : Join(installLocation, manifest.logo);
                    item.iconLocation = ToUtf8(!packageLogo.empty() && std::filesystem::exists(packageLogo)
                            ? packageLogo
                            : ToWide(item.executablePath));
                    item.icon = item.iconLocation;
                    item.iconSource = !packageLogo.empty() && std::filesystem::exists(packageLogo)
                        ? "包清单 Logo"
                        : (item.executablePath.empty() ? "通用现代菜单图标" : "Packaged COM DLL");
                    item.requiresElevation = hive == Hive::LocalMachine;
                    item.capabilities.requiresExplorerRestart = true;
                    ApplyCommonCapabilities(item);
                    const auto blocked = BlockedEvidence(clsid);
                    item.state = EffectiveState::Unknown;
                    item.stateEvidence = blocked.has_value()
                        ? *blocked + "；现代菜单最终可见性未通过当前 Windows API 确认"
                        : "未在 HKCU/HKLM Blocked 列表中找到该 CLSID；现代菜单最终可见性未通过当前 Windows API 确认";
                    item.supportStatus = SupportStatus::Unknown;
                    item.supportReason =
                        "可通过 HKCU Blocked 值做可逆切换，但当前 Windows API 无法确认现代菜单是否最终生效。";
                    item.capabilities.canEnable = !clsid.empty();
                    item.capabilities.canDisable = !clsid.empty();
                    item.capabilities.canRestoreBackup = !clsid.empty();
                    if (item.displayName.rfind('@', 0) == 0) {
                        AddItemDiagnostic(
                            item, "unresolved-resource-name",
                            "The display name is an unresolved package resource reference.",
                            DiagnosticSeverity::Info,
                            DiagnosticCategory::MissingResource);
                    }
                    AppendRawValues(item.rawRegistryData, classKey);
                    if (serverKey.valid()) {
                        AppendRawValues(item.rawRegistryData, serverKey, "Server\\");
                    }
                    item.stableId = StableId(
                        "packaged", HiveName(hive), SceneName(item.scene),
                        item.packageFamilyName + "|" + item.packageFullName + "|" + item.clsid + "|" +
                            item.command);
                    if (!emittedStableIds.insert(item.stableId).second) {
                        continue;
                    }
                    result.items.push_back(std::move(item));
                }
            }
        }
    }
}

void AddShellNewItem(
    ScanResult& result,
    Hive hive,
    const std::wstring& extension,
    const std::wstring& shellNewPath) {
    const RegistryKey shellNew = RegistryKey::OpenRead(RootHandle(hive), shellNewPath);
    if (!shellNew.valid()) {
        return;
    }
    const std::wstring associated = AssociatedTypeName(extension);
    const std::wstring display = !associated.empty()
        ? associated + L"（新建）"
        : extension + L" 新建项";

    MenuItem item;
    item.displayName = ToUtf8(display);
    item.friendlyNameSource = !associated.empty()
        ? FriendlyNameSource::AssociatedTypeName
        : FriendlyNameSource::FileSystemName;
    item.scene = MenuScene::New;
    item.kind = MenuItemKind::ShellNew;
    item.category = MenuCategory::Classic;
    item.registrationView = RegistrationView::Native64;
    item.hive = hive;
    item.registryPath = HiveName(hive) + "\\" + ToUtf8(shellNewPath);
    item.extensionType = ToUtf8(extension);
    item.command = ToUtf8(DefaultValue(shellNew));
    item.handler = ToUtf8(shellNew.StringValue(L"Command").value_or(L""));
    item.iconLocation = "imageres.dll,3";
    item.icon = item.iconLocation;
    item.iconSource = "新建项通用 Shell 图标";
    item.state = EffectiveState::Enabled;
    item.stateEvidence = "ShellNew 注册项存在；仅盘点，不表示资源管理器最终显示位置";
    item.supportStatus = SupportStatus::ReadOnly;
    item.supportReason = "新建项在后续期开放安全编辑；本期只读发现和定位。";
    item.capabilities.canOpenRegistry = true;
    item.capabilities.canExportBackup = true;
    item.capabilities.requiresExplorerRestart = true;
    item.stableId = StableId("new", HiveName(hive), "New", item.registryPath);
    AppendRawValues(item.rawRegistryData, shellNew);
    result.items.push_back(std::move(item));
}

void ScanFileTypes(ScanResult& result) {
    std::set<std::wstring> seenProgIds;
    for (const Hive hive : kHives) {
        const std::wstring associationsPath = kSystemFileAssociations;
        const RegistryKey associations = RegistryKey::OpenRead(RootHandle(hive), associationsPath);
        if (associations.valid()) {
            std::size_t count = 0;
            for (const std::wstring& association : associations.Subkeys()) {
                if (++count > 512) {
                    AddDiagnostic(
                        result,
                        "file-type-scan-limited",
                        "SystemFileAssociations scan reached the 512-entry safety limit.",
                        DiagnosticSeverity::Info,
                        DiagnosticCategory::General);
                    break;
                }
                const std::wstring root = Join(associationsPath, association);
                ScanVerbContainer(result, hive, Join(root, L"shell"), MenuScene::Extension, association);
                ScanShellExContainer(
                    result, hive, Join(root, L"shellex\\ContextMenuHandlers"), MenuScene::Extension, association);
            }
        }

        const RegistryKey classes = RegistryKey::OpenRead(RootHandle(hive), kClasses);
        if (!classes.valid()) {
            continue;
        }
        std::size_t extensionCount = 0;
        for (const std::wstring& className : classes.Subkeys()) {
            if (className.empty() || className.front() != L'.') {
                continue;
            }
            if (++extensionCount > 512) {
                AddDiagnostic(
                    result,
                    "extension-scan-limited",
                    "Extension class scan reached the 512-entry safety limit.",
                    DiagnosticSeverity::Info,
                    DiagnosticCategory::General);
                break;
            }
            const std::wstring extensionPath = Join(kClasses, className);
            ScanVerbContainer(
                result, hive, Join(extensionPath, L"shell"), MenuScene::Extension, className);
            ScanShellExContainer(
                result,
                hive,
                Join(extensionPath, L"shellex\\ContextMenuHandlers"),
                MenuScene::Extension,
                className);

            const RegistryKey extensionKey = RegistryKey::OpenRead(RootHandle(hive), extensionPath);
            const std::wstring progId = extensionKey.valid() ? DefaultValue(extensionKey) : std::wstring{};
            if (!progId.empty() && seenProgIds.insert(progId).second) {
                const std::wstring progIdPath = Join(kClasses, progId);
                ScanVerbContainer(result, hive, Join(progIdPath, L"shell"), MenuScene::ProgId, progId);
                ScanShellExContainer(
                    result,
                    hive,
                    Join(progIdPath, L"shellex\\ContextMenuHandlers"),
                    MenuScene::ProgId,
                    progId);
            }
            if (KeyExists(RootHandle(hive), Join(extensionPath, L"ShellNew"))) {
                AddShellNewItem(result, hive, className, Join(extensionPath, L"ShellNew"));
            }
        }
    }
}

std::wstring KnownFolderPath(REFKNOWNFOLDERID folder) {
    PWSTR path = nullptr;
    if (FAILED(SHGetKnownFolderPath(folder, KF_FLAG_DEFAULT, nullptr, &path))) {
        return {};
    }
    std::wstring result(path);
    CoTaskMemFree(path);
    return result;
}

struct ShortcutMetadata {
    std::wstring displayName;
    std::wstring targetPath;
    std::wstring iconLocation;
    std::wstring description;
};

ShortcutMetadata ReadShortcutMetadata(const std::filesystem::path& path) {
    ShortcutMetadata result;
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(
            CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
        !link) {
        return result;
    }
    Microsoft::WRL::ComPtr<IPersistFile> persist;
    if (FAILED(link.As(&persist)) || !persist) {
        return result;
    }
    if (FAILED(persist->Load(path.c_str(), STGM_READ)) || !persist) {
        return result;
    }
    wchar_t buffer[1024]{};
    if (SUCCEEDED(link->GetDescription(buffer, static_cast<int>(std::size(buffer))))) {
        result.description = TrimText(buffer);
    }
    if (SUCCEEDED(link->GetPath(buffer, static_cast<int>(std::size(buffer)), nullptr, SLGP_RAWPATH))) {
        result.targetPath = TrimText(buffer);
    }
    int iconIndex = 0;
    if (SUCCEEDED(link->GetIconLocation(buffer, static_cast<int>(std::size(buffer)), &iconIndex))) {
        result.iconLocation = TrimText(buffer);
        if (!result.iconLocation.empty()) {
            result.iconLocation += L"," + std::to_wstring(iconIndex);
        }
    }
    result.displayName = !result.description.empty()
        ? result.description
        : path.stem().wstring();
    if (result.iconLocation.empty()) {
        result.iconLocation = result.targetPath;
    }
    return result;
}

void ScanShortcutFolder(
    ScanResult& result,
    const std::filesystem::path& folder,
    MenuScene scene,
    MenuItemKind kind,
    std::size_t limit) {
    std::error_code error;
    if (!std::filesystem::is_directory(folder, error)) {
        return;
    }
    std::vector<std::filesystem::path> files;
    for (std::filesystem::directory_iterator iterator(folder, error), end; !error && iterator != end;
         iterator.increment(error)) {
        if (iterator->is_regular_file(error)) {
            files.push_back(iterator->path());
            if (files.size() >= limit) {
                break;
            }
        }
    }
    std::sort(files.begin(), files.end());
    for (const std::filesystem::path& file : files) {
        const ShortcutMetadata metadata = ReadShortcutMetadata(file);
        MenuItem item;
        item.displayName = ToUtf8(metadata.displayName.empty() ? file.stem().wstring() : metadata.displayName);
        item.friendlyNameSource = !metadata.description.empty()
            ? FriendlyNameSource::FileSystemName
            : FriendlyNameSource::FileSystemName;
        item.scene = scene;
        item.kind = kind;
        item.category = MenuCategory::Classic;
        item.registrationView = RegistrationView::FileSystem;
        item.hive = Hive::CurrentUser;
        item.sourcePath = ToUtf8(file.wstring());
        item.executablePath = ToUtf8(metadata.targetPath);
        item.iconLocation = ToUtf8(metadata.iconLocation.empty() ? metadata.targetPath : metadata.iconLocation);
        item.icon = item.iconLocation;
        item.iconSource = metadata.iconLocation.empty() ? "快捷方式目标文件" : "快捷方式图标位置";
        item.command = ToUtf8(metadata.targetPath);
        item.state = EffectiveState::Enabled;
        item.stateEvidence = "快捷方式文件存在；菜单最终显示顺序未探测";
        item.supportStatus = SupportStatus::ReadOnly;
        item.supportReason = "文件系统菜单项本期只读展示和定位，不修改快捷方式。";
        item.capabilities.canOpenFile = !item.executablePath.empty() || !item.sourcePath.empty();
        item.capabilities.canExportBackup = false;
        item.requiresElevation = false;
        item.stableId = StableId(
            kind == MenuItemKind::SendTo ? "sendto" : "winx",
            HiveName(item.hive),
            SceneName(scene),
            item.sourcePath);
        result.items.push_back(std::move(item));
    }
}

void ScanSendTo(ScanResult& result) {
    const std::wstring folder = KnownFolderPath(FOLDERID_SendTo);
    if (!folder.empty()) {
        ScanShortcutFolder(result, std::filesystem::path(folder), MenuScene::SendTo, MenuItemKind::SendTo, 128);
    }
}

void ScanWinX(ScanResult& result) {
    const std::wstring localAppData = KnownFolderPath(FOLDERID_LocalAppData);
    if (localAppData.empty()) {
        return;
    }
    const std::filesystem::path root =
        std::filesystem::path(localAppData) / L"Microsoft" / L"Windows" / L"WinX";
    for (const wchar_t* group : {L"Group1", L"Group2", L"Group3"}) {
        ScanShortcutFolder(
            result,
            root / group,
            MenuScene::WinX,
            MenuItemKind::WinXShortcut,
            64);
    }
}

void ScanOpenWith(ScanResult& result) {
    for (const Hive hive : kHives) {
        const RegistryKey applications = RegistryKey::OpenRead(RootHandle(hive), kApplications);
        if (!applications.valid()) {
            continue;
        }
        std::size_t count = 0;
        for (const std::wstring& application : applications.Subkeys()) {
            if (++count > 256) {
                AddDiagnostic(
                    result,
                    "open-with-scan-limited",
                    "Applications scan reached the 256-entry safety limit.",
                    DiagnosticSeverity::Info,
                    DiagnosticCategory::General);
                break;
            }
            const std::wstring applicationPath = Join(kApplications, application);
            ScanVerbContainer(
                result,
                hive,
                Join(applicationPath, L"shell"),
                MenuScene::OpenWith,
                application,
                MenuItemKind::OpenWith);
        }
    }
}

void ScanIeMenuExtensions(ScanResult& result) {
    for (const Hive hive : kHives) {
        const RegistryKey menuExt = RegistryKey::OpenRead(RootHandle(hive), kIeMenuExt);
        if (!menuExt.valid()) {
            continue;
        }
        for (const std::wstring& entryName : menuExt.Subkeys()) {
            const std::wstring entryPath = Join(kIeMenuExt, entryName);
            const RegistryKey entry = RegistryKey::OpenRead(RootHandle(hive), entryPath);
            if (!entry.valid()) {
                continue;
            }
            const std::wstring rawName = ResolveShellString(DefaultValue(entry));
            MenuItem item;
            item.displayName = ToUtf8(rawName.empty() ? L"IE 菜单扩展" : rawName);
            item.friendlyNameSource = rawName.empty() ? FriendlyNameSource::Unknown : FriendlyNameSource::DefaultValue;
            item.scene = MenuScene::Ie;
            item.kind = MenuItemKind::IeMenuExtension;
            item.category = MenuCategory::Classic;
            item.registrationView = RegistrationView::Native64;
            item.hive = hive;
            item.registryPath = HiveName(hive) + "\\" + ToUtf8(entryPath);
            item.handler = ToUtf8(entryName);
            item.command = ToUtf8(DefaultValue(entry));
            item.state = EffectiveState::Enabled;
            item.stateEvidence = "IE MenuExt 注册项存在；IE 是否仍显示该菜单未探测";
            item.supportStatus = SupportStatus::ReadOnly;
            item.supportReason = "当前系统仅保留只读发现；IE 菜单写入未开放。";
            item.capabilities.canOpenRegistry = true;
            item.capabilities.canExportBackup = true;
            item.requiresElevation = hive == Hive::LocalMachine;
            item.stableId = StableId("ie", HiveName(hive), "Ie", item.registryPath);
            AppendRawValues(item.rawRegistryData, entry);
            result.items.push_back(std::move(item));
        }
    }
}

void PopulateItemIcons(ScanResult& result) {
    IconMaterializer materializer;
    std::size_t materialized = 0;
    for (MenuItem& item : result.items) {
        if (materialized >= 1200) {
            break;
        }
        std::wstring fallback = ToWide(item.executablePath);
        if (fallback.empty()) {
            fallback = ToWide(item.sourcePath);
        }
        if (fallback.empty()) {
            switch (item.scene) {
                case MenuScene::Directory:
                case MenuScene::DirectoryBackground:
                case MenuScene::Folder:
                case MenuScene::DesktopBackground:
                    fallback = L"C:\\Windows";
                    break;
                case MenuScene::Drive:
                    fallback = L"C:\\";
                    break;
                default:
                    fallback = L"file.txt";
                    break;
            }
        }
        item.iconPngPath = materializer.Materialize(ToWide(item.iconLocation), fallback);
        ++materialized;
    }
}

}  // namespace

std::string ToUtf8(const std::wstring& value) {
    if (value.empty()) {
        return {};
    }
    const int required = WideCharToMultiByte(
        CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (required <= 0) {
        return {};
    }
    std::string result(static_cast<std::size_t>(required), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), required, nullptr, nullptr);
    return result;
}

std::wstring ToWide(const std::string& value) {
    if (value.empty()) {
        return {};
    }
    const int required =
        MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (required <= 0) {
        return {};
    }
    std::wstring result(static_cast<std::size_t>(required), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), required);
    return result;
}

std::string HiveName(Hive hive) {
    return hive == Hive::CurrentUser ? "HKCU" : "HKLM";
}

std::string SceneName(MenuScene scene) {
    switch (scene) {
        case MenuScene::File:
            return "File";
        case MenuScene::AllFilesystemObjects:
            return "AllFilesystemObjects";
        case MenuScene::Directory:
            return "Directory";
        case MenuScene::DirectoryBackground:
            return "DirectoryBackground";
        case MenuScene::Drive:
            return "Drive";
        case MenuScene::Folder:
            return "Folder";
        case MenuScene::DesktopBackground:
            return "DesktopBackground";
        case MenuScene::Extension:
            return "Extension";
        case MenuScene::ProgId:
            return "ProgId";
        case MenuScene::New:
            return "New";
        case MenuScene::SendTo:
            return "SendTo";
        case MenuScene::OpenWith:
            return "OpenWith";
        case MenuScene::WinX:
            return "WinX";
        case MenuScene::Ie:
            return "Ie";
    }
    return "Unknown";
}

std::string KindName(MenuItemKind kind) {
    switch (kind) {
        case MenuItemKind::ShellVerb:
            return "ShellVerb";
        case MenuItemKind::ContextMenuHandler:
            return "ContextMenuHandler";
        case MenuItemKind::PackagedComCommand:
            return "PackagedComCommand";
        case MenuItemKind::ShellNew:
            return "ShellNew";
        case MenuItemKind::SendTo:
            return "SendTo";
        case MenuItemKind::OpenWith:
            return "OpenWith";
        case MenuItemKind::WinXShortcut:
            return "WinXShortcut";
        case MenuItemKind::IeMenuExtension:
            return "IeMenuExtension";
    }
    return "Unknown";
}

std::string CategoryName(MenuCategory category) {
    switch (category) {
        case MenuCategory::Classic:
            return "Classic";
        case MenuCategory::Modern:
            return "Modern";
        case MenuCategory::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

std::string StateName(EffectiveState state) {
    switch (state) {
        case EffectiveState::Enabled:
            return "Enabled";
        case EffectiveState::Disabled:
            return "Disabled";
        case EffectiveState::Conditional:
            return "Conditional";
        case EffectiveState::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

std::string ThemeName(SystemTheme theme) {
    switch (theme) {
        case SystemTheme::Light:
            return "Light";
        case SystemTheme::Dark:
            return "Dark";
        case SystemTheme::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

std::string MenuStyleName(MenuStyle style) {
    switch (style) {
        case MenuStyle::Modern:
            return "Modern";
        case MenuStyle::Classic:
            return "Classic";
        case MenuStyle::Mixed:
            return "Mixed";
        case MenuStyle::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

std::string DiagnosticSeverityName(DiagnosticSeverity severity) {
    switch (severity) {
        case DiagnosticSeverity::Info:
            return "Info";
        case DiagnosticSeverity::Warning:
            return "Warning";
        case DiagnosticSeverity::Error:
            return "Error";
    }
    return "Warning";
}

std::string DiagnosticCategoryName(DiagnosticCategory category) {
    switch (category) {
        case DiagnosticCategory::General:
            return "General";
        case DiagnosticCategory::Permission:
            return "Permission";
        case DiagnosticCategory::Unsupported:
            return "Unsupported";
        case DiagnosticCategory::DataIntegrity:
            return "DataIntegrity";
        case DiagnosticCategory::MissingResource:
            return "MissingResource";
    }
    return "General";
}

std::string ScanStatusName(ScanStatus status) {
    switch (status) {
        case ScanStatus::Complete:
            return "Complete";
        case ScanStatus::Partial:
            return "Partial";
        case ScanStatus::PermissionLimited:
            return "PermissionLimited";
        case ScanStatus::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

std::string SupportStatusName(SupportStatus status) {
    switch (status) {
        case SupportStatus::Supported:
            return "Supported";
        case SupportStatus::ReadOnly:
            return "ReadOnly";
        case SupportStatus::RequiresElevation:
            return "RequiresElevation";
        case SupportStatus::UnsupportedByApi:
            return "UnsupportedByApi";
        case SupportStatus::NotApplicable:
            return "NotApplicable";
        case SupportStatus::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

std::string FeatureStatusName(FeatureStatus status) {
    switch (status) {
        case FeatureStatus::Implemented:
            return "Implemented";
        case FeatureStatus::Partial:
            return "Partial";
        case FeatureStatus::Later:
            return "Later";
        case FeatureStatus::UnsupportedByApi:
            return "UnsupportedByApi";
        case FeatureStatus::NotApplicable:
            return "NotApplicable";
        case FeatureStatus::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

std::string RegistrationViewName(RegistrationView view) {
    switch (view) {
        case RegistrationView::Native64:
            return "Native64";
        case RegistrationView::Native32:
            return "Native32";
        case RegistrationView::FileSystem:
            return "FileSystem";
        case RegistrationView::PackageManifest:
            return "PackageManifest";
        case RegistrationView::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

std::string FriendlyNameSourceName(FriendlyNameSource source) {
    switch (source) {
        case FriendlyNameSource::MuiVerb:
            return "MuiVerb";
        case FriendlyNameSource::DefaultValue:
            return "DefaultValue";
        case FriendlyNameSource::ApprovedList:
            return "ApprovedList";
        case FriendlyNameSource::ManifestVerb:
            return "ManifestVerb";
        case FriendlyNameSource::ServerDisplayName:
            return "ServerDisplayName";
        case FriendlyNameSource::CommandFileDescription:
            return "CommandFileDescription";
        case FriendlyNameSource::CommandFileName:
            return "CommandFileName";
        case FriendlyNameSource::ComServerDescription:
            return "ComServerDescription";
        case FriendlyNameSource::ComServerFileName:
            return "ComServerFileName";
        case FriendlyNameSource::AssociatedTypeName:
            return "AssociatedTypeName";
        case FriendlyNameSource::FileSystemName:
            return "FileSystemName";
        case FriendlyNameSource::PackageDisplayName:
            return "PackageDisplayName";
        case FriendlyNameSource::RegistryKeyName:
            return "RegistryKeyName";
        case FriendlyNameSource::ClassId:
            return "ClassId";
        case FriendlyNameSource::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

void UpdateScanStatus(ScanResult& result) {
    bool permissionLimited = false;
    bool partial = false;
    const auto inspect = [&](const Diagnostic& diagnostic) {
        if (diagnostic.category == DiagnosticCategory::Permission) {
            permissionLimited = true;
        }
        if (diagnostic.severity != DiagnosticSeverity::Info) {
            partial = true;
        }
    };
    for (const Diagnostic& diagnostic : result.diagnostics) {
        inspect(diagnostic);
    }
    for (const MenuItem& item : result.items) {
        for (const Diagnostic& diagnostic : item.diagnostics) {
            inspect(diagnostic);
        }
    }
    result.status = permissionLimited
        ? ScanStatus::PermissionLimited
        : (partial ? ScanStatus::Partial : ScanStatus::Complete);
}

ScanResult ScanReadOnly() {
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool comInitialized = SUCCEEDED(comResult);
    const auto start = std::chrono::steady_clock::now();
    ScanResult result;
    result.capabilities.canModifyItems = true;
    result.capabilities.canModifyCurrentUserItems = true;
    result.capabilities.canCreateCustomItems = true;
    result.capabilities.canDeleteOwnedItems = true;
    result.capabilities.canExportBackup = true;
    result.capabilities.canRestoreBackup = true;
    result.capabilities.canOpenRegistry = true;
    result.capabilities.canOpenFile = true;
    RecordReadAccessDiagnostics(result);
    result.systemTheme = ReadSystemTheme();
    result.menuStyle = ReadMenuStyleSnapshot();
    ScanShellVerbs(result);
    ScanShellEx(result);
    ScanPackagedCom(result);
    ScanFileTypes(result);
    ScanSendTo(result);
    ScanOpenWith(result);
    ScanWinX(result);
    ScanIeMenuExtensions(result);
    result.featureMatrix = BuildFeatureMatrix();
    PopulateItemIcons(result);
    UpdateScanStatus(result);
    const auto end = std::chrono::steady_clock::now();
    result.elapsedMilliseconds =
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count());
    std::sort(result.items.begin(), result.items.end(), [](const MenuItem& left, const MenuItem& right) {
        if (left.scene != right.scene) {
            return left.scene < right.scene;
        }
        if (left.kind != right.kind) {
            return left.kind < right.kind;
        }
        return left.displayName < right.displayName;
    });
    if (comInitialized) {
        CoUninitialize();
    }
    return result;
}

}  // namespace winbutler::shell
