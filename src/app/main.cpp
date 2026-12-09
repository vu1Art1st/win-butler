#include "eui_neo.h"
#include "ui_strings.h"
#include "ui_tokens.h"
#include "winbutler/shell/catalog.h"
#include "winbutler/shell/menu_preview.h"
#include "winbutler/shell/operations.h"
#include "winbutler/shell/snapshot_cache.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace app {

namespace {

using winbutler::shell::Diagnostic;
using winbutler::shell::DiagnosticSeverity;
using winbutler::shell::EffectiveState;
using winbutler::shell::FeatureStatus;
using winbutler::shell::FriendlyNameSource;
using winbutler::shell::Hive;
using winbutler::shell::MenuCategory;
using winbutler::shell::MenuItem;
using winbutler::shell::MenuItemKind;
using winbutler::shell::MenuScene;
using winbutler::shell::MenuStyle;
using winbutler::shell::RegistrationView;
using winbutler::shell::ScanResult;
using winbutler::shell::ScanStatus;
using winbutler::shell::SupportStatus;
using winbutler::shell::SystemTheme;
using winbutler::shell::ContextMenuChangePlan;
using winbutler::shell::ContextMenuChangeResult;
using winbutler::shell::ContextMenuBatchResult;
using winbutler::shell::ContextMenuOperationKind;
using winbutler::shell::ContextMenuOperationRequest;
using winbutler::shell::ContextMenuSnapshotCache;
using winbutler::shell::ShellMenuPreview;
using winbutler::shell::ShellMenuPreviewNode;

enum class ModulePage {
    ContextMenu,
    MenuStyle,
    WindowsUpdate,
    RegistryJump,
    DriveIcons,
    Tuning,
    Rename,
    Firewall,
    Monitor
};

enum class MenuSource {
    Registry,
    ShellApi,
    ModernCapture
};

enum class StateFilter {
    All,
    Enabled,
    Disabled,
    Conditional,
    Unknown,
    RequiresElevation,
    ReadOnly
};

enum class DetailsTab {
    Preview,
    Details
};

struct ModuleInfo {
    ModulePage page;
    unsigned int icon;
    const char* zhTitle;
    const char* enTitle;
    const char* zhSubtitle;
    const char* enSubtitle;
    const char* zhPhase;
    const char* enPhase;
};

constexpr std::array<ModuleInfo, 9> kModules{{
    {
        ModulePage::ContextMenu,
        0xF0C9,
        "上下文菜单",
        "Context menu",
        "经典上下文菜单、Shell 扩展与现代上下文菜单",
        "Classic context menus, Shell extensions, and modern context menus",
        "第 2 期",
        "Phase 2",
    },
    {
        ModulePage::MenuStyle,
        0xF1FC,
        "Windows 11 菜单样式",
        "Windows 11 menu style",
        "检测并切换现代上下文菜单与经典上下文菜单",
        "Detect and switch modern and classic context-menu styles",
        "第 3 期",
        "Phase 3",
    },
    {
        ModulePage::WindowsUpdate,
        0xF021,
        "Windows 更新",
        "Windows Update",
        "服务启动类型、更新策略与保护设置",
        "Service start types, update policy, and protection settings",
        "第 4 期",
        "Phase 4",
    },
    {
        ModulePage::RegistryJump,
        0xF1C0,
        "注册表跳转",
        "Registry jump",
        "识别注册表路径并跳转到注册表编辑器",
        "Recognize registry paths and open Registry Editor",
        "第 5 期",
        "Phase 5",
    },
    {
        ModulePage::DriveIcons,
        0xF0A0,
        "驱动器图标",
        "Drive icons",
        "清理第三方驱动器与侧边栏命名空间图标",
        "Clean third-party drive and navigation-pane icons",
        "第 6 期",
        "Phase 6",
    },
    {
        ModulePage::Tuning,
        0xF013,
        "系统优化",
        "System tuning",
        "按稳定项目标识管理系统与资源管理器调整",
        "Manage system and Explorer adjustments by stable item ID",
        "第 7 期",
        "Phase 7",
    },
    {
        ModulePage::Rename,
        0xF044,
        "批量重命名",
        "Batch rename",
        "预览并执行可撤销的批量文件重命名",
        "Preview and apply reversible batch file renames",
        "第 8-10 期",
        "Phases 8-10",
    },
    {
        ModulePage::Firewall,
        0xF3ED,
        "防火墙规则",
        "Firewall rules",
        "管理程序入站规则与出站规则",
        "Manage program inbound and outbound rules",
        "第 11 期",
        "Phase 11",
    },
    {
        ModulePage::Monitor,
        0xF201,
        "系统监控",
        "System monitor",
        "评估原生进程、CPU、内存与网络监控能力",
        "Evaluate native process, CPU, memory, and network monitoring",
        "第 12 期",
        "Phase 12",
    },
}};

struct MenuRow {
    std::string id;
    std::string parentId;
    std::string title;
    std::string iconPngPath;
    std::string stateLabel;
    std::string supportLabel;
    MenuCategory category = MenuCategory::Unknown;
    MenuScene scene = MenuScene::File;
    EffectiveState state = EffectiveState::Unknown;
    int depth = 0;
    bool header = false;
    bool expanded = false;
    bool hasChildren = false;
    bool technical = false;
    std::string itemStableId;
    bool separator = false;
    std::string subtitle;
    bool pending = false;
};

struct AppState {
    std::shared_ptr<const ScanResult> snapshot;
    eui::Signal<std::string> search;
    eui::Signal<std::vector<std::string>> selectedIds;
    eui::Signal<float> detailsScroll{0.0f};
    eui::Signal<float> menuScroll{0.0f};
    ModulePage page = ModulePage::ContextMenu;
    bool english = false;
    bool scanRequested = false;
    bool scanning = true;
    bool snapshotFromCache = false;
    bool cacheValidating = false;
    bool cacheInvalidated = false;
    std::uint64_t cacheFingerprint = 0;
    bool systemDark = false;
    bool showReadOnlyDialog = false;
    bool showFeatureDialog = false;
    bool showActionDialog = false;
    bool showResultDialog = false;
    bool showShellPreviewDialog = false;
    bool showModernCaptureDialog = false;
    bool actionBusy = false;
    bool actionPreview = false;
    ContextMenuOperationKind actionKind = ContextMenuOperationKind::Enable;
    MenuScene formScene = MenuScene::File;
    std::string formName;
    std::string formIcon;
    std::string formCommand;
    std::string actionError;
    std::string lastBackupPath;
    MenuSource menuSource = MenuSource::Registry;
    std::shared_ptr<const ShellMenuPreview> shellPreview;
    bool loadingShellPreview = false;
    bool loadingModernCapture = false;
    std::string shellPreviewError;
    std::shared_ptr<ContextMenuChangePlan> pendingPlan;
    ContextMenuChangeResult actionResult;
    std::map<std::string, ContextMenuChangePlan> pendingChanges;
    std::vector<std::string> undoManifests;
    bool preparingChanges = false;
    bool showBatchDialog = false;
    bool batchBusy = false;
    std::string error;
    int categoryFilter = 0;
    int sceneFilter = 0;
    StateFilter stateFilter = StateFilter::All;
    DetailsTab detailsTab = DetailsTab::Preview;
    bool overviewSelected = true;
    std::set<std::string> expandedNodes;
    std::set<std::string> collapsedSections;
    std::uint64_t revision = 1;
    std::string detailsSelectionId;
};

struct ScanWorkResult {
    ScanResult snapshot;
    std::uint64_t fingerprint = 0;
    bool cacheFingerprintMatched = false;
};

struct WorkbenchLayout {
    float sidebarWidth = 0.0f;
    float pageX = 0.0f;
    float contentWidth = 0.0f;
    float mainX = 0.0f;
    float mainWidth = 0.0f;
    float pagePadding = 0.0f;
    float headerY = 0.0f;
    float headerHeight = 0.0f;
    float toolbarY = 0.0f;
    float toolbarHeight = 0.0f;
    float bodyY = 0.0f;
    float bodyBottom = 0.0f;
    float statusY = 0.0f;
    float sceneNavX = 0.0f;
    float sceneNavY = 0.0f;
    float sceneNavWidth = 0.0f;
    float sceneNavHeight = 0.0f;
    float pendingY = 0.0f;
    float pendingHeight = 0.0f;
    float tableX = 0.0f;
    float tableY = 0.0f;
    float tableWidth = 0.0f;
    float tableHeight = 0.0f;
    float detailsX = 0.0f;
    float detailsY = 0.0f;
    float detailsWidth = 0.0f;
    float detailsHeight = 0.0f;
    bool detailsRight = false;
    bool compactSidebar = false;
    bool showSceneNav = false;
};

struct DetailField {
    std::string label;
    std::string value;
    bool monospace = false;
};

std::string PendingKey(const MenuItem& item, ContextMenuOperationKind kind);
const ContextMenuChangePlan* PendingPlanForItem(
    const AppState& state,
    const std::string& stableId);

const ModuleInfo& ActiveModule(const AppState& state) {
    const auto found = std::find_if(kModules.begin(), kModules.end(), [&](const ModuleInfo& module) {
        return module.page == state.page;
    });
    return found == kModules.end() ? kModules.front() : *found;
}

std::string LowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

bool ContainsText(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) {
        return true;
    }
    return LowerAscii(haystack).find(LowerAscii(needle)) != std::string::npos;
}

std::string Tr(bool english, const char* zh, const char* en) {
    return english ? en : zh;
}

const std::string& UiFontPath() {
    static const std::string path = [] {
        std::vector<std::filesystem::path> candidates;
        char* localAppData = nullptr;
        std::size_t localAppDataLength = 0;
        if (_dupenv_s(&localAppData, &localAppDataLength, "LOCALAPPDATA") == 0 &&
            localAppData != nullptr) {
            candidates.push_back(
                std::filesystem::path(localAppData) / "Microsoft" / "Windows" / "Fonts" /
                "MesloLGMNerdFont-Regular.ttf");
            std::free(localAppData);
        }
        candidates.push_back("C:/Windows/Fonts/MesloLGMNerdFont-Regular.ttf");
        for (const auto& candidate : candidates) {
            std::error_code error;
            if (std::filesystem::exists(candidate, error)) {
                return candidate.generic_string();
            }
        }
        return std::string{};
    }();
    return path;
}

std::string UiFontFamily() {
    const std::string& path = UiFontPath();
    return path.empty() ? "Microsoft YaHei" : path;
}

std::string MonospaceFontFamily() {
    const std::string& path = UiFontPath();
    return path.empty() ? "monospace" : path;
}

std::size_t Utf8SequenceLength(const std::string& value, std::size_t index) {
    const auto lead = static_cast<unsigned char>(value[index]);
    if ((lead & 0x80u) == 0) {
        return 1;
    }
    if ((lead & 0xE0u) == 0xC0u) {
        return std::min<std::size_t>(2, value.size() - index);
    }
    if ((lead & 0xF0u) == 0xE0u) {
        return std::min<std::size_t>(3, value.size() - index);
    }
    if ((lead & 0xF8u) == 0xF0u) {
        return std::min<std::size_t>(4, value.size() - index);
    }
    return 1;
}

float ApproximateCodepointWidth(unsigned char lead, float fontSize) {
    return (lead & 0x80u) == 0 ? fontSize * 0.56f : fontSize;
}

float ApproximateTextWidth(const std::string& value, float fontSize) {
    float width = 0.0f;
    for (std::size_t index = 0; index < value.size();) {
        const auto length = Utf8SequenceLength(value, index);
        width += ApproximateCodepointWidth(static_cast<unsigned char>(value[index]), fontSize);
        index += length;
    }
    return width;
}

std::string EllipsizeToWidth(const std::string& value, float maxWidth, float fontSize) {
    if (value.empty() || maxWidth <= 0.0f) {
        return {};
    }
    if (ApproximateTextWidth(value, fontSize) <= maxWidth) {
        return value;
    }

    const std::string suffix = "...";
    const float suffixWidth = ApproximateTextWidth(suffix, fontSize);
    std::string result;
    float used = 0.0f;
    for (std::size_t index = 0; index < value.size();) {
        const auto length = Utf8SequenceLength(value, index);
        const float glyphWidth = ApproximateCodepointWidth(static_cast<unsigned char>(value[index]), fontSize);
        if (used + glyphWidth + suffixWidth > maxWidth) {
            break;
        }
        result.append(value, index, length);
        used += glyphWidth;
        index += length;
    }
    return result.empty() ? suffix : result + suffix;
}

int WrappedLineCount(const std::string& value, float maxWidth, float fontSize) {
    if (value.empty() || maxWidth <= 0.0f) {
        return 1;
    }
    int lines = 1;
    float lineWidth = 0.0f;
    for (std::size_t index = 0; index < value.size();) {
        const auto length = Utf8SequenceLength(value, index);
        if (value[index] == '\n') {
            ++lines;
            lineWidth = 0.0f;
            ++index;
            continue;
        }
        const float glyphWidth = ApproximateCodepointWidth(static_cast<unsigned char>(value[index]), fontSize);
        if (lineWidth > 0.0f && lineWidth + glyphWidth > maxWidth) {
            ++lines;
            lineWidth = glyphWidth;
        } else {
            lineWidth += glyphWidth;
        }
        index += length;
    }
    return std::max(1, lines);
}

std::string JoinValues(const std::vector<std::string>& values, const char* separator) {
    std::string result;
    for (const std::string& value : values) {
        if (value.empty()) {
            continue;
        }
        if (!result.empty()) {
            result += separator;
        }
        result += value;
    }
    return result;
}

std::string SceneLabel(MenuScene scene, bool english) {
    const auto& text = Text(english);
    switch (scene) {
        case MenuScene::File:
            return text.file;
        case MenuScene::AllFilesystemObjects:
            return text.allFilesystemObjects;
        case MenuScene::Directory:
            return text.directory;
        case MenuScene::DirectoryBackground:
            return text.directoryBackground;
        case MenuScene::Drive:
            return text.drive;
        case MenuScene::Folder:
            return text.folder;
        case MenuScene::DesktopBackground:
            return text.desktopBackground;
        case MenuScene::Extension:
            return Tr(english, "文件类型扩展", "File-type extension");
        case MenuScene::ProgId:
            return Tr(english, "ProgID", "ProgID");
        case MenuScene::New:
            return Tr(english, "新建", "New");
        case MenuScene::SendTo:
            return Tr(english, "发送到", "Send to");
        case MenuScene::OpenWith:
            return Tr(english, "打开方式", "Open with");
        case MenuScene::WinX:
            return "WinX";
        case MenuScene::Ie:
            return "IE";
    }
    return text.unknown;
}

std::string CategoryLabel(MenuCategory category, bool english) {
    const auto& text = Text(english);
    switch (category) {
        case MenuCategory::Modern:
            return text.modernCategory;
        case MenuCategory::Classic:
            return text.classicCategory;
        case MenuCategory::Unknown:
            return text.unknown;
    }
    return text.unknown;
}

std::string KindLabel(MenuItemKind kind, bool english) {
    const auto& text = Text(english);
    switch (kind) {
        case MenuItemKind::ShellVerb:
            return text.shellVerb;
        case MenuItemKind::ContextMenuHandler:
            return text.shellExtension;
        case MenuItemKind::PackagedComCommand:
            return text.packagedCom;
        case MenuItemKind::ShellNew:
            return Tr(english, "Shell 新建项", "Shell New item");
        case MenuItemKind::SendTo:
            return Tr(english, "发送到项", "Send To item");
        case MenuItemKind::OpenWith:
            return Tr(english, "打开方式命令", "Open With command");
        case MenuItemKind::WinXShortcut:
            return Tr(english, "WinX 快捷方式", "WinX shortcut");
        case MenuItemKind::IeMenuExtension:
            return Tr(english, "IE 菜单扩展", "IE menu extension");
    }
    return text.unknown;
}

std::string StateLabel(const MenuItem& item, bool english) {
    const auto& text = Text(english);
    switch (item.state) {
        case EffectiveState::Enabled:
            return item.kind == MenuItemKind::ShellVerb ? text.enabled : text.notBlocked;
        case EffectiveState::Disabled:
            return text.disabled;
        case EffectiveState::Conditional:
            return text.conditional;
        case EffectiveState::Unknown:
            return text.unknown;
    }
    return text.unknown;
}

std::string MenuStyleLabel(MenuStyle style, bool english) {
    const auto& text = Text(english);
    switch (style) {
        case MenuStyle::Modern:
            return text.modernMenu;
        case MenuStyle::Classic:
            return text.classicMenu;
        case MenuStyle::Mixed:
            return text.mixedMenu;
        case MenuStyle::Unknown:
            return text.unknown;
    }
    return text.unknown;
}

std::string FriendlyNameSourceLabel(FriendlyNameSource source) {
    switch (source) {
        case FriendlyNameSource::MuiVerb:
            return "MUIVerb";
        case FriendlyNameSource::DefaultValue:
            return "Default value";
        case FriendlyNameSource::ApprovedList:
            return "Shell Extensions Approved";
        case FriendlyNameSource::ManifestVerb:
            return "Package manifest verb";
        case FriendlyNameSource::ServerDisplayName:
            return "Package server display name";
        case FriendlyNameSource::CommandFileDescription:
            return "Command file description";
        case FriendlyNameSource::CommandFileName:
            return "Command file name";
        case FriendlyNameSource::ComServerDescription:
            return "COM server description";
        case FriendlyNameSource::ComServerFileName:
            return "COM server file name";
        case FriendlyNameSource::AssociatedTypeName:
            return "Associated type name";
        case FriendlyNameSource::FileSystemName:
            return "File system name";
        case FriendlyNameSource::PackageDisplayName:
            return "Package display name";
        case FriendlyNameSource::RegistryKeyName:
            return "Registry key name";
        case FriendlyNameSource::ClassId:
            return "CLSID";
        case FriendlyNameSource::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

std::string SupportStatusLabel(SupportStatus status, bool english) {
    switch (status) {
        case SupportStatus::Supported:
            return Tr(english, "本期可管理", "Managed in this phase");
        case SupportStatus::ReadOnly:
            return Tr(english, "只读", "Read only");
        case SupportStatus::RequiresElevation:
            return Tr(english, "需要管理员权限", "Requires administrator");
        case SupportStatus::UnsupportedByApi:
            return Tr(english, "系统/API 不支持", "Unsupported by API");
        case SupportStatus::NotApplicable:
            return Tr(english, "当前系统不适用", "Not applicable");
        case SupportStatus::Unknown:
            return Tr(english, "状态未知", "Unknown");
    }
    return Tr(english, "状态未知", "Unknown");
}

std::string FeatureStatusLabel(FeatureStatus status, bool english) {
    switch (status) {
        case FeatureStatus::Implemented:
            return Tr(english, "本期实现", "Implemented");
        case FeatureStatus::Partial:
            return Tr(english, "本期部分实现", "Partial");
        case FeatureStatus::Later:
            return Tr(english, "后续期", "Later phase");
        case FeatureStatus::UnsupportedByApi:
            return Tr(english, "系统/API 不支持", "Unsupported by API");
        case FeatureStatus::NotApplicable:
            return Tr(english, "当前系统不适用", "Not applicable");
        case FeatureStatus::Unknown:
            return Tr(english, "未知", "Unknown");
    }
    return Tr(english, "未知", "Unknown");
}

std::string RegistrationViewLabel(RegistrationView view, bool english) {
    switch (view) {
        case RegistrationView::Native64:
            return Tr(english, "64 位注册表视图", "64-bit registry view");
        case RegistrationView::Native32:
            return Tr(english, "32 位注册表视图", "32-bit registry view");
        case RegistrationView::FileSystem:
            return Tr(english, "文件系统", "File system");
        case RegistrationView::PackageManifest:
            return Tr(english, "包清单", "Package manifest");
        case RegistrationView::Unknown:
            return Tr(english, "未知", "Unknown");
    }
    return Tr(english, "未知", "Unknown");
}

std::string ThemeLabel(SystemTheme theme, bool english) {
    const auto& text = Text(english);
    switch (theme) {
        case SystemTheme::Light:
            return text.light;
        case SystemTheme::Dark:
            return text.dark;
        case SystemTheme::Unknown:
            return text.unknown;
    }
    return text.unknown;
}

std::string ScanStatusLabel(ScanStatus status, bool english) {
    const auto& text = Text(english);
    switch (status) {
        case ScanStatus::Complete:
            return text.scanComplete;
        case ScanStatus::Partial:
            return text.scanPartial;
        case ScanStatus::PermissionLimited:
            return text.scanPermissionLimited;
        case ScanStatus::Unknown:
            return text.unknown;
    }
    return text.unknown;
}

std::string CapabilityLabel(const MenuItem& item, bool english) {
    const auto& text = Text(english);
    std::vector<std::string> actions;
    if (item.capabilities.canEnable) {
        actions.push_back(Tr(english, "启用", "enable"));
    }
    if (item.capabilities.canDisable) {
        actions.push_back(Tr(english, "禁用", "disable"));
    }
    if (item.capabilities.canEdit) {
        actions.push_back(Tr(english, "编辑", "edit"));
    }
    if (item.capabilities.canDelete) {
        actions.push_back(Tr(english, "删除自建项", "delete owned"));
    }
    if (item.capabilities.canOpenRegistry) {
        actions.push_back(Tr(english, "定位注册表", "open registry"));
    }
    if (item.capabilities.canOpenFile) {
        actions.push_back(Tr(english, "定位文件", "open file"));
    }
    if (item.capabilities.canExportBackup) {
        actions.push_back(Tr(english, "导出恢复", "export recovery"));
    }
    std::string result = item.capabilities.canInspect ? text.inspectOnly : text.unknown;
    if (!actions.empty()) {
        result += (english ? ": " : "：") + JoinValues(actions, english ? ", " : "、");
    }
    result += english ? "; " : "；";
    result += item.capabilities.requiresElevation ? text.elevationRequired : text.noElevationRequired;
    return result;
}

std::string DiagnosticSummary(const std::vector<Diagnostic>& diagnostics) {
    std::string result;
    for (const Diagnostic& diagnostic : diagnostics) {
        if (!result.empty()) {
            result += "\n";
        }
        result += "[";
        if (diagnostic.category != winbutler::shell::DiagnosticCategory::General) {
            result += winbutler::shell::DiagnosticCategoryName(diagnostic.category);
            result += "/";
        }
        result += winbutler::shell::DiagnosticSeverityName(diagnostic.severity);
        result += "] ";
        result += diagnostic.code;
        result += ": ";
        result += diagnostic.message;
    }
    return result;
}

std::size_t WarningCount(const AppState& state) {
    if (!state.snapshot) {
        return 0;
    }
    std::size_t count = 0;
    for (const Diagnostic& diagnostic : state.snapshot->diagnostics) {
        if (diagnostic.severity != DiagnosticSeverity::Info) {
            ++count;
        }
    }
    for (const MenuItem& item : state.snapshot->items) {
        for (const Diagnostic& diagnostic : item.diagnostics) {
            if (diagnostic.severity != DiagnosticSeverity::Info) {
                ++count;
            }
        }
    }
    return count;
}

const MenuItem* SelectedItem(const AppState& state) {
    if (!state.snapshot) {
        return nullptr;
    }
    const auto& selected = state.selectedIds.get();
    if (selected.empty()) {
        return nullptr;
    }
    const auto found = std::find_if(
        state.snapshot->items.begin(), state.snapshot->items.end(),
        [&](const MenuItem& item) { return item.stableId == selected.front(); });
    return found == state.snapshot->items.end() ? nullptr : &*found;
}

void ApplyScanResult(AppState* state, const ScanResult& result, bool fromCache) {
    const auto previousSelection = state->selectedIds.get();
    state->snapshot = std::make_shared<const ScanResult>(result);
    state->systemDark = result.systemTheme == SystemTheme::Dark;
    state->snapshotFromCache = fromCache;
    if (!fromCache) {
        state->scanning = false;
        state->cacheValidating = false;
    }
    state->error.clear();

    if (!previousSelection.empty()) {
        const auto stillPresent = std::find_if(result.items.begin(), result.items.end(), [&](const MenuItem& item) {
            return item.stableId == previousSelection.front();
        });
        state->selectedIds.set(stillPresent == result.items.end() ? std::vector<std::string>{}
                                                                  : previousSelection);
    }
    ++state->revision;
}

void StartScan(AppState* state, bool restart) {
    state->scanning = true;
    state->cacheValidating = state->snapshotFromCache;
    state->error.clear();
    if (restart) {
        std::string cacheError;
        winbutler::shell::DeleteContextMenuSnapshotCache(&cacheError);
        state->cacheFingerprint = 0;
        state->cacheInvalidated = false;
        state->snapshotFromCache = false;
        state->cacheValidating = false;
    }
    const std::uint64_t expectedFingerprint = state->cacheFingerprint;
    auto work = [expectedFingerprint] {
        ScanWorkResult workResult;
        workResult.snapshot = winbutler::shell::ScanReadOnly();
        std::string fingerprintError;
        workResult.fingerprint =
            winbutler::shell::ComputeContextMenuSnapshotFingerprint(&fingerprintError);
        workResult.cacheFingerprintMatched =
            expectedFingerprint != 0 && workResult.fingerprint == expectedFingerprint;
        std::string cacheError;
        winbutler::shell::SaveContextMenuSnapshotCache(
            workResult.snapshot,
            workResult.fingerprint,
            &cacheError);
        return workResult;
    };
    auto then = [state, expectedFingerprint](const app::async::Result<ScanWorkResult>& result) {
        if (result.ok) {
            ApplyScanResult(state, result.value.snapshot, false);
            state->cacheFingerprint = result.value.fingerprint;
            state->cacheInvalidated =
                expectedFingerprint != 0 && !result.value.cacheFingerprintMatched;
            ++state->revision;
        } else {
            state->scanning = false;
            state->cacheValidating = false;
            state->error = result.error;
        }
    };
    if (restart) {
        app::async::restart("winbutler.scan", work, then);
    } else {
        app::async::runOnce("winbutler.scan", work, then);
    }
}

std::string OperationLabel(ContextMenuOperationKind kind, bool english) {
    switch (kind) {
        case ContextMenuOperationKind::Enable:
            return Tr(english, "启用", "Enable");
        case ContextMenuOperationKind::Disable:
            return Tr(english, "禁用", "Disable");
        case ContextMenuOperationKind::Edit:
            return Tr(english, "编辑", "Edit");
        case ContextMenuOperationKind::Rename:
            return Tr(english, "重命名", "Rename");
        case ContextMenuOperationKind::ChangeIcon:
            return Tr(english, "更改图标", "Change icon");
        case ContextMenuOperationKind::EditCommand:
            return Tr(english, "编辑命令", "Edit command");
        case ContextMenuOperationKind::CreateCustom:
            return Tr(english, "添加自定义项", "Add custom item");
        case ContextMenuOperationKind::DeleteOwned:
            return Tr(english, "删除自建项", "Delete owned item");
        case ContextMenuOperationKind::ExportBackup:
            return Tr(english, "导出恢复", "Export recovery");
        case ContextMenuOperationKind::RestoreBackup:
            return Tr(english, "恢复备份", "Restore backup");
    }
    return Tr(english, "操作", "Operation");
}

void BeginOperationPreview(
    AppState* state,
    const MenuItem& item,
    const ContextMenuOperationRequest& request) {
    state->showActionDialog = true;
    state->actionKind = request.kind;
    state->actionPreview = false;
    state->actionBusy = true;
    state->actionError.clear();
    state->pendingPlan.reset();
    ++state->revision;
    auto work = [item, request] { return winbutler::shell::PrepareContextMenuChange(item, request); };
    auto then = [state](const app::async::Result<ContextMenuChangePlan>& result) {
        state->actionBusy = false;
        if (result.ok) {
            state->pendingPlan = std::make_shared<ContextMenuChangePlan>(result.value);
            state->actionPreview = true;
            if (!result.value.allowed) {
                state->actionError = result.value.error.empty()
                    ? Tr(state->english, "该操作当前不可用。", "This operation is unavailable.")
                    : result.value.error;
            }
        } else {
            state->actionError = result.error;
        }
        ++state->revision;
    };
    app::async::runOnce("winbutler.prepare-change", work, then);
}

void OpenEditForm(AppState* state, const MenuItem& item) {
    state->actionKind = ContextMenuOperationKind::Edit;
    state->formScene = item.scene;
    state->formName = item.displayName;
    state->formIcon = item.icon;
    state->formCommand = item.command;
    state->showActionDialog = true;
    state->actionPreview = false;
    state->actionBusy = false;
    state->actionError.clear();
    state->pendingPlan.reset();
    ++state->revision;
}

void OpenCustomForm(AppState* state) {
    state->actionKind = ContextMenuOperationKind::CreateCustom;
    state->formScene = MenuScene::File;
    state->formName.clear();
    state->formIcon.clear();
    state->formCommand.clear();
    state->showActionDialog = true;
    state->actionPreview = false;
    state->actionBusy = false;
    state->actionError.clear();
    state->pendingPlan.reset();
    ++state->revision;
}

void SubmitEditForm(AppState* state, const MenuItem& item) {
    ContextMenuOperationRequest request;
    request.kind = state->actionKind;
    request.scene = state->formScene;
    request.displayName = state->formName;
    request.icon = state->formIcon;
    request.command = state->formCommand;
    BeginOperationPreview(state, item, request);
}

void SubmitCustomForm(AppState* state) {
    ContextMenuOperationRequest request;
    request.kind = ContextMenuOperationKind::CreateCustom;
    request.scene = state->formScene;
    request.displayName = state->formName;
    request.icon = state->formIcon;
    request.command = state->formCommand;
    MenuItem placeholder;
    placeholder.stableId = "custom-form";
    BeginOperationPreview(state, placeholder, request);
}

void BeginSimplePreview(AppState* state, const MenuItem& item, ContextMenuOperationKind kind) {
    ContextMenuOperationRequest request;
    request.kind = kind;
    BeginOperationPreview(state, item, request);
}

void BeginRestorePreview(AppState* state) {
    if (state->lastBackupPath.empty()) {
        state->actionResult = {};
        state->actionResult.message =
            Tr(state->english, "当前会话还没有可恢复的备份。", "No recovery backup is available in this session.");
        state->showResultDialog = true;
        ++state->revision;
        return;
    }
    auto plan = std::make_shared<ContextMenuChangePlan>();
    plan->allowed = true;
    plan->kind = ContextMenuOperationKind::RestoreBackup;
    plan->title = Tr(state->english, "恢复最近备份", "Restore latest backup");
    plan->target = Tr(state->english, "本地注册表备份", "Local registry backup");
    plan->effect = Tr(
        state->english,
        "先比较目标树当前哈希，再恢复备份中的原始注册表树。",
        "Compare the current target-tree hash, then restore the original registry tree from backup.");
    plan->permission = Tr(state->english, "当前用户备份，不需要管理员权限。", "Current-user backup; no administrator rights.");
    plan->recoveryPath = state->lastBackupPath;
    plan->backupPath = state->lastBackupPath;
    plan->changes = {Tr(state->english, "恢复备份中的注册表树", "Restore the registry tree from backup")};
    state->pendingPlan = std::move(plan);
    state->actionKind = ContextMenuOperationKind::RestoreBackup;
    state->actionPreview = true;
    state->showActionDialog = true;
    state->actionBusy = false;
    state->actionError.clear();
    ++state->revision;
}

void ExecutePendingPlan(AppState* state) {
    if (!state->pendingPlan || !state->pendingPlan->allowed) {
        return;
    }
    const auto plan = state->pendingPlan;
    state->actionBusy = true;
    state->actionError.clear();
    ++state->revision;
    auto work = [plan] {
        return plan->kind == ContextMenuOperationKind::RestoreBackup
            ? winbutler::shell::RestoreContextMenuBackup(plan->backupPath)
            : winbutler::shell::ApplyContextMenuChange(*plan);
    };
    auto then = [state](const app::async::Result<ContextMenuChangeResult>& result) {
        state->actionBusy = false;
        if (result.ok) {
            state->actionResult = result.value;
            if (result.value.ok && !result.value.backupPath.empty()) {
                state->lastBackupPath = result.value.backupPath;
            }
            state->showActionDialog = false;
            state->showResultDialog = true;
            state->pendingPlan.reset();
            StartScan(state, true);
        } else {
            state->actionError = result.error;
        }
        ++state->revision;
    };
    app::async::runOnce("winbutler.apply-change", work, then);
}

void QueueToggleChange(
    AppState* state,
    const MenuItem& item,
    ContextMenuOperationKind kind) {
    const std::string key = PendingKey(item, kind);
    const auto existing = state->pendingChanges.find(key);
    if (existing != state->pendingChanges.end()) {
        state->pendingChanges.erase(existing);
        ++state->revision;
        return;
    }
    if (state->snapshotFromCache) {
        state->actionResult = {};
        state->actionResult.message = Tr(
            state->english,
            "当前显示的是缓存快照。请等待后台扫描完成后再加入待应用更改。",
            "The current view is a cached snapshot. Wait for the background scan before queuing changes.");
        state->showResultDialog = true;
        ++state->revision;
        return;
    }
    if (state->preparingChanges) {
        return;
    }

    ContextMenuOperationRequest request;
    request.kind = kind;
    state->preparingChanges = true;
    state->actionError.clear();
    ++state->revision;
    auto work = [item, request] { return winbutler::shell::PrepareContextMenuChange(item, request); };
    auto then = [state, key](const app::async::Result<ContextMenuChangePlan>& result) {
        state->preparingChanges = false;
        if (result.ok && result.value.allowed) {
            state->pendingChanges[key] = result.value;
        } else {
            state->actionResult = {};
            state->actionResult.message = result.ok
                ? (result.value.error.empty()
                        ? Tr(state->english, "无法加入待应用更改。", "Unable to queue the change.")
                        : result.value.error)
                : result.error;
            state->showResultDialog = true;
        }
        ++state->revision;
    };
    app::async::runOnce("winbutler.prepare-batch-change", work, then);
}

void DiscardPendingChanges(AppState* state) {
    state->pendingChanges.clear();
    state->showBatchDialog = false;
    ++state->revision;
}

void BeginBatchPreview(AppState* state) {
    if (state->pendingChanges.empty()) {
        return;
    }
    state->showBatchDialog = true;
    state->batchBusy = false;
    state->actionError.clear();
    ++state->revision;
}

void ExecutePendingBatch(AppState* state) {
    if (state->pendingChanges.empty() || state->batchBusy) {
        return;
    }
    std::vector<ContextMenuChangePlan> plans;
    plans.reserve(state->pendingChanges.size());
    for (const auto& [key, plan] : state->pendingChanges) {
        (void)key;
        plans.push_back(plan);
    }
    state->batchBusy = true;
    state->actionError.clear();
    ++state->revision;
    auto work = [plans] { return winbutler::shell::ApplyContextMenuChangeBatch(plans); };
    auto then = [state](const app::async::Result<ContextMenuBatchResult>& result) {
        state->batchBusy = false;
        if (!result.ok) {
            state->actionError = result.error;
            ++state->revision;
            return;
        }
        state->actionResult = {};
        state->actionResult.ok = result.value.ok;
        state->actionResult.rolledBack = result.value.rolledBack;
        state->actionResult.message = result.value.message;
        state->actionResult.verification = result.value.verification;
        state->actionResult.backupPath = result.value.manifestPath;
        state->actionResult.changes = result.value.changes;
        if (result.value.ok) {
            if (!result.value.manifestPath.empty()) {
                state->undoManifests.push_back(result.value.manifestPath);
            }
            state->pendingChanges.clear();
            state->showBatchDialog = false;
            StartScan(state, true);
        }
        state->showResultDialog = true;
        ++state->revision;
    };
    app::async::runOnce("winbutler.apply-batch", work, then);
}

void UndoLastBatch(AppState* state) {
    if (state->undoManifests.empty() || state->batchBusy) {
        return;
    }
    const std::string manifestPath = state->undoManifests.back();
    state->batchBusy = true;
    state->actionError.clear();
    ++state->revision;
    auto work = [manifestPath] {
        return winbutler::shell::UndoContextMenuChangeBatch(manifestPath);
    };
    auto then = [state, manifestPath](const app::async::Result<ContextMenuBatchResult>& result) {
        state->batchBusy = false;
        if (!result.ok) {
            state->actionResult = {};
            state->actionResult.message = result.error;
            state->showResultDialog = true;
            ++state->revision;
            return;
        }
        state->actionResult = {};
        state->actionResult.ok = result.value.ok;
        state->actionResult.message = result.value.message;
        state->actionResult.verification = result.value.verification;
        state->actionResult.backupPath = result.value.manifestPath;
        state->actionResult.changes = result.value.changes;
        if (result.value.ok) {
            if (!state->undoManifests.empty() && state->undoManifests.back() == manifestPath) {
                state->undoManifests.pop_back();
            }
            StartScan(state, true);
        }
        state->showResultDialog = true;
        ++state->revision;
    };
    app::async::runOnce("winbutler.undo-batch", work, then);
}

void OpenLocation(AppState* state, const MenuItem& item, bool registry) {
    std::string message;
    const bool ok = registry
        ? winbutler::shell::OpenRegistryLocation(item, &message)
        : winbutler::shell::OpenItemFileLocation(item, &message);
    state->actionResult = {};
    state->actionResult.ok = ok;
    state->actionResult.message = message.empty()
        ? (ok ? Tr(state->english, "已打开位置。", "Location opened.") : Tr(state->english, "无法打开位置。", "Unable to open location."))
        : message;
    state->showResultDialog = true;
    ++state->revision;
}

void BeginInitialScan(AppState* state) {
    if (state->scanRequested) {
        return;
    }
    state->scanRequested = true;
    ContextMenuSnapshotCache cache;
    std::string cacheError;
    if (winbutler::shell::LoadContextMenuSnapshotCache(&cache, &cacheError)) {
        ApplyScanResult(state, cache.snapshot, true);
        state->cacheFingerprint = cache.fingerprint;
    }
    StartScan(state, false);
}

bool SupportsShellMenuPreview(MenuScene scene) {
    return scene == MenuScene::File || scene == MenuScene::Directory ||
        scene == MenuScene::DirectoryBackground || scene == MenuScene::Drive ||
        scene == MenuScene::DesktopBackground;
}

void LoadShellMenuPreview(AppState* state) {
    const MenuScene scene = state->snapshot && state->sceneFilter > 0
        ? static_cast<MenuScene>(state->sceneFilter - 1)
        : MenuScene::File;
    if (!SupportsShellMenuPreview(scene)) {
        state->actionResult = {};
        state->actionResult.message = Tr(
            state->english,
            "当前场景没有可用的 Shell 菜单预览目标，请选择文件、目录、文件夹背景、驱动器或桌面背景。",
            "No Shell menu preview target is available for this scene. Select a file, directory, folder background, drive, or desktop background.");
        state->showShellPreviewDialog = false;
        state->showResultDialog = true;
        ++state->revision;
        return;
    }
    state->showShellPreviewDialog = false;
    state->loadingShellPreview = true;
    state->shellPreviewError.clear();
    state->menuSource = MenuSource::Registry;
    ++state->revision;
    auto work = [scene] { return winbutler::shell::ProbeShellMenu(scene); };
    auto then = [state](const app::async::Result<ShellMenuPreview>& result) {
        state->loadingShellPreview = false;
        if (result.ok && result.value.ok) {
            state->shellPreview = std::make_shared<ShellMenuPreview>(result.value);
            state->menuSource = MenuSource::ShellApi;
            state->categoryFilter = 0;
            state->menuScroll.set(0.0f);
        } else {
            state->shellPreviewError = result.ok ? result.value.error : result.error;
            state->menuSource = MenuSource::Registry;
        }
        ++state->revision;
    };
    app::async::runOnce("winbutler.shell-menu-preview", work, then);
}

void RequestShellMenuPreview(AppState* state) {
    if (state->menuSource == MenuSource::ShellApi) {
        state->menuSource = MenuSource::Registry;
        ++state->revision;
        return;
    }
    const MenuScene scene = state->snapshot && state->sceneFilter > 0
        ? static_cast<MenuScene>(state->sceneFilter - 1)
        : MenuScene::File;
    if (!SupportsShellMenuPreview(scene)) {
        state->actionResult = {};
        state->actionResult.message = Tr(
            state->english,
            "当前场景没有可用的 Shell 菜单预览目标。",
            "No Shell menu preview target is available for the current scene.");
        state->showResultDialog = true;
        ++state->revision;
        return;
    }
    if (state->shellPreview && !state->shellPreview->modern &&
        state->shellPreview->ok && state->shellPreview->scene == scene) {
        state->menuSource = MenuSource::ShellApi;
        state->categoryFilter = 0;
        state->menuScroll.set(0.0f);
        ++state->revision;
        return;
    }
    state->showShellPreviewDialog = true;
    ++state->revision;
}

void LoadModernMenuCapture(AppState* state) {
    const MenuScene scene = state->snapshot && state->sceneFilter > 0
        ? static_cast<MenuScene>(state->sceneFilter - 1)
        : MenuScene::File;
    state->showModernCaptureDialog = false;
    state->loadingModernCapture = true;
    state->shellPreviewError.clear();
    state->menuSource = MenuSource::Registry;
    ++state->revision;
    auto work = [scene] { return winbutler::shell::ProbeModernMenu(scene, 6000); };
    auto then = [state](const app::async::Result<ShellMenuPreview>& result) {
        state->loadingModernCapture = false;
        if (result.ok && result.value.ok) {
            state->shellPreview = std::make_shared<ShellMenuPreview>(result.value);
            state->menuSource = MenuSource::ModernCapture;
            state->categoryFilter = 0;
            state->menuScroll.set(0.0f);
        } else {
            state->shellPreviewError = result.ok ? result.value.error : result.error;
            state->menuSource = MenuSource::Registry;
        }
        ++state->revision;
    };
    app::async::runOnce("winbutler.modern-menu-capture", work, then);
}

void RequestModernMenuCapture(AppState* state) {
    if (state->menuSource == MenuSource::ModernCapture) {
        state->menuSource = MenuSource::Registry;
        ++state->revision;
        return;
    }
    const MenuScene scene = state->snapshot && state->sceneFilter > 0
        ? static_cast<MenuScene>(state->sceneFilter - 1)
        : MenuScene::File;
    if (state->shellPreview && state->shellPreview->modern && state->shellPreview->scene == scene) {
        state->menuSource = MenuSource::ModernCapture;
        state->categoryFilter = 0;
        state->menuScroll.set(0.0f);
        ++state->revision;
        return;
    }
    state->showModernCaptureDialog = true;
    ++state->revision;
}

bool MenuItemMatchesSearch(const MenuItem& item, const std::string& search) {
    return search.empty() || ContainsText(item.displayName, search) ||
        ContainsText(item.registryPath, search) || ContainsText(item.clsid, search) ||
        ContainsText(item.command, search) || ContainsText(item.extensionType, search) ||
        ContainsText(item.handler, search) || ContainsText(item.sourcePath, search);
}

bool IsTechnicalMenuItem(const MenuItem& item) {
    const std::string lower = LowerAscii(item.displayName);
    return lower.rfind("ms-resource:", 0) == 0 || lower.find("appext") != std::string::npos ||
        item.displayName == "现代上下文菜单扩展" || item.displayName == "未知 Shell 扩展" ||
        item.displayName == "HRContextMenu";
}

std::string PendingKey(const MenuItem& item, ContextMenuOperationKind kind) {
    return item.stableId + "|" + std::to_string(static_cast<int>(kind));
}

const ContextMenuChangePlan* PendingPlanForItem(
    const AppState& state,
    const std::string& stableId) {
    const auto found = std::find_if(
        state.pendingChanges.begin(),
        state.pendingChanges.end(),
        [&](const auto& entry) {
            return entry.second.stableId == stableId;
        });
    return found == state.pendingChanges.end() ? nullptr : &found->second;
}

bool MatchesStateFilter(const MenuItem& item, StateFilter filter) {
    switch (filter) {
        case StateFilter::All:
            return true;
        case StateFilter::Enabled:
            return item.state == EffectiveState::Enabled;
        case StateFilter::Disabled:
            return item.state == EffectiveState::Disabled;
        case StateFilter::Conditional:
            return item.state == EffectiveState::Conditional;
        case StateFilter::Unknown:
            return item.state == EffectiveState::Unknown;
        case StateFilter::RequiresElevation:
            return item.requiresElevation || item.capabilities.requiresElevation ||
                item.supportStatus == SupportStatus::RequiresElevation;
        case StateFilter::ReadOnly:
            return item.supportStatus == SupportStatus::ReadOnly ||
                item.supportStatus == SupportStatus::UnsupportedByApi ||
                item.supportStatus == SupportStatus::NotApplicable;
    }
    return true;
}

std::string StateFilterLabel(StateFilter filter, bool english, bool compact = false) {
    switch (filter) {
        case StateFilter::All:
            return Tr(english, "全部", "All");
        case StateFilter::Enabled:
            return Tr(english, compact ? "启用" : "已启用", compact ? "On" : "Enabled");
        case StateFilter::Disabled:
            return Tr(english, compact ? "禁用" : "已禁用", compact ? "Off" : "Disabled");
        case StateFilter::Conditional:
            return Tr(english, "条件可见", "Conditional");
        case StateFilter::Unknown:
            return Tr(english, "未知", "Unknown");
        case StateFilter::RequiresElevation:
            return Tr(english, compact ? "需管理员" : "需要管理员权限", compact ? "Elevated" : "Requires administrator");
        case StateFilter::ReadOnly:
            return Tr(english, "只读", "Read only");
    }
    return Tr(english, "全部", "All");
}

std::size_t CountStateFilter(const AppState& state, StateFilter filter) {
    if (!state.snapshot) {
        return 0;
    }
    const std::string search = state.search.get();
    std::size_t count = 0;
    for (const MenuItem& item : state.snapshot->items) {
        if (state.categoryFilter == 1 && item.category != MenuCategory::Modern) {
            continue;
        }
        if (state.categoryFilter == 2 && item.category != MenuCategory::Classic) {
            continue;
        }
        if (state.sceneFilter > 0 && static_cast<int>(item.scene) != state.sceneFilter - 1) {
            continue;
        }
        if (!MenuItemMatchesSearch(item, search) || !MatchesStateFilter(item, filter)) {
            continue;
        }
        ++count;
    }
    return count;
}

std::size_t SceneItemCount(const AppState& state, MenuScene scene) {
    if (!state.snapshot) {
        return 0;
    }
    return static_cast<std::size_t>(std::count_if(
        state.snapshot->items.begin(),
        state.snapshot->items.end(),
        [&](const MenuItem& item) { return item.scene == scene; }));
}

std::string ItemSubtitle(const MenuItem& item, bool english) {
    std::string subtitle = KindLabel(item.kind, english);
    subtitle += "  ·  ";
    subtitle += CategoryLabel(item.category, english);
    subtitle += "  ·  ";
    subtitle += item.registrationView == RegistrationView::FileSystem
        ? Tr(english, "文件系统", "File system")
        : winbutler::shell::HiveName(item.hive);
    if (item.requiresElevation || item.capabilities.requiresElevation) {
        subtitle += Tr(english, "  ·  需管理员", "  ·  Elevated");
    }
    return subtitle;
}

std::shared_ptr<const std::vector<MenuRow>> BuildMenuRows(const AppState& state) {
    auto rows = std::make_shared<std::vector<MenuRow>>();
    if (!state.snapshot) {
        return rows;
    }

    const std::string search = state.search.get();
    std::map<std::string, const MenuItem*> allById;
    std::vector<const MenuItem*> scoped;
    for (const MenuItem& item : state.snapshot->items) {
        allById[item.stableId] = &item;
        if (state.categoryFilter == 1 && item.category != MenuCategory::Modern) {
            continue;
        }
        if (state.categoryFilter == 2 && item.category != MenuCategory::Classic) {
            continue;
        }
        if (state.sceneFilter > 0 && static_cast<int>(item.scene) != state.sceneFilter - 1) {
            continue;
        }
        if (!MatchesStateFilter(item, state.stateFilter)) {
            continue;
        }
        scoped.push_back(&item);
    }

    std::set<std::string> included;
    if (search.empty()) {
        for (const MenuItem* item : scoped) {
            included.insert(item->stableId);
        }
    } else {
        for (const MenuItem* item : scoped) {
            if (!MenuItemMatchesSearch(*item, search)) {
                continue;
            }
            const MenuItem* current = item;
            while (current != nullptr && included.insert(current->stableId).second) {
                if (current->parentStableId.empty()) {
                    break;
                }
                const auto parent = allById.find(current->parentStableId);
                current = parent == allById.end() ? nullptr : parent->second;
            }
        }
    }

    std::map<std::string, std::vector<const MenuItem*>> children;
    std::vector<const MenuItem*> roots;
    std::set<std::string> packagedMenuKeys;
    for (const MenuItem* item : scoped) {
        if (!included.count(item->stableId)) {
            continue;
        }
        if (item->kind == MenuItemKind::PackagedComCommand) {
            const std::string key =
                item->displayName + "|" + item->clsid + "|" + item->packageFamilyName + "|" +
                winbutler::shell::SceneName(item->scene);
            if (!packagedMenuKeys.insert(key).second) {
                continue;
            }
        }
        if (!item->parentStableId.empty() && included.count(item->parentStableId)) {
            children[item->parentStableId].push_back(item);
        } else {
            roots.push_back(item);
        }
    }
    for (auto& [parent, items] : children) {
        std::sort(items.begin(), items.end(), [](const MenuItem* left, const MenuItem* right) {
            if (left->menuDepth != right->menuDepth) {
                return left->menuDepth < right->menuDepth;
            }
            return left->displayName < right->displayName;
        });
    }
    std::sort(roots.begin(), roots.end(), [](const MenuItem* left, const MenuItem* right) {
        if (left->category != right->category) {
            return left->category < right->category;
        }
        if (left->scene != right->scene) {
            return left->scene < right->scene;
        }
        if (left->kind != right->kind) {
            return left->kind < right->kind;
        }
        return left->displayName < right->displayName;
    });

    std::function<void(const MenuItem*, int)> appendItem = [&](const MenuItem* item, int depth) {
        const auto child = children.find(item->stableId);
        const bool hasChildren = child != children.end() && !child->second.empty();
        const bool expanded = hasChildren && state.expandedNodes.count(item->stableId) != 0;
        rows->push_back({
            item->stableId,
            item->parentStableId,
            item->displayName,
            item->iconPngPath,
            StateLabel(*item, state.english),
            SupportStatusLabel(item->supportStatus, state.english),
            item->category,
            item->scene,
            item->state,
            depth,
            false,
            expanded,
            hasChildren,
            IsTechnicalMenuItem(*item),
        });
        rows->back().subtitle = ItemSubtitle(*item, state.english);
        rows->back().pending = PendingPlanForItem(state, item->stableId) != nullptr;
        if (!expanded) {
            return;
        }
        for (const MenuItem* childItem : child->second) {
            appendItem(childItem, depth + 1);
        }
    };

    const auto appendCategory = [&](MenuCategory category, const std::string& sectionId, const std::string& title) {
        std::vector<const MenuItem*> categoryRoots;
        for (const MenuItem* root : roots) {
            if (root->category == category) {
                categoryRoots.push_back(root);
            }
        }
        if (categoryRoots.empty()) {
            return;
        }
        std::size_t categoryTotal = 0;
        for (const MenuItem* item : scoped) {
            if (item->category == category && included.count(item->stableId)) {
                ++categoryTotal;
            }
        }
        if (state.categoryFilter == 0) {
            const bool collapsed = state.collapsedSections.count(sectionId) != 0;
            rows->push_back({
                sectionId,
                {},
                title + "  " + std::to_string(categoryTotal),
                {},
                {},
                {},
                category,
                categoryRoots.front()->scene,
                EffectiveState::Enabled,
                0,
                true,
                !collapsed,
                true,
                false,
            });
            if (collapsed) {
                return;
            }
        }
        std::vector<const MenuItem*> normalRoots;
        std::vector<const MenuItem*> technicalRoots;
        for (const MenuItem* root : categoryRoots) {
            (IsTechnicalMenuItem(*root) ? technicalRoots : normalRoots).push_back(root);
        }
        for (const MenuItem* root : normalRoots) {
            appendItem(root, 0);
        }
        if (!technicalRoots.empty()) {
            const std::string technicalId = sectionId + "|technical";
            const bool technicalExpanded = state.expandedNodes.count(technicalId) != 0;
            rows->push_back({
                technicalId,
                {},
                Tr(state.english, "未解析或资源引用", "Unresolved or resource-backed") +
                    "  " + std::to_string(technicalRoots.size()),
                {},
                {},
                {},
                category,
                technicalRoots.front()->scene,
                EffectiveState::Unknown,
                0,
                true,
                technicalExpanded,
                true,
                false,
            });
            if (technicalExpanded) {
                for (const MenuItem* root : technicalRoots) {
                    appendItem(root, 1);
                }
            }
        }
    };

    appendCategory(MenuCategory::Modern, "section|modern",
        Tr(state.english, "Windows 11 现代菜单（Packaged COM 来源）", "Windows 11 modern menu (Packaged COM source)"));
    appendCategory(MenuCategory::Classic, "section|classic",
        Tr(state.english, "经典上下文菜单", "Classic context menu"));
    appendCategory(MenuCategory::Unknown, "section|unknown",
        Tr(state.english, "未分类菜单项", "Unclassified menu items"));
    return rows;
}

std::string NormalizeMenuLabel(const std::string& value) {
    std::string result;
    result.reserve(value.size());
    for (const char ch : value) {
        if (ch == '&') {
            continue;
        }
        result.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    const std::size_t accelerator = result.rfind("(");
    if (accelerator != std::string::npos && result.size() - accelerator <= 4) {
        result.erase(accelerator);
    }
    return result;
}

std::string StripMenuAccelerators(const std::string& value) {
    std::string result;
    result.reserve(value.size());
    for (const char ch : value) {
        if (ch != '&') {
            result.push_back(ch);
        }
    }
    return result;
}

const MenuItem* MatchShellPreviewItem(const AppState& state, MenuScene scene, const std::string& label) {
    if (!state.snapshot) {
        return nullptr;
    }
    const std::string normalized = NormalizeMenuLabel(label);
    for (const MenuItem& item : state.snapshot->items) {
        if (item.scene != scene || item.displayName.empty()) {
            continue;
        }
        const std::string itemLabel = NormalizeMenuLabel(item.displayName);
        if (itemLabel == normalized || itemLabel.find(normalized) != std::string::npos ||
            normalized.find(itemLabel) != std::string::npos) {
            return &item;
        }
    }
    return nullptr;
}

bool ShellPreviewNodeMatches(const ShellMenuPreviewNode& node, const std::string& search) {
    if (search.empty() || ContainsText(node.displayName, search) || ContainsText(node.verb, search)) {
        return true;
    }
    return std::any_of(node.children.begin(), node.children.end(), [&](const auto& child) {
        return ShellPreviewNodeMatches(child, search);
    });
}

std::shared_ptr<const std::vector<MenuRow>> BuildShellPreviewRows(const AppState& state) {
    auto rows = std::make_shared<std::vector<MenuRow>>();
    if (!state.shellPreview || !state.shellPreview->ok) {
        return rows;
    }
    const std::string search = state.search.get();
    const MenuScene scene = state.shellPreview->scene;
    const bool modern = state.shellPreview->modern;
    const MenuCategory category = modern ? MenuCategory::Modern : MenuCategory::Classic;
    rows->push_back({
        "shell-preview|header",
        {},
        modern
            ? Tr(state.english, "Windows 11 现代菜单（UI Automation）", "Windows 11 modern menu (UI Automation)")
            : Tr(state.english, "Shell API 实际菜单", "Shell API menu"),
        {},
        {},
        {},
        category,
        scene,
        EffectiveState::Enabled,
        0,
        true,
        true,
        false,
        false,
        {},
        false,
    });

    std::function<void(const ShellMenuPreviewNode&, int)> append =
        [&](const ShellMenuPreviewNode& node, int depth) {
            if (!ShellPreviewNodeMatches(node, search)) {
                return;
            }
            const MenuItem* matched = node.separator
                ? nullptr
                : MatchShellPreviewItem(state, scene, node.displayName);
            const bool hasChildren = !node.children.empty();
            const bool expanded = hasChildren && state.expandedNodes.count(node.stableId) != 0;
            rows->push_back({
                node.stableId,
                {},
                node.separator ? std::string{} : StripMenuAccelerators(node.displayName),
                matched != nullptr ? matched->iconPngPath : std::string{},
                node.enabled ? Tr(state.english, "启用", "Enabled") : Tr(state.english, "禁用", "Disabled"),
                "Shell API",
                category,
                scene,
                node.enabled ? EffectiveState::Enabled : EffectiveState::Disabled,
                depth,
                false,
                expanded,
                hasChildren,
                false,
                matched != nullptr ? matched->stableId : std::string{},
                node.separator,
            });
            if (expanded) {
                for (const ShellMenuPreviewNode& child : node.children) {
                    append(child, depth + 1);
                }
            }
        };

    for (const ShellMenuPreviewNode& node : state.shellPreview->items) {
        append(node, 0);
    }
    return rows;
}

WorkbenchLayout ComputeLayout(
    const eui::Screen& screen,
    const ui::Tokens& tokens,
    const AppState& state) {
    WorkbenchLayout layout;
    layout.compactSidebar = screen.width < 900.0f;
    layout.sidebarWidth = layout.compactSidebar
        ? tokens.metrics.sidebarIconWidth
        : (screen.width < 1180.0f ? tokens.metrics.sidebarWidthCompact : tokens.metrics.sidebarWidth);
    layout.pagePadding = screen.width < 1100.0f ? tokens.metrics.pagePaddingCompact : tokens.metrics.pagePadding;
    layout.pageX = layout.sidebarWidth + layout.pagePadding;
    layout.contentWidth = std::max(0.0f, screen.width - layout.pageX - layout.pagePadding);
    layout.headerY = tokens.metrics.pageHeaderTop;
    layout.headerHeight = tokens.metrics.pageHeaderHeight;
    layout.toolbarY = layout.headerY + layout.headerHeight;
    const bool contextPage = state.page == ModulePage::ContextMenu;
    layout.toolbarHeight = contextPage ? 80.0f : tokens.metrics.toolbarHeight;
    layout.showSceneNav = contextPage && screen.width >= 1180.0f;
    if (layout.showSceneNav) {
        layout.sceneNavWidth = 156.0f;
        layout.sceneNavX = layout.pageX;
        layout.mainX = layout.sceneNavX + layout.sceneNavWidth + tokens.metrics.space12;
        layout.mainWidth =
            std::max(0.0f, layout.contentWidth - layout.sceneNavWidth - tokens.metrics.space12);
    } else {
        layout.mainX = layout.pageX;
        layout.mainWidth = layout.contentWidth;
    }
    layout.bodyY = layout.toolbarY + layout.toolbarHeight + tokens.metrics.space12;
    layout.statusY = std::max(layout.bodyY, screen.height - tokens.metrics.statusBarHeight);
    const float contentBottom = std::max(layout.bodyY, layout.statusY - tokens.metrics.space16);
    const bool showPending = contextPage &&
        (!state.pendingChanges.empty() || !state.undoManifests.empty() || state.batchBusy);
    layout.pendingHeight = showPending ? 44.0f : 0.0f;
    layout.bodyBottom = std::max(
        layout.bodyY,
        contentBottom - (showPending ? layout.pendingHeight + tokens.metrics.space12 : 0.0f));
    layout.pendingY = layout.bodyBottom + tokens.metrics.space12;
    layout.sceneNavY = layout.bodyY;
    layout.sceneNavHeight = std::max(0.0f, layout.bodyBottom - layout.bodyY);
    const float availableHeight = std::max(0.0f, layout.bodyBottom - layout.bodyY);

    layout.detailsRight = layout.mainWidth >= 820.0f;
    if (layout.detailsRight) {
        layout.detailsWidth = std::min(tokens.metrics.detailPanelWidth, layout.mainWidth * 0.38f);
        layout.tableX = layout.mainX;
        layout.tableY = layout.bodyY;
        layout.tableWidth = std::max(0.0f, layout.mainWidth - layout.detailsWidth - tokens.metrics.space12);
        layout.tableHeight = availableHeight;
        layout.detailsX = layout.tableX + layout.tableWidth + tokens.metrics.space12;
        layout.detailsY = layout.bodyY;
        layout.detailsHeight = availableHeight;
    } else {
        layout.tableX = layout.mainX;
        layout.tableY = layout.bodyY;
        layout.tableWidth = layout.mainWidth;
        layout.detailsHeight = std::clamp(
            availableHeight * 0.38f, 120.0f, tokens.metrics.detailPanelBottomHeight);
        layout.tableHeight = std::max(0.0f, availableHeight - layout.detailsHeight - tokens.metrics.space12);
        layout.detailsX = layout.mainX;
        layout.detailsY = layout.tableY + layout.tableHeight + tokens.metrics.space12;
        layout.detailsWidth = layout.mainWidth;
    }
    return layout;
}

std::string ContextSubtitle(const AppState& state) {
    const auto& text = Text(state.english);
    if (!state.error.empty()) {
        return text.scanFailed;
    }
    if (!state.snapshot) {
        return text.neverScanned;
    }
    std::string result = std::string(text.currentMenuStyle) + (state.english ? ": " : "：") +
           MenuStyleLabel(state.snapshot->menuStyle.style, state.english) +
           (state.english ? "  |  " : "  ·  ") +
           ScanStatusLabel(state.snapshot->status, state.english);
    if (state.menuSource == MenuSource::ShellApi) {
        result += (state.english ? "  |  Shell API menu" : "  ·  Shell API 实际菜单");
    } else if (state.menuSource == MenuSource::ModernCapture) {
        result += (state.english ? "  |  Modern capture" : "  ·  现代菜单捕获");
    }
    if (state.snapshotFromCache) {
        result += state.english
            ? "  |  Cached snapshot, refreshing"
            : "  ·  缓存快照，正在刷新";
    } else if (state.scanning) {
        result += state.english ? "  |  Refreshing" : "  ·  正在刷新";
    } else if (state.cacheInvalidated) {
        result += state.english ? "  |  Cache invalidated" : "  ·  缓存已失效并刷新";
    }
    return result;
}

void DrawSidebar(
    eui::Ui& ui,
    const eui::Screen& screen,
    const WorkbenchLayout& layout,
    AppState& state,
    const ui::Tokens& tokens) {
    const auto& text = Text(state.english);
    ui.rect("sidebar.background")
        .size(layout.sidebarWidth, screen.height)
        .color(tokens.color.surface)
        .build();
    ui.rect("sidebar.border")
        .position(layout.sidebarWidth - tokens.metrics.hairline, 0.0f)
        .size(tokens.metrics.hairline, screen.height)
        .color(tokens.color.border)
        .build();

    const float markSize = 28.0f;
    const float markX = layout.compactSidebar ? (layout.sidebarWidth - markSize) * 0.5f : tokens.metrics.space16;
    ui.rect("sidebar.mark")
        .position(markX, tokens.metrics.space16 + tokens.metrics.space4)
        .size(markSize, markSize)
        .color(tokens.color.accent)
        .radius(tokens.metrics.radiusControl)
        .build();
    ui.text("sidebar.mark.text")
        .position(markX, tokens.metrics.space16 + tokens.metrics.space4)
        .size(markSize, markSize)
        .text("W")
        .fontSize(tokens.metrics.fontControl)
        .fontWeight(600)
        .color(tokens.color.surface)
        .horizontalAlign(eui::HorizontalAlign::Center)
        .verticalAlign(eui::VerticalAlign::Center)
        .build();

    if (!layout.compactSidebar) {
        ui.text("sidebar.brand")
            .position(markX + markSize + tokens.metrics.space12, tokens.metrics.space16 + tokens.metrics.space4)
            .size(layout.sidebarWidth - markX - markSize - tokens.metrics.space16, tokens.metrics.lineControl)
            .text(text.appName)
            .fontSize(tokens.metrics.fontSection)
            .fontWeight(600)
            .color(tokens.color.text)
            .verticalAlign(eui::VerticalAlign::Center)
            .build();
        ui.text("sidebar.tagline")
            .position(markX + markSize + tokens.metrics.space12, tokens.metrics.space16 + tokens.metrics.space24)
            .size(layout.sidebarWidth - markX - markSize - tokens.metrics.space16, tokens.metrics.lineCaption)
            .text(text.appTagline)
            .fontSize(tokens.metrics.fontCaption)
            .color(tokens.color.textMuted)
            .verticalAlign(eui::VerticalAlign::Center)
            .build();
    }

    const float navHeight = screen.height < 620.0f ? 32.0f : tokens.metrics.navItemHeight;
    const float navGap = screen.height < 620.0f ? 2.0f : tokens.metrics.navItemGap;
    const float navX = layout.compactSidebar ? tokens.metrics.space8 : tokens.metrics.space8;
    const float navWidth = layout.sidebarWidth - tokens.metrics.space16;
    float y = 76.0f;
    for (std::size_t index = 0; index < kModules.size(); ++index) {
        const ModuleInfo& module = kModules[index];
        const bool selected = module.page == state.page;
        const std::string label = state.english ? module.enTitle : module.zhTitle;
        const eui::Color normal = selected ? tokens.color.selected : tokens.color.surface;
        components::button(ui, "sidebar.nav." + std::to_string(index))
            .position(navX, y)
            .size(navWidth, navHeight)
            .theme(tokens.component, selected)
            .icon(module.icon)
            .iconSize(15.0f)
            .fontSize(tokens.metrics.fontBody)
            .text(layout.compactSidebar ? "" : label)
            .accessibleName(label)
            .colors(normal, tokens.color.hover, tokens.color.selected)
            .textColor(selected ? tokens.color.accent : tokens.color.text)
            .iconColor(selected ? tokens.color.accent : tokens.color.textMuted)
            .radius(tokens.metrics.radiusControl)
            .border(0.0f, eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
            .shadow(0.0f, 0.0f, 0.0f, eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
            .onClick([&state, page = module.page] {
                state.page = page;
                ++state.revision;
            })
            .build();
        y += navHeight + navGap;
    }

    if (!layout.compactSidebar) {
        ui.text("sidebar.footer")
            .position(tokens.metrics.space16, screen.height - 34.0f)
            .size(layout.sidebarWidth - tokens.metrics.space24, tokens.metrics.lineCaption)
            .text(
                Tr(state.english, "HKCU 可写", "HKCU writes") + "  ·  " +
                (state.english ? ActiveModule(state).enPhase : ActiveModule(state).zhPhase))
            .fontSize(tokens.metrics.fontCaption)
            .color(tokens.color.textMuted)
            .verticalAlign(eui::VerticalAlign::Center)
            .build();
    }
}

void DrawSceneNavigation(
    eui::Ui& ui,
    const WorkbenchLayout& layout,
    AppState& state,
    const ui::Tokens& tokens) {
    if (!layout.showSceneNav) {
        return;
    }
    ui.rect("sceneNav.surface")
        .position(layout.sceneNavX, layout.sceneNavY)
        .size(layout.sceneNavWidth, layout.sceneNavHeight)
        .color(tokens.color.surface)
        .radius(tokens.metrics.radiusPanel)
        .border(tokens.metrics.hairline, tokens.color.border)
        .build();
    ui.text("sceneNav.title")
        .position(
            layout.sceneNavX + tokens.metrics.space12,
            layout.sceneNavY + tokens.metrics.space12)
        .size(layout.sceneNavWidth - tokens.metrics.space24, tokens.metrics.lineBody)
        .text(Tr(state.english, "场景导航", "Scene navigation"))
        .fontSize(tokens.metrics.fontCaption)
        .fontWeight(600)
        .color(tokens.color.textMuted)
        .build();

    const float buttonX = 0.0f;
    const float buttonWidth = layout.sceneNavWidth - tokens.metrics.space16;
    const float buttonHeight = 32.0f;
    const float gap = tokens.metrics.space4;
    const std::vector<MenuScene> basicScenes{
        MenuScene::File,
        MenuScene::Directory,
        MenuScene::DirectoryBackground,
        MenuScene::Drive,
        MenuScene::DesktopBackground,
    };
    const std::vector<MenuScene> specialScenes{
        MenuScene::AllFilesystemObjects,
        MenuScene::Folder,
        MenuScene::Extension,
        MenuScene::ProgId,
        MenuScene::New,
        MenuScene::SendTo,
        MenuScene::OpenWith,
        MenuScene::WinX,
        MenuScene::Ie,
    };
    const float contentHeight =
        40.0f + 24.0f + 36.0f +
        static_cast<float>(basicScenes.size()) * (buttonHeight + gap) +
        24.0f + 36.0f +
        static_cast<float>(specialScenes.size()) * (buttonHeight + gap) +
        12.0f;

    components::scrollView(ui, "sceneNav.scroll")
        .position(
            layout.sceneNavX + tokens.metrics.space8,
            layout.sceneNavY + 38.0f)
        .size(
            layout.sceneNavWidth - tokens.metrics.space16,
            std::max(0.0f, layout.sceneNavHeight - 46.0f))
        .theme(tokens.component)
        .scrollbarWidth(6.0f)
        .contentKey((state.english ? "en|" : "zh|") + std::to_string(state.revision))
        .content([&](eui::Ui& body, float measuredWidth, float) {
            const float width = std::min(buttonWidth, measuredWidth);
            body.stack("sceneNav.content")
                .size(width, contentHeight)
                .content([&] {
                    float y = 0.0f;
                    const auto drawButton = [&](const std::string& id,
                                                const std::string& label,
                                                unsigned int icon,
                                                bool selected,
                                                std::function<void()> click) {
                        components::button(body, id)
                            .position(buttonX, y)
                            .size(width, buttonHeight)
                            .theme(tokens.component, selected)
                            .icon(icon)
                            .iconSize(13.0f)
                            .fontSize(tokens.metrics.fontCaption)
                            .text(EllipsizeToWidth(
                                label, width - 38.0f, tokens.metrics.fontCaption))
                            .accessibleName(label)
                            .colors(
                                selected ? tokens.color.selected : tokens.color.surface,
                                tokens.color.hover,
                                tokens.color.selected)
                            .textColor(selected ? tokens.color.accent : tokens.color.text)
                            .iconColor(selected ? tokens.color.accent : tokens.color.textMuted)
                            .radius(tokens.metrics.radiusControl)
                            .border(0.0f, eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
                            .shadow(0.0f, 0.0f, 0.0f, eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
                            .onClick(std::move(click))
                            .build();
                        y += buttonHeight + gap;
                    };
                    drawButton(
                        "sceneNav.overview",
                        Tr(state.english, "概览", "Overview"),
                        0xF0E4,
                        state.overviewSelected,
                        [&state] {
                            state.overviewSelected = true;
                            state.menuSource = MenuSource::Registry;
                            state.shellPreview.reset();
                            state.shellPreviewError.clear();
                            ++state.revision;
                        });
                    drawButton(
                        "sceneNav.all",
                        Tr(state.english, "全部条目", "All items") + "  " +
                            std::to_string(state.snapshot ? state.snapshot->items.size() : 0),
                        0xF03A,
                        !state.overviewSelected && state.sceneFilter == 0,
                        [&state] {
                            state.overviewSelected = false;
                            state.sceneFilter = 0;
                            state.menuSource = MenuSource::Registry;
                            state.shellPreview.reset();
                            state.shellPreviewError.clear();
                            state.menuScroll.set(0.0f);
                            ++state.revision;
                        });
                    y += 18.0f;
                    body.text("sceneNav.basic.label")
                        .position(buttonX + tokens.metrics.space4, y)
                        .size(width, 18.0f)
                        .text(Tr(state.english, "基本对象", "Basic objects"))
                        .fontSize(tokens.metrics.fontCaption)
                        .fontWeight(600)
                        .color(tokens.color.textMuted)
                        .build();
                    y += 24.0f;
                    for (const MenuScene scene : basicScenes) {
                        drawButton(
                            "sceneNav.scene." + winbutler::shell::SceneName(scene),
                            SceneLabel(scene, state.english) + "  " +
                                std::to_string(SceneItemCount(state, scene)),
                            0xF07B,
                            !state.overviewSelected &&
                                state.sceneFilter == static_cast<int>(scene) + 1,
                            [&state, scene] {
                                state.overviewSelected = false;
                                state.sceneFilter = static_cast<int>(scene) + 1;
                                state.menuSource = MenuSource::Registry;
                                state.shellPreview.reset();
                                state.shellPreviewError.clear();
                                state.menuScroll.set(0.0f);
                                ++state.revision;
                            });
                    }
                    y += 4.0f;
                    body.text("sceneNav.special.label")
                        .position(buttonX + tokens.metrics.space4, y)
                        .size(width, 18.0f)
                        .text(Tr(state.english, "专门菜单", "Specialized menus"))
                        .fontSize(tokens.metrics.fontCaption)
                        .fontWeight(600)
                        .color(tokens.color.textMuted)
                        .build();
                    y += 24.0f;
                    for (const MenuScene scene : specialScenes) {
                        drawButton(
                            "sceneNav.scene." + winbutler::shell::SceneName(scene),
                            SceneLabel(scene, state.english) + "  " +
                                std::to_string(SceneItemCount(state, scene)),
                            0xF0C9,
                            !state.overviewSelected &&
                                state.sceneFilter == static_cast<int>(scene) + 1,
                            [&state, scene] {
                                state.overviewSelected = false;
                                state.sceneFilter = static_cast<int>(scene) + 1;
                                state.menuSource = MenuSource::Registry;
                                state.shellPreview.reset();
                                state.shellPreviewError.clear();
                                state.menuScroll.set(0.0f);
                                ++state.revision;
                            });
                    }
                })
                .build();
        })
        .build();
}

void DrawPageHeader(
    eui::Ui& ui,
    const WorkbenchLayout& layout,
    AppState& state,
    const ui::Tokens& tokens) {
    const auto& text = Text(state.english);
    const ModuleInfo& module = ActiveModule(state);
    float actionsRight = layout.pageX + layout.contentWidth;
    const float buttonGap = tokens.metrics.space8;
    const float readOnlyWidth = 82.0f;
    const float refreshWidth = 118.0f;
    const float languageWidth = state.english ? 82.0f : 92.0f;
    const bool showReadOnly = layout.contentWidth >= 700.0f;
    const bool showLanguage = layout.contentWidth >= 520.0f;
    const bool showRefresh = state.page == ModulePage::ContextMenu;
    const bool showFeatures = state.page == ModulePage::ContextMenu && layout.contentWidth >= 860.0f;
    const bool showShellMenu = state.page == ModulePage::ContextMenu && layout.contentWidth >= 900.0f;
    const bool showModernCapture = state.page == ModulePage::ContextMenu && layout.contentWidth >= 900.0f;
    const float featuresWidth = 112.0f;
    const float shellMenuWidth = 112.0f;
    const float modernCaptureWidth = 112.0f;

    if (showReadOnly) {
        actionsRight -= readOnlyWidth;
        components::button(ui, "header.readOnly")
            .position(actionsRight, layout.headerY + 20.0f)
            .size(readOnlyWidth, tokens.metrics.controlHeight)
            .theme(tokens.component, false)
            .icon(0xF023)
            .iconSize(13.0f)
            .fontSize(tokens.metrics.fontBody)
            .text(Tr(state.english, "权限范围", "Scope"))
            .radius(tokens.metrics.radiusControl)
            .border(tokens.metrics.hairline, tokens.color.border)
            .shadow(0.0f, 0.0f, 0.0f, eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
            .onClick([&state] { state.showReadOnlyDialog = true; })
            .build();
        actionsRight -= buttonGap;
    }
    if (showShellMenu) {
        actionsRight -= shellMenuWidth;
        components::button(ui, "header.shellMenu")
            .position(actionsRight, layout.headerY + 20.0f)
            .size(shellMenuWidth, tokens.metrics.controlHeight)
            .theme(tokens.component, state.menuSource == MenuSource::ShellApi)
            .icon(0xF0C9)
            .iconSize(13.0f)
            .fontSize(tokens.metrics.fontBody)
            .text(state.menuSource == MenuSource::ShellApi
                    ? Tr(state.english, "注册表视图", "Registry view")
                    : Tr(state.english, "真实菜单", "Real menu"))
            .radius(tokens.metrics.radiusControl)
            .border(tokens.metrics.hairline, tokens.color.border)
            .shadow(0.0f, 0.0f, 0.0f, eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
            .onClick([&state] { RequestShellMenuPreview(&state); })
            .build();
        actionsRight -= buttonGap;
    }
    if (showModernCapture) {
        actionsRight -= modernCaptureWidth;
        components::button(ui, "header.modernCapture")
            .position(actionsRight, layout.headerY + 20.0f)
            .size(modernCaptureWidth, tokens.metrics.controlHeight)
            .theme(tokens.component, state.menuSource == MenuSource::ModernCapture)
            .icon(0xF245)
            .iconSize(13.0f)
            .fontSize(tokens.metrics.fontBody)
            .text(state.menuSource == MenuSource::ModernCapture
                    ? Tr(state.english, "注册表视图", "Registry view")
                    : Tr(state.english, "现代捕获", "Modern capture"))
            .radius(tokens.metrics.radiusControl)
            .border(tokens.metrics.hairline, tokens.color.border)
            .shadow(0.0f, 0.0f, 0.0f, eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
            .onClick([&state] { RequestModernMenuCapture(&state); })
            .build();
        actionsRight -= buttonGap;
    }
    if (showFeatures) {
        actionsRight -= featuresWidth;
        components::button(ui, "header.features")
            .position(actionsRight, layout.headerY + 20.0f)
            .size(featuresWidth, tokens.metrics.controlHeight)
            .theme(tokens.component, false)
            .icon(0xF0C9)
            .iconSize(13.0f)
            .fontSize(tokens.metrics.fontBody)
            .text(Tr(state.english, "功能矩阵", "Feature matrix"))
            .radius(tokens.metrics.radiusControl)
            .border(tokens.metrics.hairline, tokens.color.border)
            .shadow(0.0f, 0.0f, 0.0f, eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
            .onClick([&state] {
                state.showFeatureDialog = true;
                ++state.revision;
            })
            .build();
        actionsRight -= buttonGap;
    }
    if (showRefresh) {
        actionsRight -= refreshWidth;
        components::button(ui, "header.refresh")
            .position(actionsRight, layout.headerY + 20.0f)
            .size(refreshWidth, tokens.metrics.controlHeight)
            .theme(tokens.component, true)
            .icon(0xF021)
            .iconSize(13.0f)
            .fontSize(tokens.metrics.fontBody)
            .text(state.scanning ? text.refreshing : text.refresh)
            .radius(tokens.metrics.radiusControl)
            .border(tokens.metrics.hairline, tokens.color.accent)
            .shadow(0.0f, 0.0f, 0.0f, eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
            .disabled(state.scanning)
            .onClick([&state] {
                if (!state.scanning) {
                    StartScan(&state, true);
                }
            })
            .build();
        actionsRight -= buttonGap;
    }
    if (showLanguage) {
        actionsRight -= languageWidth;
        components::button(ui, "header.language")
            .position(actionsRight, layout.headerY + 20.0f)
            .size(languageWidth, tokens.metrics.controlHeight)
            .theme(tokens.component, false)
            .icon(0xF1AB)
            .iconSize(13.0f)
            .fontSize(tokens.metrics.fontBody)
            .text(text.language)
            .radius(tokens.metrics.radiusControl)
            .border(tokens.metrics.hairline, tokens.color.border)
            .shadow(0.0f, 0.0f, 0.0f, eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
            .onClick([&state] {
                state.english = !state.english;
                ++state.revision;
            })
            .build();
    }

    const float titleWidth = std::max(120.0f, actionsRight - layout.pageX - tokens.metrics.space16);
    const std::string title = state.english ? module.enTitle : module.zhTitle;
    const std::string subtitle = state.page == ModulePage::ContextMenu
        ? ContextSubtitle(state)
        : (state.english ? module.enSubtitle : module.zhSubtitle);
    ui.text("page.title")
        .position(layout.pageX, layout.headerY + 4.0f)
        .size(titleWidth, tokens.metrics.lineTitle)
        .text(EllipsizeToWidth(title, titleWidth, tokens.metrics.fontPageTitle))
        .fontSize(tokens.metrics.fontPageTitle)
        .fontWeight(600)
        .color(tokens.color.text)
        .verticalAlign(eui::VerticalAlign::Center)
        .build();
    ui.text("page.subtitle")
        .position(layout.pageX, layout.headerY + 38.0f)
        .size(titleWidth, tokens.metrics.lineBody)
        .text(EllipsizeToWidth(subtitle, titleWidth, tokens.metrics.fontBody))
        .fontSize(tokens.metrics.fontBody)
        .color(tokens.color.textMuted)
        .verticalAlign(eui::VerticalAlign::Center)
        .build();
}

void DrawToolbar(
    eui::Ui& ui,
    const WorkbenchLayout& layout,
    AppState& state,
    const ui::Tokens& tokens) {
    const auto& text = Text(state.english);
    const float gap = tokens.metrics.space8;
    const bool showScene = !layout.showSceneNav && layout.mainWidth >= 720.0f;
    const bool showAdd = layout.mainWidth >= 800.0f;
    const float segmentedWidth = std::min(210.0f, layout.mainWidth * 0.28f);
    const float sceneWidth = showScene ? std::min(154.0f, layout.mainWidth * 0.20f) : 0.0f;
    const float addWidth = showAdd ? 132.0f : 0.0f;
    const float searchWidth = std::max(
        160.0f,
        layout.mainWidth - segmentedWidth - sceneWidth - addWidth -
            (showScene ? gap * 2.0f : gap) - (showAdd ? gap : 0.0f));

    components::InputStyle inputStyle(tokens.component);
    inputStyle.radius = tokens.metrics.radiusControl;
    inputStyle.shadow = eui::Shadow{};
    components::input(ui, "toolbar.search")
        .position(layout.mainX, layout.toolbarY)
        .size(searchWidth, tokens.metrics.controlHeight)
        .theme(tokens.component)
        .style(inputStyle)
        .fontSize(tokens.metrics.fontBody)
        .inset(10.0f)
        .placeholder(text.search)
        .accessibleName(text.search)
        .value(state.search.get())
        .onChange([&state](std::string value) {
            state.search.set(std::move(value));
            state.menuScroll.set(0.0f);
            ++state.revision;
        })
        .build();

    float x = layout.mainX + searchWidth + gap;
    components::segmented(ui, "toolbar.category")
        .position(x, layout.toolbarY)
        .size(segmentedWidth, tokens.metrics.fieldHeight)
        .items({text.allCategories, text.modernCategory, text.classicCategory})
        .selected(state.categoryFilter)
        .fontSize(tokens.metrics.fontBody)
        .theme(tokens.component)
        .onChange([&state](int value) {
            if (value == state.categoryFilter) {
                return;
            }
            state.categoryFilter = std::clamp(value, 0, 2);
            state.menuSource = MenuSource::Registry;
            state.shellPreview.reset();
            state.shellPreviewError.clear();
            state.overviewSelected = false;
            state.menuScroll.set(0.0f);
            ++state.revision;
        })
        .build();
    x += segmentedWidth + gap;

    if (showScene) {
        std::vector<std::string> scenes{text.allScenes};
        for (const MenuScene scene : {
                 MenuScene::File,
                 MenuScene::AllFilesystemObjects,
                 MenuScene::Directory,
                 MenuScene::DirectoryBackground,
                 MenuScene::Drive,
                 MenuScene::Folder,
                 MenuScene::DesktopBackground,
                 MenuScene::Extension,
                 MenuScene::ProgId,
                 MenuScene::New,
                 MenuScene::SendTo,
                 MenuScene::OpenWith,
                 MenuScene::WinX,
                 MenuScene::Ie,
             }) {
            scenes.push_back(SceneLabel(scene, state.english));
        }
        components::dropdown(ui, "toolbar.scene")
            .position(x, layout.toolbarY)
            .size(sceneWidth, tokens.metrics.controlHeight)
            .theme(tokens.component)
            .items(std::move(scenes))
            .selected(state.sceneFilter)
            .accessibleName(text.scene)
            .onChange([&state](int value) {
                if (value == state.sceneFilter) {
                    return;
                }
                state.sceneFilter = std::clamp(value, 0, 14);
                state.overviewSelected = false;
                state.menuSource = MenuSource::Registry;
                state.shellPreview.reset();
                state.shellPreviewError.clear();
                state.loadingModernCapture = false;
                state.loadingShellPreview = false;
                state.menuScroll.set(0.0f);
                ++state.revision;
            })
            .build();
    }

    if (showAdd) {
        components::button(ui, "toolbar.addCustom")
            .position(layout.mainX + layout.mainWidth - addWidth, layout.toolbarY)
            .size(addWidth, tokens.metrics.controlHeight)
            .theme(tokens.component, false)
            .icon(0xF067)
            .iconSize(13.0f)
            .fontSize(tokens.metrics.fontBody)
            .text(Tr(state.english, "新增自定义项", "Add custom item"))
            .radius(tokens.metrics.radiusControl)
            .border(tokens.metrics.hairline, tokens.color.border)
            .shadow(0.0f, 0.0f, 0.0f, eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
            .onClick([&state] { OpenCustomForm(&state); })
            .build();
    }

    constexpr std::array<StateFilter, 7> filters{{
        StateFilter::All,
        StateFilter::Enabled,
        StateFilter::Disabled,
        StateFilter::Conditional,
        StateFilter::Unknown,
        StateFilter::RequiresElevation,
        StateFilter::ReadOnly,
    }};
    const float filterY = layout.toolbarY + 44.0f;
    if (layout.mainWidth >= 680.0f) {
        std::vector<std::string> labels;
        labels.reserve(filters.size());
        int selected = 0;
        for (std::size_t index = 0; index < filters.size(); ++index) {
            labels.push_back(
                StateFilterLabel(filters[index], state.english, true) + " " +
                std::to_string(CountStateFilter(state, filters[index])));
            if (filters[index] == state.stateFilter) {
                selected = static_cast<int>(index);
            }
        }
        components::segmented(ui, "toolbar.stateFilter")
            .position(layout.mainX, filterY)
            .size(std::min(layout.mainWidth, 760.0f), tokens.metrics.fieldHeight)
            .items(std::move(labels))
            .selected(selected)
            .fontSize(tokens.metrics.fontCaption)
            .theme(tokens.component)
            .onChange([&state, filters](int value) {
                const StateFilter next = filters[static_cast<std::size_t>(
                    std::clamp(value, 0, static_cast<int>(filters.size() - 1)))];
                if (next == state.stateFilter) {
                    return;
                }
                state.stateFilter = next;
                state.overviewSelected = false;
                state.menuSource = MenuSource::Registry;
                state.shellPreview.reset();
                state.shellPreviewError.clear();
                state.menuScroll.set(0.0f);
                ++state.revision;
            })
            .build();
    } else {
        std::vector<std::string> labels;
        int selected = 0;
        for (std::size_t index = 0; index < filters.size(); ++index) {
            labels.push_back(
                StateFilterLabel(filters[index], state.english, false) + "  " +
                std::to_string(CountStateFilter(state, filters[index])));
            if (filters[index] == state.stateFilter) {
                selected = static_cast<int>(index);
            }
        }
        components::dropdown(ui, "toolbar.stateFilter.compact")
            .position(layout.mainX, filterY)
            .size(layout.mainWidth, tokens.metrics.controlHeight)
            .theme(tokens.component)
            .items(std::move(labels))
            .selected(selected)
            .accessibleName(Tr(state.english, "按状态筛选", "Filter by state"))
            .onChange([&state, filters](int value) {
                const StateFilter next = filters[static_cast<std::size_t>(
                    std::clamp(value, 0, static_cast<int>(filters.size() - 1)))];
                if (next == state.stateFilter) {
                    return;
                }
                state.stateFilter = next;
                state.overviewSelected = false;
                state.menuSource = MenuSource::Registry;
                state.shellPreview.reset();
                state.shellPreviewError.clear();
                state.menuScroll.set(0.0f);
                ++state.revision;
            })
            .build();
    }
}

void DrawStatePanel(
    eui::Ui& ui,
    const char* id,
    float x,
    float y,
    float width,
    float height,
    const ui::Tokens& tokens,
    unsigned int icon,
    const eui::Color& iconColor,
    const std::string& title,
    const std::string& message,
    const std::string& actionText = {},
    std::function<void()> action = {}) {
    ui.rect(std::string(id) + ".surface")
        .position(x, y)
        .size(width, height)
        .color(tokens.color.surface)
        .radius(tokens.metrics.radiusPanel)
        .border(tokens.metrics.hairline, tokens.color.border)
        .build();

    const float centerY = y + std::max(tokens.metrics.space24, (height - 112.0f) * 0.5f);
    ui.text(std::string(id) + ".icon")
        .position(x, centerY)
        .size(width, tokens.metrics.emptyStateIconSize)
        .icon(eui::utf8(icon))
        .fontSize(tokens.metrics.emptyStateIconSize)
        .lineHeight(tokens.metrics.emptyStateIconSize)
        .color(iconColor)
        .horizontalAlign(eui::HorizontalAlign::Center)
        .build();
    ui.text(std::string(id) + ".title")
        .position(x + tokens.metrics.space24, centerY + 40.0f)
        .size(std::max(0.0f, width - tokens.metrics.space24 * 2.0f), tokens.metrics.lineTitle)
        .text(title)
        .fontSize(tokens.metrics.fontSection)
        .fontWeight(600)
        .color(tokens.color.text)
        .horizontalAlign(eui::HorizontalAlign::Center)
        .verticalAlign(eui::VerticalAlign::Center)
        .build();
    ui.text(std::string(id) + ".message")
        .position(x + tokens.metrics.space24, centerY + 66.0f)
        .size(std::max(0.0f, width - tokens.metrics.space24 * 2.0f), tokens.metrics.lineBody * 2.0f)
        .text(message)
        .fontSize(tokens.metrics.fontBody)
        .lineHeight(tokens.metrics.lineBody)
        .wrap(true)
        .maxWidth(std::max(0.0f, width - tokens.metrics.space24 * 2.0f))
        .color(tokens.color.textMuted)
        .horizontalAlign(eui::HorizontalAlign::Center)
        .verticalAlign(eui::VerticalAlign::Top)
        .build();
    if (action && !actionText.empty()) {
        const float buttonWidth = 104.0f;
        components::button(ui, std::string(id) + ".action")
            .position(x + (width - buttonWidth) * 0.5f, centerY + 100.0f)
            .size(buttonWidth, tokens.metrics.controlHeight)
            .theme(tokens.component, true)
            .fontSize(tokens.metrics.fontBody)
            .text(actionText)
            .radius(tokens.metrics.radiusControl)
            .onClick(std::move(action))
            .build();
    }
}

void DrawOverview(
    eui::Ui& ui,
    const WorkbenchLayout& layout,
    AppState& state,
    const ui::Tokens& tokens) {
    const float x = layout.mainX;
    const float y = layout.bodyY;
    const float width = layout.mainWidth;
    const float height = std::max(0.0f, layout.bodyBottom - layout.bodyY);
    if (!state.snapshot) {
        DrawStatePanel(
            ui,
            "overview.loading",
            x,
            y,
            width,
            height,
            tokens,
            0xF0E4,
            tokens.color.info,
            Tr(state.english, "正在准备概览", "Preparing overview"),
            state.error.empty()
                ? Tr(state.english, "后台扫描完成后显示真实统计。", "Real statistics appear after the background scan completes.")
                : state.error);
        return;
    }

    std::size_t disabled = 0;
    std::size_t conditional = 0;
    std::size_t unknown = 0;
    std::size_t elevated = 0;
    std::size_t readOnly = 0;
    std::size_t writable = 0;
    std::size_t missingResources = 0;
    for (const MenuItem& item : state.snapshot->items) {
        disabled += item.state == EffectiveState::Disabled ? 1 : 0;
        conditional += item.state == EffectiveState::Conditional ? 1 : 0;
        unknown += item.state == EffectiveState::Unknown ? 1 : 0;
        elevated += item.requiresElevation || item.capabilities.requiresElevation ? 1 : 0;
        readOnly += item.supportStatus == SupportStatus::ReadOnly ? 1 : 0;
        writable += item.hive == Hive::CurrentUser &&
                (item.capabilities.canEnable || item.capabilities.canDisable ||
                 item.capabilities.canEdit || item.capabilities.canDelete)
            ? 1
            : 0;
        missingResources += static_cast<std::size_t>(std::count_if(
            item.diagnostics.begin(),
            item.diagnostics.end(),
            [](const Diagnostic& diagnostic) {
                return diagnostic.category == winbutler::shell::DiagnosticCategory::MissingResource;
            }));
    }
    const std::size_t diagnostics = WarningCount(state);

    ui.rect("overview.surface")
        .position(x, y)
        .size(width, height)
        .color(tokens.color.surface)
        .radius(tokens.metrics.radiusPanel)
        .border(tokens.metrics.hairline, tokens.color.border)
        .shadow(tokens.panelShadow)
        .build();
    ui.text("overview.title")
        .position(x + tokens.metrics.space16, y + tokens.metrics.space12)
        .size(width - tokens.metrics.space24, tokens.metrics.lineTitle)
        .text(Tr(state.english, "扫描概览", "Scan overview"))
        .fontSize(tokens.metrics.fontSection)
        .fontWeight(600)
        .color(tokens.color.text)
        .build();
    std::string sourceText = state.snapshotFromCache
        ? Tr(state.english, "缓存快照，正在后台刷新", "Cached snapshot, refreshing in background")
        : Tr(state.english, "实时只读扫描快照", "Live read-only scan snapshot");
    sourceText += "  ·  ";
    sourceText += ScanStatusLabel(state.snapshot->status, state.english);
    sourceText += "  ·  ";
    sourceText += std::to_string(state.snapshot->elapsedMilliseconds) + " " + Text(state.english).milliseconds;
    ui.text("overview.source")
        .position(x + tokens.metrics.space16, y + 42.0f)
        .size(width - tokens.metrics.space24, tokens.metrics.lineBody)
        .text(EllipsizeToWidth(sourceText, width - tokens.metrics.space24, tokens.metrics.fontBody))
        .fontSize(tokens.metrics.fontBody)
        .color(state.snapshotFromCache ? tokens.color.warning : tokens.color.textMuted)
        .build();

    const float contentY = y + 72.0f;
    const float contentHeight = std::max(0.0f, height - 84.0f);
    components::scrollView(ui, "overview.scroll")
        .position(x + tokens.metrics.space16, contentY)
        .size(width - tokens.metrics.space24, contentHeight)
        .theme(tokens.component)
        .scrollbarWidth(8.0f)
        .contentKey(
            std::to_string(state.snapshot->elapsedMilliseconds) + "|" +
            std::to_string(state.snapshot->items.size()) + "|" +
            (state.english ? "en" : "zh") + "|" + std::to_string(state.revision))
        .content([&](eui::Ui& body, float measuredWidth, float) {
            const float bodyWidth = std::min(width - tokens.metrics.space24, measuredWidth);
            const float metricGap = tokens.metrics.space8;
            const float metricWidth = (bodyWidth - metricGap * 3.0f) * 0.25f;
            const float metricHeight = 72.0f;
            const float sectionGap = tokens.metrics.space16;
            const float sceneGridGap = tokens.metrics.space8;
            const float sceneButtonWidth = (bodyWidth - sceneGridGap) * 0.5f;
            const float sceneButtonHeight = 32.0f;
            const std::array<MenuScene, 14> scenes{{
                MenuScene::File,
                MenuScene::AllFilesystemObjects,
                MenuScene::Directory,
                MenuScene::DirectoryBackground,
                MenuScene::Drive,
                MenuScene::Folder,
                MenuScene::DesktopBackground,
                MenuScene::Extension,
                MenuScene::ProgId,
                MenuScene::New,
                MenuScene::SendTo,
                MenuScene::OpenWith,
                MenuScene::WinX,
                MenuScene::Ie,
            }};
            const float sceneRows = static_cast<float>((scenes.size() + 1) / 2);
            const float contentHeight =
                metricHeight * 2.0f + metricGap + sectionGap +
                24.0f + sceneRows * (sceneButtonHeight + sceneGridGap) + sectionGap +
                74.0f;
            body.stack("overview.content")
                .size(bodyWidth, contentHeight)
                .content([&] {
                    const auto drawMetric = [&](const std::string& id,
                                                const std::string& label,
                                                std::size_t value,
                                                float mx,
                                                float my,
                                                const eui::Color& color) {
                        body.rect(id + ".surface")
                            .position(mx, my)
                            .size(metricWidth, metricHeight)
                            .color(tokens.color.surfaceSecondary)
                            .radius(tokens.metrics.radiusControl)
                            .border(tokens.metrics.hairline, tokens.color.border)
                            .build();
                        body.text(id + ".value")
                            .position(mx + tokens.metrics.space12, my + 9.0f)
                            .size(metricWidth - tokens.metrics.space24, tokens.metrics.lineTitle)
                            .text(std::to_string(value))
                            .fontSize(tokens.metrics.fontMetric)
                            .fontWeight(600)
                            .color(color)
                            .build();
                        body.text(id + ".label")
                            .position(mx + tokens.metrics.space12, my + 42.0f)
                            .size(metricWidth - tokens.metrics.space24, tokens.metrics.lineBody)
                            .text(label)
                            .fontSize(tokens.metrics.fontCaption)
                            .color(tokens.color.textMuted)
                            .build();
                    };
                    drawMetric("overview.metric.total", Tr(state.english, "总项数", "Total"), state.snapshot->items.size(), 0.0f, 0.0f, tokens.color.text);
                    drawMetric("overview.metric.disabled", Tr(state.english, "已禁用", "Disabled"), disabled, metricWidth + metricGap, 0.0f, tokens.color.textMuted);
                    drawMetric("overview.metric.conditional", Tr(state.english, "条件可见", "Conditional"), conditional, (metricWidth + metricGap) * 2.0f, 0.0f, tokens.color.warning);
                    drawMetric("overview.metric.unknown", Tr(state.english, "未知状态", "Unknown"), unknown, (metricWidth + metricGap) * 3.0f, 0.0f, tokens.color.info);
                    const float secondRowY = metricHeight + metricGap;
                    drawMetric("overview.metric.writable", Tr(state.english, "HKCU 可写", "HKCU writable"), writable, 0.0f, secondRowY, tokens.color.success);
                    drawMetric("overview.metric.elevated", Tr(state.english, "需管理员", "Elevated"), elevated, metricWidth + metricGap, secondRowY, tokens.color.warning);
                    drawMetric("overview.metric.readonly", Tr(state.english, "只读项", "Read only"), readOnly, (metricWidth + metricGap) * 2.0f, secondRowY, tokens.color.textMuted);
                    drawMetric("overview.metric.diagnostics", Tr(state.english, "诊断", "Diagnostics"), diagnostics, (metricWidth + metricGap) * 3.0f, secondRowY, diagnostics > 0 ? tokens.color.warning : tokens.color.success);

                    float y = metricHeight * 2.0f + metricGap + sectionGap;
                    body.text("overview.scenes.title")
                        .position(0.0f, y)
                        .size(bodyWidth, tokens.metrics.lineBody)
                        .text(Tr(state.english, "场景分布", "Scene distribution"))
                        .fontSize(tokens.metrics.fontBody)
                        .fontWeight(600)
                        .color(tokens.color.text)
                        .build();
                    y += 24.0f;
                    for (std::size_t index = 0; index < scenes.size(); ++index) {
                        const std::size_t column = index % 2;
                        const std::size_t row = index / 2;
                        const MenuScene scene = scenes[index];
                        components::button(
                            body, "overview.scene." + winbutler::shell::SceneName(scene))
                            .position(
                                static_cast<float>(column) * (sceneButtonWidth + sceneGridGap),
                                y + static_cast<float>(row) * (sceneButtonHeight + sceneGridGap))
                            .size(sceneButtonWidth, sceneButtonHeight)
                            .theme(tokens.component, false)
                            .icon(0xF0C9)
                            .iconSize(12.0f)
                            .fontSize(tokens.metrics.fontCaption)
                            .text(
                                SceneLabel(scene, state.english) + "  " +
                                std::to_string(SceneItemCount(state, scene)))
                            .radius(tokens.metrics.radiusControl)
                            .border(tokens.metrics.hairline, tokens.color.border)
                            .shadow(0.0f, 0.0f, 0.0f, eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
                            .onClick([&state, scene] {
                                state.overviewSelected = false;
                                state.sceneFilter = static_cast<int>(scene) + 1;
                                state.menuSource = MenuSource::Registry;
                                state.shellPreview.reset();
                                state.shellPreviewError.clear();
                                state.menuScroll.set(0.0f);
                                ++state.revision;
                            })
                            .build();
                    }
                    y += sceneRows * (sceneButtonHeight + sceneGridGap) + sectionGap;
                    body.rect("overview.recent.surface")
                        .position(0.0f, y)
                        .size(bodyWidth, 64.0f)
                        .color(tokens.color.surfaceSecondary)
                        .radius(tokens.metrics.radiusControl)
                        .border(tokens.metrics.hairline, tokens.color.border)
                        .build();
                    std::string recent =
                        Tr(state.english, "待应用 ", "Pending ") +
                        std::to_string(state.pendingChanges.size()) + "  ·  " +
                        Tr(state.english, "可撤销批次 ", "Undoable batches ") +
                        std::to_string(state.undoManifests.size()) + "  ·  " +
                        Tr(state.english, "缺失资源 ", "Missing resources ") +
                        std::to_string(missingResources);
                    body.text("overview.recent")
                        .position(tokens.metrics.space12, y + 10.0f)
                        .size(bodyWidth - tokens.metrics.space24, 44.0f)
                        .text(recent)
                        .fontSize(tokens.metrics.fontBody)
                        .lineHeight(tokens.metrics.lineBody)
                        .wrap(true)
                        .maxWidth(bodyWidth - tokens.metrics.space24)
                        .color(tokens.color.textMuted)
                        .build();
                })
                .build();
        })
        .build();
}

void DrawContextMenuView(
    eui::Ui& ui,
    const WorkbenchLayout& layout,
    AppState& state,
    const ui::Tokens& tokens) {
    const auto& text = Text(state.english);
    if (!state.error.empty()) {
        DrawStatePanel(
            ui, "catalog.error", layout.tableX, layout.tableY, layout.tableWidth, layout.tableHeight,
            tokens, 0xF071, tokens.color.danger, text.scanFailed,
            EllipsizeToWidth(state.error, std::max(80.0f, layout.tableWidth - 48.0f), tokens.metrics.fontBody),
            text.retry, [&state] { StartScan(&state, true); });
        return;
    }
    if (state.scanning && !state.snapshot) {
        DrawStatePanel(
            ui, "catalog.loading", layout.tableX, layout.tableY, layout.tableWidth, layout.tableHeight,
            tokens, 0xF017, tokens.color.info, text.scanning, text.scanning);
        return;
    }
    if (state.overviewSelected) {
        DrawOverview(ui, layout, state, tokens);
        return;
    }
    if (state.loadingShellPreview || state.loadingModernCapture) {
        DrawStatePanel(
            ui, "catalog.shellPreviewLoading", layout.tableX, layout.tableY, layout.tableWidth, layout.tableHeight,
            tokens, 0xF017, tokens.color.info,
            state.loadingModernCapture
                ? Tr(state.english, "请在 6 秒内打开现代右键菜单", "Open the modern menu within 6 seconds")
                : Tr(state.english, "正在读取真实 Shell 菜单", "Reading real Shell menu"),
            state.loadingModernCapture
                ? Tr(state.english, "切到 Explorer，在目标文件上打开现代右键菜单；应用只读取 UI Automation 可见项。", "Switch to Explorer and open the modern context menu on the target file; the app only reads visible UI Automation items.")
                : Tr(state.english, "后台枚举 IContextMenu，不执行任何菜单命令。", "Enumerating IContextMenu in the background without executing commands."));
        return;
    }
    if (!state.shellPreviewError.empty()) {
        DrawStatePanel(
            ui, "catalog.shellPreviewError", layout.tableX, layout.tableY, layout.tableWidth, layout.tableHeight,
            tokens, 0xF071, tokens.color.danger,
            Tr(state.english, "真实菜单读取失败", "Real menu unavailable"),
            state.shellPreviewError,
            text.retry, [&state] { LoadShellMenuPreview(&state); });
        return;
    }

    const bool usingPreview =
        state.menuSource == MenuSource::ShellApi || state.menuSource == MenuSource::ModernCapture;
    auto rows = usingPreview ? BuildShellPreviewRows(state) : BuildMenuRows(state);
    if (rows->empty()) {
        const bool unfiltered =
            state.menuSource == MenuSource::Registry && state.search.get().empty() &&
            state.categoryFilter == 0 && state.sceneFilter == 0 &&
            state.stateFilter == StateFilter::All;
        if (unfiltered && state.snapshot && state.snapshot->status == ScanStatus::PermissionLimited) {
            DrawStatePanel(
                ui, "catalog.permission", layout.tableX, layout.tableY, layout.tableWidth, layout.tableHeight,
                tokens, 0xF023, tokens.color.warning, text.scanPermissionLimited, text.permissionLimitedBody);
            return;
        }
        if (unfiltered && state.snapshot && state.snapshot->status == ScanStatus::Partial) {
            DrawStatePanel(
                ui, "catalog.partial", layout.tableX, layout.tableY, layout.tableWidth, layout.tableHeight,
                tokens, 0xF071, tokens.color.warning, text.scanPartial, text.partialSuccessBody);
            return;
        }
        DrawStatePanel(
            ui, "catalog.empty", layout.tableX, layout.tableY, layout.tableWidth, layout.tableHeight,
            tokens, 0xF002, tokens.color.textMuted, text.noMatches,
            state.search.get().empty() && state.categoryFilter == 0 &&
                    state.sceneFilter == 0 && state.stateFilter == StateFilter::All
                ? text.noMenuItems
                : text.noMatches);
        return;
    }

    ui.rect("menu.panel")
        .position(layout.tableX, layout.tableY)
        .size(layout.tableWidth, layout.tableHeight)
        .color(tokens.color.surface)
        .radius(tokens.metrics.radiusPanel)
        .border(tokens.metrics.hairline, tokens.color.border)
        .shadow(tokens.panelShadow)
        .build();

    const float inset = tokens.metrics.space8;
    const float listWidth = std::max(0.0f, layout.tableWidth - inset * 2.0f);
    const float listHeight = std::max(0.0f, layout.tableHeight - inset * 2.0f);
    const auto selected = state.selectedIds.get();
    const std::string selectedId = selected.empty() ? std::string{} : selected.front();
    const std::string search = state.search.get();
    components::virtualList(ui, "menu.list")
        .position(layout.tableX + inset, layout.tableY + inset)
        .size(listWidth, listHeight)
        .theme(tokens.component)
        .rowHeight(tokens.metrics.tableRowHeight)
        .itemCount(static_cast<std::int64_t>(rows->size()))
        .bind(state.menuScroll)
        .scrollbarWidth(8.0f)
        .scrollbarGap(tokens.metrics.space8)
        .scrollbarInset(4.0f)
        .row([rows, &state, tokens, listWidth, selectedId, search](
                 eui::Ui& rowUi, const std::string& slot, std::int64_t index, float width, float height) {
            const MenuRow& row = (*rows)[static_cast<std::size_t>(index)];
            if (row.header) {
                rowUi.rect(slot + ".hit")
                    .size(width, height)
                    .color(eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
                    .radius(tokens.metrics.radiusControl)
                    .states(
                        eui::Color{0.0f, 0.0f, 0.0f, 0.0f},
                        tokens.color.hover,
                        tokens.color.hover)
                    .accessible(eui::AccessibleRole::Button, row.title)
                    .focusable()
                    .focusGroup("menu.rows")
                    .onClick([&state, id = row.id, hasChildren = row.hasChildren] {
                        if (!hasChildren) {
                            return;
                        }
                        const bool technicalSection = id.ends_with("|technical");
                        if (technicalSection) {
                            if (state.expandedNodes.count(id)) {
                                state.expandedNodes.erase(id);
                            } else {
                                state.expandedNodes.insert(id);
                            }
                        } else if (state.collapsedSections.count(id)) {
                            state.collapsedSections.erase(id);
                        } else {
                            state.collapsedSections.insert(id);
                        }
                        ++state.revision;
                    })
                    .build();
                if (row.hasChildren) {
                    rowUi.text(slot + ".chevron")
                        .position(tokens.metrics.space8, 0.0f)
                        .size(18.0f, height)
                        .icon(eui::utf8(row.expanded ? 0xF078 : 0xF054))
                        .fontSize(11.0f)
                        .color(tokens.color.textMuted)
                        .verticalAlign(eui::VerticalAlign::Center)
                        .build();
                }
                rowUi.text(slot + ".title")
                    .position(tokens.metrics.space8 + (row.hasChildren ? 22.0f : 0.0f), 0.0f)
                    .size(std::max(0.0f, width - tokens.metrics.space8 * 2.0f - (row.hasChildren ? 22.0f : 0.0f)), height)
                    .text(row.title)
                    .fontSize(tokens.metrics.fontCaption)
                    .fontWeight(600)
                    .color(tokens.color.textMuted)
                    .verticalAlign(eui::VerticalAlign::Center)
                    .build();
                rowUi.rect(slot + ".divider")
                    .position(0.0f, height - tokens.metrics.hairline)
                    .size(width, tokens.metrics.hairline)
                    .color(components::theme::withOpacity(tokens.color.border, 0.55f))
                    .build();
                return;
            }
            if (row.separator) {
                rowUi.rect(slot + ".separator")
                    .position(14.0f, height * 0.5f - tokens.metrics.hairline * 0.5f)
                    .size(std::max(0.0f, width - 28.0f), tokens.metrics.hairline)
                    .color(components::theme::withOpacity(tokens.color.border, 0.8f))
                    .build();
                return;
            }

            const std::string selectionId = row.itemStableId.empty() ? row.id : row.itemStableId;
            const bool isSelected = selectionId == selectedId;
            const float indent = 12.0f + static_cast<float>(row.depth) * 22.0f;
            const float iconSize = 20.0f;
            const bool showBadge = !row.hasChildren &&
                (row.pending || row.state != EffectiveState::Enabled);
            const float rightReserve = row.hasChildren ? 34.0f : (showBadge ? 92.0f : 12.0f);
            const bool disabled = row.state == EffectiveState::Disabled;
            const eui::Color titleColor = disabled
                ? tokens.color.textDisabled
                : (row.technical ? tokens.color.textMuted : tokens.color.text);
            auto hit = rowUi.rect(slot + ".hit")
                .size(width, height)
                .color(isSelected ? tokens.color.selected : eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
                .radius(tokens.metrics.radiusControl)
                .states(
                    isSelected ? tokens.color.selected : eui::Color{0.0f, 0.0f, 0.0f, 0.0f},
                    tokens.color.hover,
                    tokens.color.selected)
                .accessible(eui::AccessibleRole::ListItem, row.title)
                .accessibleSelected(isSelected)
                .focusable()
                .focusGroup("menu.rows")
                .onClick([&state, id = selectionId] {
                    state.selectedIds.set({id});
                    ++state.revision;
                })
                .onKeyEvent([&state, id = selectionId, rowId = row.id, hasChildren = row.hasChildren](const core::KeyEvent& key) {
                    if (!key.isDown()) {
                        return false;
                    }
                    if (key.key == core::InputKey::Enter || key.key == core::InputKey::Space) {
                        state.selectedIds.set({id});
                        if (hasChildren) {
                            if (state.expandedNodes.count(rowId)) {
                                state.expandedNodes.erase(rowId);
                            } else {
                                state.expandedNodes.insert(rowId);
                            }
                        }
                        ++state.revision;
                        return true;
                    }
                    if (key.key == core::InputKey::Right && hasChildren) {
                        state.expandedNodes.insert(rowId);
                        ++state.revision;
                        return true;
                    }
                    if (key.key == core::InputKey::Left && hasChildren) {
                        state.expandedNodes.erase(rowId);
                        ++state.revision;
                        return true;
                    }
                    return false;
                });
            hit.build();

            if (!row.iconPngPath.empty()) {
                components::image(rowUi, slot + ".icon", tokens.component)
                    .position(indent, (height - iconSize) * 0.5f)
                    .size(iconSize, iconSize)
                    .source(row.iconPngPath)
                    .contain()
                    .opacity(disabled ? 0.42f : 1.0f)
                    .build();
            } else {
                rowUi.text(slot + ".icon.fallback")
                    .position(indent, 0.0f)
                    .size(iconSize, height)
                    .icon(eui::utf8(0xF15B))
                    .fontSize(14.0f)
                    .color(disabled ? tokens.color.textDisabled : tokens.color.textMuted)
                    .horizontalAlign(eui::HorizontalAlign::Center)
                    .verticalAlign(eui::VerticalAlign::Center)
                    .build();
            }

            const float textX = indent + iconSize + tokens.metrics.space12;
            const float textWidth = std::max(0.0f, width - textX - rightReserve);
            const bool hasSubtitle = !row.subtitle.empty();
            rowUi.text(slot + ".title")
                .position(textX, hasSubtitle ? 1.0f : 0.0f)
                .size(textWidth, hasSubtitle ? height - 17.0f : height)
                .text(EllipsizeToWidth(row.title, textWidth, tokens.metrics.fontControl))
                .fontSize(tokens.metrics.fontControl)
                .color(titleColor)
                .verticalAlign(eui::VerticalAlign::Center)
                .build();
            if (hasSubtitle) {
                rowUi.text(slot + ".subtitle")
                    .position(textX, height - 17.0f)
                    .size(textWidth, 16.0f)
                    .text(EllipsizeToWidth(row.subtitle, textWidth, tokens.metrics.fontCaption))
                    .fontSize(tokens.metrics.fontCaption)
                    .color(tokens.color.textMuted)
                    .verticalAlign(eui::VerticalAlign::Center)
                    .build();
            }

            if (row.hasChildren) {
                rowUi.rect(slot + ".submenu.hit")
                    .position(width - 32.0f, 0.0f)
                    .size(32.0f, height)
                    .color(eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
                    .states(
                        eui::Color{0.0f, 0.0f, 0.0f, 0.0f},
                        tokens.color.hover,
                        tokens.color.hover)
                    .radius(tokens.metrics.radiusControl)
                    .accessible(eui::AccessibleRole::Button, row.expanded ? "Collapse submenu" : "Expand submenu")
                    .onClick([&state, id = selectionId, rowId = row.id] {
                        state.selectedIds.set({id});
                        if (state.expandedNodes.count(rowId)) {
                            state.expandedNodes.erase(rowId);
                        } else {
                            state.expandedNodes.insert(rowId);
                        }
                        ++state.revision;
                    })
                    .build();
                rowUi.text(slot + ".submenu")
                    .position(width - 24.0f, 0.0f)
                    .size(14.0f, height)
                    .icon(eui::utf8(row.expanded ? 0xF078 : 0xF054))
                    .fontSize(11.0f)
                    .color(tokens.color.textMuted)
                    .horizontalAlign(eui::HorizontalAlign::Center)
                    .verticalAlign(eui::VerticalAlign::Center)
                    .build();
            } else if (showBadge) {
                const float badgeWidth = std::min(86.0f, std::max(28.0f, width * 0.18f));
                rowUi.text(slot + ".state")
                    .position(width - badgeWidth - 10.0f, 0.0f)
                    .size(badgeWidth, height)
                    .text(EllipsizeToWidth(
                        row.pending ? Tr(state.english, "待应用", "Pending") : row.stateLabel,
                        badgeWidth,
                        tokens.metrics.fontCaption))
                    .fontSize(tokens.metrics.fontCaption)
                    .fontWeight(row.pending ? 600 : 400)
                    .color(row.pending
                            ? tokens.color.accent
                            : (row.state == EffectiveState::Unknown
                                    ? tokens.color.warning
                                    : tokens.color.textMuted))
                    .horizontalAlign(eui::HorizontalAlign::Right)
                    .verticalAlign(eui::VerticalAlign::Center)
                    .build();
            }
            if (row.technical && !search.empty()) {
                rowUi.rect(slot + ".technical.marker")
                    .position(width - 6.0f, height * 0.5f - 2.0f)
                    .size(4.0f, 4.0f)
                    .color(tokens.color.warning)
                    .radius(2.0f)
                    .build();
            }
        })
        .build();

    if (state.scanning) {
        ui.rect("catalog.refreshing")
            .position(layout.tableX, layout.tableY)
            .size(layout.tableWidth, 2.0f)
            .color(tokens.color.accent)
            .radius(1.0f)
            .build();
    }
}

std::vector<DetailField> BuildDetailFields(const AppState& state, const MenuItem& item) {
    const auto& text = Text(state.english);
    std::vector<DetailField> fields;
    fields.push_back({text.name, item.displayName, false});
    fields.push_back({text.category, CategoryLabel(item.category, state.english), false});
    fields.push_back({text.type, KindLabel(item.kind, state.english), false});
    fields.push_back({text.scene, SceneLabel(item.scene, state.english), false});
    fields.push_back({text.state, StateLabel(item, state.english), false});
    fields.push_back({Tr(state.english, "支持状态", "Support"), SupportStatusLabel(item.supportStatus, state.english), false});
    fields.push_back({Tr(state.english, "支持说明", "Support note"), item.supportReason, false});
    fields.push_back({text.stateEvidence, item.stateEvidence, false});
    fields.push_back({text.source, item.registrationView == RegistrationView::FileSystem
            ? Tr(state.english, "文件系统", "File system")
            : winbutler::shell::HiveName(item.hive), true});
    fields.push_back({Tr(state.english, "注册视图", "Registration view"), RegistrationViewLabel(item.registrationView, state.english), false});
    fields.push_back({text.friendlyNameSource, FriendlyNameSourceLabel(item.friendlyNameSource), false});
    if (!item.extensionType.empty()) {
        fields.push_back({Tr(state.english, "文件类型/范围", "File type / scope"), item.extensionType, false});
    }
    if (!item.handler.empty()) {
        fields.push_back({Tr(state.english, "命令/处理程序", "Command / handler"), item.handler, true});
    }
    if (!item.command.empty()) {
        fields.push_back({Tr(state.english, "命令", "Command"), item.command, true});
    }
    if (!item.registryPath.empty()) {
        fields.push_back({text.registryPath, item.registryPath, true});
    }
    if (!item.sourcePath.empty()) {
        fields.push_back({Tr(state.english, "文件位置", "File location"), item.sourcePath, true});
    }
    if (!item.clsid.empty()) {
        fields.push_back({text.clsid, item.clsid, true});
    }
    if (!item.packageFullName.empty()) {
        fields.push_back({text.package, item.packageFullName, true});
    }
    if (!item.executablePath.empty()) {
        fields.push_back({text.executable, item.executablePath, true});
    }
    if (!item.iconSource.empty()) {
        fields.push_back({state.english ? "Icon source" : "图标来源", item.iconSource, false});
    }
    if (!item.iconLocation.empty()) {
        fields.push_back({state.english ? "Icon location" : "图标位置", item.iconLocation, true});
    }
    if (!item.visibilityConditions.empty()) {
        fields.push_back({text.visibility, JoinValues(item.visibilityConditions, ", "), true});
    }
    if (!item.rawRegistryData.empty()) {
        fields.push_back({Tr(state.english, "原始注册数据", "Raw registry data"), JoinValues(item.rawRegistryData, "\n"), true});
    }
    fields.push_back({text.capabilities, CapabilityLabel(item, state.english), false});
    const std::string diagnostics = DiagnosticSummary(item.diagnostics);
    if (!diagnostics.empty()) {
        fields.push_back({text.diagnostics, diagnostics, true});
    }
    return fields;
}

float DrawDetailActions(
    eui::Ui& ui,
    const WorkbenchLayout& layout,
    AppState& state,
    const ui::Tokens& tokens,
    const MenuItem& item) {
    struct Action {
        std::string id;
        std::string label;
        unsigned int icon = 0;
        bool enabled = true;
        std::function<void()> click;
    };
    std::vector<Action> actions;
    const bool disabled = item.state == EffectiveState::Disabled;
    const ContextMenuChangePlan* pending = PendingPlanForItem(state, item.stableId);
    if (disabled && item.capabilities.canEnable) {
        actions.push_back({
            "enable",
            pending != nullptr
                ? Tr(state.english, "撤回待应用", "Remove pending")
                : Tr(state.english, "加入待应用：启用", "Queue enable"),
            pending != nullptr ? 0xF0E2u : 0xF205u,
            true,
            [&state, item] { QueueToggleChange(&state, item, ContextMenuOperationKind::Enable); },
        });
    } else if (!disabled && item.capabilities.canDisable) {
        actions.push_back({
            "disable",
            pending != nullptr
                ? Tr(state.english, "撤回待应用", "Remove pending")
                : Tr(state.english, "加入待应用：禁用", "Queue disable"),
            pending != nullptr ? 0xF0E2u : 0xF204u,
            true,
            [&state, item] { QueueToggleChange(&state, item, ContextMenuOperationKind::Disable); },
        });
    }
    if (item.capabilities.canEdit) {
        actions.push_back({
            "edit",
            Tr(state.english, "编辑", "Edit"),
            0xF044,
            true,
            [&state, item] { OpenEditForm(&state, item); },
        });
    }
    if (item.capabilities.canOpenRegistry) {
        actions.push_back({
            "registry",
            Tr(state.english, "注册表位置", "Registry"),
            0xF1C0,
            true,
            [&state, item] { OpenLocation(&state, item, true); },
        });
    }
    if (item.capabilities.canOpenFile) {
        actions.push_back({
            "file",
            Tr(state.english, "文件位置", "File location"),
            0xF07C,
            true,
            [&state, item] { OpenLocation(&state, item, false); },
        });
    }
    if (item.capabilities.canExportBackup) {
        actions.push_back({
            "export",
            Tr(state.english, "导出恢复", "Export recovery"),
            0xF019,
            true,
            [&state, item] { BeginSimplePreview(&state, item, ContextMenuOperationKind::ExportBackup); },
        });
    }
    if (item.capabilities.canDelete) {
        actions.push_back({
            "delete",
            Tr(state.english, "删除自建项", "Delete owned"),
            0xF1F8,
            true,
            [&state, item] { BeginSimplePreview(&state, item, ContextMenuOperationKind::DeleteOwned); },
        });
    }
    if (!state.lastBackupPath.empty()) {
        actions.push_back({
            "restore",
            Tr(state.english, "恢复备份", "Restore backup"),
            0xF0E2,
            true,
            [&state] { BeginRestorePreview(&state); },
        });
    }

    const float contentWidth = std::max(0.0f, layout.detailsWidth - tokens.metrics.space24);
    const float gap = tokens.metrics.space8;
    const float buttonWidth = (contentWidth - gap) * 0.5f;
    const float buttonHeight = 28.0f;
    const std::size_t columns = 2;
    const std::size_t rows = (actions.size() + columns - 1) / columns;
    const float height = rows == 0 ? 0.0f : static_cast<float>(rows) * buttonHeight + static_cast<float>(rows - 1) * gap;
    for (std::size_t index = 0; index < actions.size(); ++index) {
        const std::size_t column = index % columns;
        const std::size_t row = index / columns;
        components::button(ui, "details.action." + actions[index].id)
            .position(
                layout.detailsX + tokens.metrics.space12 + static_cast<float>(column) * (buttonWidth + gap),
                layout.detailsY + 38.0f + static_cast<float>(row) * (buttonHeight + gap))
            .size(buttonWidth, buttonHeight)
            .theme(tokens.component, false)
            .icon(actions[index].icon)
            .iconSize(12.0f)
            .fontSize(tokens.metrics.fontCaption)
            .text(actions[index].label)
            .radius(tokens.metrics.radiusControl)
            .border(tokens.metrics.hairline, tokens.color.border)
            .shadow(0.0f, 0.0f, 0.0f, eui::Color{0.0f, 0.0f, 0.0f, 0.0f})
            .disabled(!actions[index].enabled)
            .onClick(actions[index].click)
            .build();
    }
    return height;
}

void DrawSnapshotPreview(
    eui::Ui& ui,
    const WorkbenchLayout& layout,
    AppState& state,
    const ui::Tokens& tokens,
    const MenuItem& item) {
    const float x = layout.detailsX + tokens.metrics.space12;
    const float y = layout.detailsY + 46.0f;
    const float width = std::max(0.0f, layout.detailsWidth - tokens.metrics.space24);
    const float height = std::max(0.0f, layout.detailsHeight - 58.0f);
    ui.rect("details.preview.surface")
        .position(x, y)
        .size(width, height)
        .color(tokens.color.surfaceSecondary)
        .radius(tokens.metrics.radiusControl)
        .border(tokens.metrics.hairline, tokens.color.border)
        .build();

    const float rowHeight = 42.0f;
    ui.rect("details.preview.selected")
        .position(x + tokens.metrics.space8, y + tokens.metrics.space8)
        .size(width - tokens.metrics.space16, rowHeight)
        .color(tokens.color.selected)
        .radius(tokens.metrics.radiusControl)
        .build();
    if (!item.iconPngPath.empty()) {
        components::image(ui, "details.preview.icon", tokens.component)
            .position(x + tokens.metrics.space16, y + tokens.metrics.space16)
            .size(24.0f, 24.0f)
            .source(item.iconPngPath)
            .contain()
            .build();
    }
    const float textX = x + tokens.metrics.space16 + 32.0f;
    const float textWidth = std::max(40.0f, width - 54.0f - 92.0f);
    ui.text("details.preview.name")
        .position(textX, y + tokens.metrics.space12)
        .size(textWidth, tokens.metrics.lineControl)
        .text(EllipsizeToWidth(item.displayName, textWidth, tokens.metrics.fontControl))
        .fontSize(tokens.metrics.fontControl)
        .fontWeight(600)
        .color(tokens.color.text)
        .verticalAlign(eui::VerticalAlign::Center)
        .build();
    ui.text("details.preview.state")
        .position(x + width - 94.0f, y + tokens.metrics.space12)
        .size(78.0f, tokens.metrics.lineBody)
        .text(StateLabel(item, state.english))
        .fontSize(tokens.metrics.fontCaption)
        .color(item.state == EffectiveState::Unknown
                ? tokens.color.warning
                : (item.state == EffectiveState::Disabled
                        ? tokens.color.textMuted
                        : tokens.color.success))
        .horizontalAlign(eui::HorizontalAlign::Right)
        .verticalAlign(eui::VerticalAlign::Center)
        .build();

    std::vector<const MenuItem*> children;
    if (state.snapshot) {
        for (const MenuItem& candidate : state.snapshot->items) {
            if (candidate.parentStableId == item.stableId) {
                children.push_back(&candidate);
            }
        }
    }
    std::sort(children.begin(), children.end(), [](const MenuItem* left, const MenuItem* right) {
        if (left->menuDepth != right->menuDepth) {
            return left->menuDepth < right->menuDepth;
        }
        return left->displayName < right->displayName;
    });

    float rowY = y + tokens.metrics.space8 + rowHeight + tokens.metrics.space8;
    const std::size_t visibleChildren = std::min<std::size_t>(children.size(), 6);
    for (std::size_t index = 0; index < visibleChildren; ++index) {
        const MenuItem& child = *children[index];
        ui.rect("details.preview.child." + std::to_string(index) + ".hit")
            .position(x + tokens.metrics.space8, rowY)
            .size(width - tokens.metrics.space16, 34.0f)
            .color(tokens.color.surface)
            .radius(tokens.metrics.radiusControl)
            .build();
        if (!child.iconPngPath.empty()) {
            components::image(
                ui, "details.preview.child." + std::to_string(index) + ".icon", tokens.component)
                .position(x + tokens.metrics.space16, rowY + 7.0f)
                .size(20.0f, 20.0f)
                .source(child.iconPngPath)
                .contain()
                .build();
        }
        ui.text("details.preview.child." + std::to_string(index) + ".name")
            .position(textX, rowY)
            .size(textWidth + 44.0f, 34.0f)
            .text(EllipsizeToWidth(
                child.displayName, textWidth + 44.0f, tokens.metrics.fontBody))
            .fontSize(tokens.metrics.fontBody)
            .color(child.state == EffectiveState::Disabled
                    ? tokens.color.textDisabled
                    : tokens.color.text)
            .verticalAlign(eui::VerticalAlign::Center)
            .build();
        rowY += 38.0f;
    }
    if (children.empty()) {
        ui.text("details.preview.noChildren")
            .position(x + tokens.metrics.space16, rowY + 6.0f)
            .size(width - tokens.metrics.space24, tokens.metrics.lineBody * 2.0f)
            .text(Tr(
                state.english,
                "该条目没有已解析的子菜单。快照预览只展示扫描结果，不执行菜单命令。",
                "No parsed submenu is attached. The snapshot preview only shows scan data and never executes commands."))
            .fontSize(tokens.metrics.fontBody)
            .lineHeight(tokens.metrics.lineBody)
            .wrap(true)
            .maxWidth(width - tokens.metrics.space24)
            .color(tokens.color.textMuted)
            .build();
        rowY += 50.0f;
    } else if (children.size() > visibleChildren) {
        ui.text("details.preview.more")
            .position(x + tokens.metrics.space16, rowY)
            .size(width - tokens.metrics.space24, tokens.metrics.lineCaption)
            .text(
                Tr(state.english, "另有 ", "And ") +
                std::to_string(children.size() - visibleChildren) +
                Tr(state.english, " 个子菜单项，请在详情中查看。", " more submenu items; inspect Details."))
            .fontSize(tokens.metrics.fontCaption)
            .color(tokens.color.textMuted)
            .build();
        rowY += tokens.metrics.lineBody;
    }

    const float metaY = std::min(y + height - 74.0f, rowY + tokens.metrics.space12);
    ui.text("details.preview.meta")
        .position(x + tokens.metrics.space16, metaY)
        .size(width - tokens.metrics.space24, 52.0f)
        .text(
            CategoryLabel(item.category, state.english) + "  ·  " +
            KindLabel(item.kind, state.english) + "  ·  " +
            SceneLabel(item.scene, state.english) + "\n" +
            Tr(state.english, "真实 Shell 菜单预览将在后续阶段整合。", "Real Shell menu integration follows in a later phase."))
        .fontSize(tokens.metrics.fontCaption)
        .lineHeight(tokens.metrics.lineCaption)
        .wrap(true)
        .maxWidth(width - tokens.metrics.space24)
        .color(tokens.color.textMuted)
        .build();
}

void DrawDetailsPanel(
    eui::Ui& ui,
    const WorkbenchLayout& layout,
    AppState& state,
    const ui::Tokens& tokens,
    const MenuItem* item) {
    const auto& text = Text(state.english);
    ui.rect("details.surface")
        .position(layout.detailsX, layout.detailsY)
        .size(layout.detailsWidth, layout.detailsHeight)
        .color(tokens.color.surface)
        .radius(tokens.metrics.radiusPanel)
        .border(tokens.metrics.hairline, tokens.color.border)
        .build();
    const float tabsWidth = std::min(148.0f, std::max(104.0f, layout.detailsWidth * 0.42f));
    components::segmented(ui, "details.tabs")
        .position(
            layout.detailsX + layout.detailsWidth - tabsWidth - tokens.metrics.space12,
            layout.detailsY + tokens.metrics.space8)
        .size(tabsWidth, 28.0f)
        .items({
            Tr(state.english, "预览", "Preview"),
            Tr(state.english, "详情", "Details"),
        })
        .selected(state.detailsTab == DetailsTab::Preview ? 0 : 1)
        .fontSize(tokens.metrics.fontCaption)
        .theme(tokens.component)
        .onChange([&state](int value) {
            state.detailsTab = value == 0 ? DetailsTab::Preview : DetailsTab::Details;
            ++state.revision;
        })
        .build();
    const bool hasIcon = item != nullptr && !item->iconPngPath.empty();
    if (hasIcon) {
        components::image(ui, "details.icon", tokens.component)
            .position(layout.detailsX + tokens.metrics.space12, layout.detailsY + tokens.metrics.space8)
            .size(24.0f, 24.0f)
            .source(item->iconPngPath)
            .contain()
            .build();
    }
    const float titleX = layout.detailsX + tokens.metrics.space12 + (hasIcon ? 32.0f : 0.0f);
    ui.text("details.title")
        .position(titleX, layout.detailsY + tokens.metrics.space8)
        .size(
            std::max(0.0f, layout.detailsX + layout.detailsWidth - titleX - tabsWidth - tokens.metrics.space24),
            tokens.metrics.lineControl)
        .text(state.detailsTab == DetailsTab::Preview
                ? Tr(state.english, "快照预览", "Snapshot preview")
                : text.details)
        .fontSize(tokens.metrics.fontSection)
        .fontWeight(600)
        .color(tokens.color.text)
        .verticalAlign(eui::VerticalAlign::Center)
        .build();

    if (item == nullptr) {
        ui.text("details.empty")
            .position(layout.detailsX + tokens.metrics.space12, layout.detailsY + 44.0f)
            .size(std::max(0.0f, layout.detailsWidth - tokens.metrics.space24), tokens.metrics.lineBody)
            .text(text.noSelection)
            .fontSize(tokens.metrics.fontBody)
            .color(tokens.color.textMuted)
            .build();
        return;
    }

    if (state.detailsTab == DetailsTab::Preview) {
        DrawSnapshotPreview(ui, layout, state, tokens, *item);
        return;
    }

    const float contentWidth = std::max(0.0f, layout.detailsWidth - tokens.metrics.space24);
    const float actionHeight = DrawDetailActions(ui, layout, state, tokens, *item);
    const float scrollY = layout.detailsY + 38.0f + actionHeight + (actionHeight > 0.0f ? tokens.metrics.space8 : 0.0f);
    const float scrollHeight = std::max(0.0f, layout.detailsHeight - (scrollY - layout.detailsY) - tokens.metrics.space8);
    const float labelWidth = 92.0f;
    const float valueX = labelWidth + tokens.metrics.space12;
    const float valueWidth = std::max(40.0f, contentWidth - valueX);
    const auto fields = BuildDetailFields(state, *item);
    if (state.detailsSelectionId != item->stableId) {
        state.detailsSelectionId = item->stableId;
        state.detailsScroll.set(0.0f);
    }
    std::vector<float> rowHeights;
    rowHeights.reserve(fields.size());
    float contentHeight = 48.0f;
    for (const DetailField& field : fields) {
        const int lines = WrappedLineCount(field.value, valueWidth, tokens.metrics.fontCaption);
        const float rowHeight = std::max(
            tokens.metrics.lineBody + tokens.metrics.space8,
            static_cast<float>(lines) * tokens.metrics.lineCaption + tokens.metrics.space4);
        rowHeights.push_back(rowHeight);
        contentHeight += rowHeight;
    }

    components::scrollView(ui, "details.scroll")
        .position(layout.detailsX + tokens.metrics.space12, scrollY)
        .size(contentWidth, scrollHeight)
        .theme(tokens.component)
        .bind(state.detailsScroll)
        .step(tokens.metrics.lineBody * 2.0f)
        .scrollbarWidth(8.0f)
        .scrollbarGap(tokens.metrics.space8)
        .contentKey(
            item->stableId + "|" + std::to_string(state.revision) + "|" +
            (state.english ? "en" : "zh"))
        .content([&](eui::Ui& body, float measuredWidth, float) {
            const float width = std::min(contentWidth, measuredWidth);
            body.stack("details.content")
                .size(width, contentHeight)
                .content([&] {
                    body.text("details.selected.name")
                        .position(0.0f, 0.0f)
                        .size(width, 40.0f)
                        .text(item->displayName)
                        .fontSize(tokens.metrics.fontControl)
                        .fontWeight(600)
                        .lineHeight(tokens.metrics.lineBody)
                        .wrap(true)
                        .maxWidth(width)
                        .color(tokens.color.text)
                        .build();

                    float y = 44.0f;
                    for (std::size_t index = 0; index < fields.size(); ++index) {
                        const DetailField& field = fields[index];
                        const float rowHeight = rowHeights[index];
                        body.text("details.field." + std::to_string(index) + ".label")
                            .position(0.0f, y)
                            .size(labelWidth, tokens.metrics.lineBody)
                            .text(field.label)
                            .fontSize(tokens.metrics.fontCaption)
                            .lineHeight(tokens.metrics.lineCaption)
                            .color(tokens.color.textMuted)
                            .build();
                        body.text("details.field." + std::to_string(index) + ".value")
                            .position(valueX, y)
                            .size(valueWidth, rowHeight)
                            .text(field.value.empty() ? "-" : field.value)
                            .fontSize(tokens.metrics.fontCaption)
                            .fontFamily(field.monospace ? MonospaceFontFamily() : UiFontFamily())
                            .lineHeight(tokens.metrics.lineCaption)
                            .wrap(true)
                            .maxWidth(valueWidth)
                            .color(tokens.color.text)
                            .build();
                        body.rect("details.field." + std::to_string(index) + ".divider")
                            .position(0.0f, y + rowHeight - tokens.metrics.hairline)
                            .size(width, tokens.metrics.hairline)
                            .color(components::theme::withOpacity(tokens.color.border, 0.55f))
                            .build();
                        y += rowHeight;
                    }
                })
                .build();
        })
        .build();
}

std::vector<DetailField> BuildPlanFields(const AppState& state, const ContextMenuChangePlan& plan) {
    std::vector<DetailField> fields;
    fields.push_back({Tr(state.english, "操作", "Operation"), plan.title, false});
    fields.push_back({Tr(state.english, "目标", "Target"), plan.target, true});
    fields.push_back({Tr(state.english, "影响", "Effect"), plan.effect, false});
    fields.push_back({Tr(state.english, "权限", "Permission"), plan.permission, false});
    fields.push_back({Tr(state.english, "快照", "Snapshot"), plan.snapshotSummary, false});
    fields.push_back({Tr(state.english, "恢复路径", "Recovery"), plan.recoveryPath + "\n" + plan.backupPath, true});
    fields.push_back({Tr(state.english, "变更", "Changes"), JoinValues(plan.changes, "\n"), true});
    return fields;
}

void DrawActionDialog(
    eui::Ui& ui,
    const eui::Screen& screen,
    AppState& state,
    const ui::Tokens& tokens) {
    if (!state.showActionDialog) {
        return;
    }
    const bool preview = state.actionPreview && state.pendingPlan;
    const bool custom = state.actionKind == ContextMenuOperationKind::CreateCustom;
    const float width = preview ? 720.0f : 620.0f;
    const float height = preview ? 570.0f : 520.0f;
    components::DialogStyle dialogStyle(tokens.component);
    dialogStyle.radius = tokens.metrics.radiusPanel;
    dialogStyle.shadow = tokens.dialogShadow;

    components::dialog(ui, "action.dialog")
        .open(true)
        .screen(screen.width, screen.height)
        .size(width, height)
        .theme(tokens.component)
        .style(dialogStyle)
        .onOpenChange([&state](bool open) {
            if (!open) {
                state.showActionDialog = false;
                state.actionBusy = false;
                state.actionError.clear();
                state.pendingPlan.reset();
                ++state.revision;
            }
        })
        .content([&] {
            const float contentWidth = width - tokens.metrics.space24 * 2.0f;
            ui.text("action.title")
                .position(tokens.metrics.space24, 18.0f)
                .size(contentWidth, tokens.metrics.lineTitle)
                .text(preview && state.pendingPlan
                        ? state.pendingPlan->title
                        : OperationLabel(state.actionKind, state.english))
                .fontSize(tokens.metrics.fontSection)
                .fontWeight(600)
                .color(tokens.color.text)
                .build();

            if (!preview) {
                ui.text("action.form.hint")
                    .position(tokens.metrics.space24, 52.0f)
                    .size(contentWidth, tokens.metrics.lineBody)
                    .text(custom
                            ? Tr(state.english, "名称和命令为必填项；保存前会显示精确注册表目标和恢复路径。", "Name and command are required; the exact registry target and recovery path are shown before saving.")
                            : Tr(state.english, "修改名称、图标或命令；留空的字段不会写入。", "Change the name, icon, or command; empty fields are not written."))
                    .fontSize(tokens.metrics.fontBody)
                    .color(tokens.color.textMuted)
                    .build();
                float y = 88.0f;
                if (custom) {
                    ui.text("action.form.scene.label")
                        .position(tokens.metrics.space24, y)
                        .size(contentWidth, tokens.metrics.lineCaption)
                        .text(Tr(state.english, "适用对象", "Scene"))
                        .fontSize(tokens.metrics.fontCaption)
                        .color(tokens.color.textMuted)
                        .build();
                    const std::vector<MenuScene> scenes{
                        MenuScene::File,
                        MenuScene::Directory,
                        MenuScene::DirectoryBackground,
                        MenuScene::Drive,
                        MenuScene::DesktopBackground,
                        MenuScene::AllFilesystemObjects,
                        MenuScene::Folder,
                    };
                    std::vector<std::string> labels;
                    int selected = 0;
                    for (std::size_t index = 0; index < scenes.size(); ++index) {
                        labels.push_back(SceneLabel(scenes[index], state.english));
                        if (scenes[index] == state.formScene) {
                            selected = static_cast<int>(index);
                        }
                    }
                    components::dropdown(ui, "action.form.scene")
                        .position(tokens.metrics.space24, y + 20.0f)
                        .size(contentWidth, tokens.metrics.controlHeight)
                        .theme(tokens.component)
                        .items(std::move(labels))
                        .selected(selected)
                        .accessibleName(Tr(state.english, "适用对象", "Scene"))
                        .onChange([&state, scenes](int value) {
                            state.formScene = scenes[static_cast<std::size_t>(std::clamp(value, 0, static_cast<int>(scenes.size() - 1)))];
                            ++state.revision;
                        })
                        .build();
                    y += 68.0f;
                }
                const float fieldHeight = 34.0f;
                ui.text("action.form.name.label")
                    .position(tokens.metrics.space24, y)
                    .size(contentWidth, tokens.metrics.lineCaption)
                    .text(Tr(state.english, "显示名称", "Display name"))
                    .fontSize(tokens.metrics.fontCaption)
                    .color(tokens.color.textMuted)
                    .build();
                components::input(ui, "action.form.name")
                    .position(tokens.metrics.space24, y + 18.0f)
                    .size(contentWidth, fieldHeight)
                    .theme(tokens.component)
                    .fontSize(tokens.metrics.fontBody)
                    .value(state.formName)
                    .placeholder(Tr(state.english, "例如：在此处打开终端", "For example: Open terminal here"))
                    .accessibleName(Tr(state.english, "显示名称", "Display name"))
                    .onChange([&state](std::string value) {
                        state.formName = std::move(value);
                        ++state.revision;
                    })
                    .build();
                y += 68.0f;
                ui.text("action.form.icon.label")
                    .position(tokens.metrics.space24, y)
                    .size(contentWidth, tokens.metrics.lineCaption)
                    .text(Tr(state.english, "图标位置（可选）", "Icon location (optional)"))
                    .fontSize(tokens.metrics.fontCaption)
                    .color(tokens.color.textMuted)
                    .build();
                components::input(ui, "action.form.icon")
                    .position(tokens.metrics.space24, y + 18.0f)
                    .size(contentWidth, fieldHeight)
                    .theme(tokens.component)
                    .fontSize(tokens.metrics.fontBody)
                    .value(state.formIcon)
                    .placeholder(Tr(state.english, "例如：imageres.dll,3", "For example: imageres.dll,3"))
                    .accessibleName(Tr(state.english, "图标位置", "Icon location"))
                    .onChange([&state](std::string value) {
                        state.formIcon = std::move(value);
                        ++state.revision;
                    })
                    .build();
                y += 68.0f;
                ui.text("action.form.command.label")
                    .position(tokens.metrics.space24, y)
                    .size(contentWidth, tokens.metrics.lineCaption)
                    .text(Tr(state.english, "命令（不会自动执行）", "Command (not executed automatically)"))
                    .fontSize(tokens.metrics.fontCaption)
                    .color(tokens.color.textMuted)
                    .build();
                components::input(ui, "action.form.command")
                    .position(tokens.metrics.space24, y + 18.0f)
                    .size(contentWidth, 76.0f)
                    .theme(tokens.component)
                    .fontSize(tokens.metrics.fontCaption)
                    .fontFamily(MonospaceFontFamily())
                    .multiline(true)
                    .value(state.formCommand)
                    .placeholder(Tr(state.english, "例如：wt.exe -d \"%V\"", "For example: wt.exe -d \"%V\""))
                    .accessibleName(Tr(state.english, "命令", "Command"))
                    .onChange([&state](std::string value) {
                        state.formCommand = std::move(value);
                        ++state.revision;
                    })
                    .build();
                if (!state.actionError.empty()) {
                    ui.text("action.form.error")
                        .position(tokens.metrics.space24, height - 92.0f)
                        .size(contentWidth, tokens.metrics.lineBody * 2.0f)
                        .text(state.actionError)
                        .fontSize(tokens.metrics.fontCaption)
                        .wrap(true)
                        .maxWidth(contentWidth)
                        .color(tokens.color.danger)
                        .build();
                }
                components::button(ui, "action.form.cancel")
                    .position(width - 216.0f, height - 48.0f)
                    .size(92.0f, tokens.metrics.controlHeight)
                    .theme(tokens.component, false)
                    .text(Tr(state.english, "取消", "Cancel"))
                    .fontSize(tokens.metrics.fontBody)
                    .radius(tokens.metrics.radiusControl)
                    .border(tokens.metrics.hairline, tokens.color.border)
                    .onClick([&state] {
                        state.showActionDialog = false;
                        state.pendingPlan.reset();
                        state.actionError.clear();
                        ++state.revision;
                    })
                    .build();
                components::button(ui, "action.form.preview")
                    .position(width - 116.0f, height - 48.0f)
                    .size(92.0f, tokens.metrics.controlHeight)
                    .theme(tokens.component, true)
                    .text(Tr(state.english, "预览", "Preview"))
                    .fontSize(tokens.metrics.fontBody)
                    .radius(tokens.metrics.radiusControl)
                    .disabled(state.actionBusy)
                    .onClick([&state] {
                        const MenuItem* selected = SelectedItem(state);
                        if (state.actionKind == ContextMenuOperationKind::CreateCustom) {
                            SubmitCustomForm(&state);
                        } else if (selected != nullptr) {
                            SubmitEditForm(&state, *selected);
                        }
                    })
                    .build();
                if (state.actionBusy) {
                    ui.text("action.form.busy")
                        .position(tokens.metrics.space24, height - 44.0f)
                        .size(180.0f, tokens.metrics.lineCaption)
                        .text(Tr(state.english, "正在准备变更...", "Preparing change..."))
                        .fontSize(tokens.metrics.fontCaption)
                        .color(tokens.color.info)
                        .build();
                }
            } else {
                const auto fields = BuildPlanFields(state, *state.pendingPlan);
                const float labelWidth = 86.0f;
                const float valueWidth = std::max(40.0f, contentWidth - labelWidth - tokens.metrics.space8);
                std::vector<float> heights;
                float contentHeight = 8.0f;
                for (const DetailField& field : fields) {
                    const int lines = WrappedLineCount(field.value, valueWidth, tokens.metrics.fontCaption);
                    const float rowHeight = std::max(
                        tokens.metrics.lineBody + tokens.metrics.space8,
                        static_cast<float>(lines) * tokens.metrics.lineCaption + tokens.metrics.space4);
                    heights.push_back(rowHeight);
                    contentHeight += rowHeight;
                }
                components::scrollView(ui, "action.preview.scroll")
                    .position(tokens.metrics.space24, 54.0f)
                    .size(contentWidth, height - 132.0f)
                    .theme(tokens.component)
                    .contentKey(state.pendingPlan->title + "|" + std::to_string(state.revision))
                    .content([&](eui::Ui& body, float measuredWidth, float) {
                        const float bodyWidth = std::min(contentWidth, measuredWidth);
                        body.stack("action.preview.content")
                            .size(bodyWidth, contentHeight)
                            .content([&] {
                                float y = 0.0f;
                                for (std::size_t index = 0; index < fields.size(); ++index) {
                                    const DetailField& field = fields[index];
                                    body.text("action.preview.label." + std::to_string(index))
                                        .position(0.0f, y)
                                        .size(labelWidth, tokens.metrics.lineBody)
                                        .text(field.label)
                                        .fontSize(tokens.metrics.fontCaption)
                                        .color(tokens.color.textMuted)
                                        .build();
                                    body.text("action.preview.value." + std::to_string(index))
                                        .position(labelWidth + tokens.metrics.space8, y)
                                        .size(valueWidth, heights[index])
                                        .text(field.value.empty() ? "-" : field.value)
                                        .fontSize(tokens.metrics.fontCaption)
                                        .fontFamily(field.monospace ? MonospaceFontFamily() : UiFontFamily())
                                        .lineHeight(tokens.metrics.lineCaption)
                                        .wrap(true)
                                        .maxWidth(valueWidth)
                                        .color(tokens.color.text)
                                        .build();
                                    y += heights[index];
                                }
                            })
                            .build();
                    })
                    .build();
                if (!state.actionError.empty() || !state.pendingPlan->allowed) {
                    ui.text("action.preview.error")
                        .position(tokens.metrics.space24, height - 92.0f)
                        .size(contentWidth, tokens.metrics.lineBody * 2.0f)
                        .text(state.actionError.empty() ? state.pendingPlan->error : state.actionError)
                        .fontSize(tokens.metrics.fontCaption)
                        .wrap(true)
                        .maxWidth(contentWidth)
                        .color(tokens.color.danger)
                        .build();
                }
                components::button(ui, "action.preview.cancel")
                    .position(width - 216.0f, height - 48.0f)
                    .size(92.0f, tokens.metrics.controlHeight)
                    .theme(tokens.component, false)
                    .text(Tr(state.english, "取消", "Cancel"))
                    .fontSize(tokens.metrics.fontBody)
                    .radius(tokens.metrics.radiusControl)
                    .border(tokens.metrics.hairline, tokens.color.border)
                    .onClick([&state] {
                        state.showActionDialog = false;
                        state.pendingPlan.reset();
                        state.actionError.clear();
                        ++state.revision;
                    })
                    .build();
                components::button(ui, "action.preview.execute")
                    .position(width - 116.0f, height - 48.0f)
                    .size(92.0f, tokens.metrics.controlHeight)
                    .theme(tokens.component, true)
                    .text(Tr(state.english, "执行", "Apply"))
                    .fontSize(tokens.metrics.fontBody)
                    .radius(tokens.metrics.radiusControl)
                    .disabled(state.actionBusy || !state.pendingPlan->allowed)
                    .onClick([&state] { ExecutePendingPlan(&state); })
                    .build();
                if (state.actionBusy) {
                    ui.text("action.preview.busy")
                        .position(tokens.metrics.space24, height - 44.0f)
                        .size(180.0f, tokens.metrics.lineCaption)
                        .text(Tr(state.english, "正在执行并回读...", "Applying and verifying..."))
                        .fontSize(tokens.metrics.fontCaption)
                        .color(tokens.color.info)
                        .build();
                }
            }
        })
        .build();
}

void DrawBatchDialog(
    eui::Ui& ui,
    const eui::Screen& screen,
    AppState& state,
    const ui::Tokens& tokens) {
    components::DialogStyle dialogStyle(tokens.component);
    dialogStyle.radius = tokens.metrics.radiusPanel;
    dialogStyle.shadow = tokens.dialogShadow;
    constexpr float width = 760.0f;
    constexpr float height = 600.0f;
    const float contentWidth = width - tokens.metrics.space24 * 2.0f;
    std::vector<const ContextMenuChangePlan*> plans;
    plans.reserve(state.pendingChanges.size());
    for (const auto& [key, plan] : state.pendingChanges) {
        (void)key;
        plans.push_back(&plan);
    }
    std::sort(plans.begin(), plans.end(), [](const auto* left, const auto* right) {
        if (left->title != right->title) {
            return left->title < right->title;
        }
        return left->stableId < right->stableId;
    });

    components::dialog(ui, "batch.dialog")
        .open(state.showBatchDialog)
        .screen(screen.width, screen.height)
        .size(width, height)
        .theme(tokens.component)
        .style(dialogStyle)
        .onOpenChange([&state](bool open) {
            state.showBatchDialog = open;
            if (!open && !state.batchBusy) {
                state.actionError.clear();
            }
            ++state.revision;
        })
        .content([&] {
            ui.text("batch.title")
                .position(tokens.metrics.space24, 18.0f)
                .size(contentWidth, tokens.metrics.lineTitle)
                .text(Tr(state.english, "批次待应用更改", "Pending batch changes"))
                .fontSize(tokens.metrics.fontSection)
                .fontWeight(600)
                .color(tokens.color.text)
                .build();
            const std::string summary =
                std::to_string(plans.size()) +
                Tr(state.english, " 项更改 · 当前用户 HKCU · 逐项回读验证", " changes · current-user HKCU · verified by read-back");
            ui.text("batch.summary")
                .position(tokens.metrics.space24, 50.0f)
                .size(contentWidth, tokens.metrics.lineBody)
                .text(summary)
                .fontSize(tokens.metrics.fontBody)
                .color(tokens.color.textMuted)
                .build();

            std::vector<float> heights;
            float contentHeight = 0.0f;
            const float valueWidth = contentWidth - 96.0f;
            for (const ContextMenuChangePlan* plan : plans) {
                const int lines = WrappedLineCount(
                    plan->target + "\n" + plan->effect + "\n" + plan->permission,
                    valueWidth,
                    tokens.metrics.fontCaption);
                const float rowHeight = std::max(
                    58.0f,
                    static_cast<float>(lines) * tokens.metrics.lineCaption +
                        tokens.metrics.lineBody + tokens.metrics.space16);
                heights.push_back(rowHeight);
                contentHeight += rowHeight + tokens.metrics.space8;
            }
            contentHeight = std::max(contentHeight, 1.0f);
            components::scrollView(ui, "batch.scroll")
                .position(tokens.metrics.space24, 82.0f)
                .size(contentWidth, height - 160.0f)
                .theme(tokens.component)
                .contentKey(
                    std::to_string(plans.size()) + "|" + std::to_string(state.revision) + "|" +
                    (state.english ? "en" : "zh"))
                .content([&](eui::Ui& body, float measuredWidth, float) {
                    const float bodyWidth = std::min(contentWidth, measuredWidth);
                    body.stack("batch.content")
                        .size(bodyWidth, contentHeight)
                        .content([&] {
                            float y = 0.0f;
                            for (std::size_t index = 0; index < plans.size(); ++index) {
                                const ContextMenuChangePlan& plan = *plans[index];
                                body.rect("batch.row." + std::to_string(index) + ".surface")
                                    .position(0.0f, y)
                                    .size(bodyWidth, heights[index])
                                    .color(tokens.color.surfaceSecondary)
                                    .radius(tokens.metrics.radiusControl)
                                    .border(tokens.metrics.hairline, tokens.color.border)
                                    .build();
                                body.text("batch.row." + std::to_string(index) + ".title")
                                    .position(tokens.metrics.space12, y + tokens.metrics.space8)
                                    .size(bodyWidth - tokens.metrics.space24, tokens.metrics.lineBody)
                                    .text(plan.title + "  ·  " + OperationLabel(plan.kind, state.english))
                                    .fontSize(tokens.metrics.fontBody)
                                    .fontWeight(600)
                                    .color(tokens.color.text)
                                    .build();
                                body.text("batch.row." + std::to_string(index) + ".detail")
                                    .position(
                                        tokens.metrics.space12,
                                        y + tokens.metrics.space8 + tokens.metrics.lineBody)
                                    .size(
                                        bodyWidth - tokens.metrics.space24,
                                        heights[index] - tokens.metrics.lineBody - tokens.metrics.space12)
                                    .text(
                                        plan.target + "\n" + plan.effect + "\n" + plan.permission)
                                    .fontSize(tokens.metrics.fontCaption)
                                    .fontFamily(MonospaceFontFamily())
                                    .lineHeight(tokens.metrics.lineCaption)
                                    .wrap(true)
                                    .maxWidth(bodyWidth - tokens.metrics.space24)
                                    .color(tokens.color.textMuted)
                                    .build();
                                y += heights[index] + tokens.metrics.space8;
                            }
                        })
                        .build();
                })
                .build();
            if (!state.actionError.empty()) {
                ui.text("batch.error")
                    .position(tokens.metrics.space24, height - 78.0f)
                    .size(contentWidth, tokens.metrics.lineBody * 2.0f)
                    .text(state.actionError)
                    .fontSize(tokens.metrics.fontCaption)
                    .wrap(true)
                    .maxWidth(contentWidth)
                    .color(tokens.color.danger)
                    .build();
            }
            components::button(ui, "batch.cancel")
                .position(width - 216.0f, height - 48.0f)
                .size(92.0f, tokens.metrics.controlHeight)
                .theme(tokens.component, false)
                .text(Tr(state.english, "取消", "Cancel"))
                .fontSize(tokens.metrics.fontBody)
                .radius(tokens.metrics.radiusControl)
                .border(tokens.metrics.hairline, tokens.color.border)
                .disabled(state.batchBusy)
                .onClick([&state] {
                    state.showBatchDialog = false;
                    state.actionError.clear();
                    ++state.revision;
                })
                .build();
            components::button(ui, "batch.apply")
                .position(width - 116.0f, height - 48.0f)
                .size(92.0f, tokens.metrics.controlHeight)
                .theme(tokens.component, true)
                .text(state.batchBusy
                        ? Tr(state.english, "正在执行", "Applying")
                        : Tr(state.english, "应用批次", "Apply batch"))
                .fontSize(tokens.metrics.fontBody)
                .radius(tokens.metrics.radiusControl)
                .disabled(state.batchBusy || plans.empty())
                .onClick([&state] { ExecutePendingBatch(&state); })
                .build();
        })
        .build();
}

void DrawFeatureDialog(
    eui::Ui& ui,
    const eui::Screen& screen,
    AppState& state,
    const ui::Tokens& tokens) {
    components::DialogStyle dialogStyle(tokens.component);
    dialogStyle.radius = tokens.metrics.radiusPanel;
    dialogStyle.shadow = tokens.dialogShadow;
    constexpr float width = 760.0f;
    constexpr float height = 590.0f;
    const float contentWidth = width - tokens.metrics.space24 * 2.0f;
    components::dialog(ui, "features.dialog")
        .open(state.showFeatureDialog)
        .screen(screen.width, screen.height)
        .size(width, height)
        .theme(tokens.component)
        .style(dialogStyle)
        .onOpenChange([&state](bool open) {
            state.showFeatureDialog = open;
            ++state.revision;
        })
        .content([&] {
            ui.text("features.title")
                .position(tokens.metrics.space24, 18.0f)
                .size(contentWidth, tokens.metrics.lineTitle)
                .text(Tr(state.english, "上下文菜单功能矩阵", "Context-menu feature matrix"))
                .fontSize(tokens.metrics.fontSection)
                .fontWeight(600)
                .color(tokens.color.text)
                .build();
            const auto& features = state.snapshot ? state.snapshot->featureMatrix
                                                  : std::vector<winbutler::shell::ContextMenuFeature>{};
            const float labelWidth = 120.0f;
            const float valueWidth = contentWidth - labelWidth - tokens.metrics.space8;
            std::vector<float> heights;
            float contentHeight = 0.0f;
            for (const auto& feature : features) {
                const int lines = WrappedLineCount(feature.note, valueWidth, tokens.metrics.fontCaption);
                const float rowHeight = std::max(
                    tokens.metrics.lineBody * 2.0f + tokens.metrics.space8,
                    static_cast<float>(lines) * tokens.metrics.lineCaption + tokens.metrics.lineBody + tokens.metrics.space8);
                heights.push_back(rowHeight);
                contentHeight += rowHeight;
            }
            contentHeight = std::max(contentHeight, 1.0f);
            components::scrollView(ui, "features.scroll")
                .position(tokens.metrics.space24, 54.0f)
                .size(contentWidth, height - 130.0f)
                .theme(tokens.component)
                .contentKey(std::to_string(state.snapshot ? state.snapshot->elapsedMilliseconds : 0) + "|" +
                            (state.english ? "en" : "zh"))
                .content([&](eui::Ui& body, float measuredWidth, float) {
                    const float bodyWidth = std::min(contentWidth, measuredWidth);
                    body.stack("features.content")
                        .size(bodyWidth, contentHeight)
                        .content([&] {
                            float y = 0.0f;
                            for (std::size_t index = 0; index < features.size(); ++index) {
                                const auto& feature = features[index];
                                body.text("features.status." + std::to_string(index))
                                    .position(0.0f, y)
                                    .size(labelWidth, tokens.metrics.lineBody)
                                    .text(FeatureStatusLabel(feature.status, state.english))
                                    .fontSize(tokens.metrics.fontCaption)
                                    .fontWeight(600)
                                    .color(feature.status == FeatureStatus::Implemented
                                            ? tokens.color.success
                                            : (feature.status == FeatureStatus::Later
                                                    ? tokens.color.info
                                                    : tokens.color.warning))
                                    .build();
                                body.text("features.name." + std::to_string(index))
                                    .position(labelWidth + tokens.metrics.space8, y)
                                    .size(valueWidth, tokens.metrics.lineBody)
                                    .text(feature.name)
                                    .fontSize(tokens.metrics.fontBody)
                                    .fontWeight(600)
                                    .color(tokens.color.text)
                                    .build();
                                body.text("features.note." + std::to_string(index))
                                    .position(
                                        labelWidth + tokens.metrics.space8,
                                        y + tokens.metrics.lineBody + tokens.metrics.space4)
                                    .size(valueWidth, heights[index] - tokens.metrics.lineBody - tokens.metrics.space4)
                                    .text(feature.note)
                                    .fontSize(tokens.metrics.fontCaption)
                                    .lineHeight(tokens.metrics.lineCaption)
                                    .wrap(true)
                                    .maxWidth(valueWidth)
                                    .color(tokens.color.textMuted)
                                    .build();
                                y += heights[index];
                            }
                        })
                        .build();
                })
                .build();
            components::button(ui, "features.close")
                .position(width - 116.0f, height - 48.0f)
                .size(92.0f, tokens.metrics.controlHeight)
                .theme(tokens.component, true)
                .text(Tr(state.english, "关闭", "Close"))
                .fontSize(tokens.metrics.fontBody)
                .radius(tokens.metrics.radiusControl)
                .onClick([&state] {
                    state.showFeatureDialog = false;
                    ++state.revision;
                })
                .build();
        })
        .build();
}

void DrawShellPreviewDialog(
    eui::Ui& ui,
    const eui::Screen& screen,
    AppState& state,
    const ui::Tokens& tokens) {
    components::DialogStyle dialogStyle(tokens.component);
    dialogStyle.radius = tokens.metrics.radiusPanel;
    dialogStyle.shadow = tokens.dialogShadow;
    components::dialog(ui, "shellPreview.dialog")
        .open(state.showShellPreviewDialog)
        .screen(screen.width, screen.height)
        .size(620.0f, 330.0f)
        .theme(tokens.component)
        .style(dialogStyle)
        .title(Tr(state.english, "读取真实 Shell 菜单", "Read real Shell menu"))
        .message(Tr(
            state.english,
            "此操作会在后台加载本机 Shell 扩展并枚举 IContextMenu，不会执行任何菜单命令。\n\n"
            "第三方扩展可能在枚举时崩溃、阻塞或产生副作用；结果只用于只读预览。"
            "文件、目录、文件夹背景、驱动器和桌面背景提供实际菜单预览。",
            "This loads local Shell extensions in the background and enumerates IContextMenu without executing commands.\n\n"
            "Third-party extensions may crash, block, or have side effects during enumeration. The result is a read-only preview. "
            "File, directory, folder background, drive, and desktop background have preview targets."))
        .primaryText(Tr(state.english, "加载实际菜单", "Load real menu"))
        .secondaryText(Tr(state.english, "取消", "Cancel"))
        .onPrimary([&state] { LoadShellMenuPreview(&state); })
        .onSecondary([&state] {
            state.showShellPreviewDialog = false;
            ++state.revision;
        })
        .onOpenChange([&state](bool open) {
            state.showShellPreviewDialog = open;
            ++state.revision;
        })
        .build();
}

void DrawModernCaptureDialog(
    eui::Ui& ui,
    const eui::Screen& screen,
    AppState& state,
    const ui::Tokens& tokens) {
    components::DialogStyle dialogStyle(tokens.component);
    dialogStyle.radius = tokens.metrics.radiusPanel;
    dialogStyle.shadow = tokens.dialogShadow;
    components::dialog(ui, "modernCapture.dialog")
        .open(state.showModernCaptureDialog)
        .screen(screen.width, screen.height)
        .size(650.0f, 350.0f)
        .theme(tokens.component)
        .style(dialogStyle)
        .title(Tr(state.english, "捕获当前现代菜单", "Capture current modern menu"))
        .message(Tr(
            state.english,
            "开始后请切到 Explorer，并在目标文件上打开 Windows 11 现代右键菜单。\n\n"
            "应用会等待 6 秒，通过 Windows UI Automation 读取当前可见的菜单项名称、启用状态和可折叠状态。"
            "不会点击、执行或改变任何菜单项。菜单关闭后才结束捕获。",
            "After starting, switch to Explorer and open the Windows 11 modern context menu on the target file.\n\n"
            "The app waits up to 6 seconds and uses Windows UI Automation to read visible item names, enabled state, and expand/collapse state. "
            "It never clicks, executes, or changes a menu item. Keep the menu open until capture finishes."))
        .primaryText(Tr(state.english, "开始捕获", "Start capture"))
        .secondaryText(Tr(state.english, "取消", "Cancel"))
        .onPrimary([&state] { LoadModernMenuCapture(&state); })
        .onSecondary([&state] {
            state.showModernCaptureDialog = false;
            ++state.revision;
        })
        .onOpenChange([&state](bool open) {
            state.showModernCaptureDialog = open;
            ++state.revision;
        })
        .build();
}

void DrawResultDialog(
    eui::Ui& ui,
    const eui::Screen& screen,
    AppState& state,
    const ui::Tokens& tokens) {
    components::DialogStyle dialogStyle(tokens.component);
    dialogStyle.radius = tokens.metrics.radiusPanel;
    dialogStyle.shadow = tokens.dialogShadow;
    std::string message = state.actionResult.message;
    if (!state.actionResult.backupPath.empty()) {
        message += "\n\n" + Tr(state.english, "备份：", "Backup: ") + state.actionResult.backupPath;
    }
    if (!state.actionResult.verification.empty()) {
        message += "\n" + Tr(state.english, "验证：", "Verification: ") + state.actionResult.verification;
    }
    if (!state.actionResult.changes.empty()) {
        message += "\n\n" + Tr(state.english, "变更：", "Changes: ") +
            JoinValues(state.actionResult.changes, "\n");
    }
    components::dialog(ui, "result.dialog")
        .open(state.showResultDialog)
        .screen(screen.width, screen.height)
        .size(620.0f, 380.0f)
        .theme(tokens.component)
        .style(dialogStyle)
        .title(state.actionResult.ok
                ? Tr(state.english, "操作结果", "Operation result")
                : Tr(state.english, "操作未完成", "Operation not completed"))
        .message(message)
        .primaryText(Tr(state.english, "关闭", "Close"))
        .secondaryText("")
        .onPrimary([&state] {
            state.showResultDialog = false;
            ++state.revision;
        })
        .onOpenChange([&state](bool open) {
            state.showResultDialog = open;
            ++state.revision;
        })
        .build();
}

void DrawPlaceholderPage(
    eui::Ui& ui,
    const WorkbenchLayout& layout,
    AppState& state,
    const ui::Tokens& tokens) {
    const auto& text = Text(state.english);
    const ModuleInfo& module = ActiveModule(state);
    const float y = layout.toolbarY;
    const float height = std::max(120.0f, layout.bodyBottom - y);
    DrawStatePanel(
        ui, "placeholder", layout.pageX, y, layout.contentWidth, height, tokens, module.icon,
        tokens.color.info, text.notImplemented, text.notImplementedBody);

    ui.text("placeholder.phase")
        .position(layout.pageX, y + height - 38.0f)
        .size(layout.contentWidth, tokens.metrics.lineCaption)
        .text(std::string(text.plannedPhase) + (state.english ? ": " : "：") +
              (state.english ? module.enPhase : module.zhPhase))
        .fontSize(tokens.metrics.fontCaption)
        .color(tokens.color.textMuted)
        .horizontalAlign(eui::HorizontalAlign::Center)
        .build();
}

void DrawPendingBar(
    eui::Ui& ui,
    const WorkbenchLayout& layout,
    AppState& state,
    const ui::Tokens& tokens) {
    if (state.pendingChanges.empty() && state.undoManifests.empty() && !state.batchBusy) {
        return;
    }
    ui.rect("pending.surface")
        .position(layout.mainX, layout.pendingY)
        .size(layout.mainWidth, layout.pendingHeight)
        .color(tokens.color.surfaceSecondary)
        .radius(tokens.metrics.radiusPanel)
        .border(tokens.metrics.hairline, tokens.color.border)
        .build();

    const float gap = tokens.metrics.space8;
    const float buttonHeight = tokens.metrics.controlHeight;
    const float buttonY = layout.pendingY + (layout.pendingHeight - buttonHeight) * 0.5f;
    const float undoWidth = 104.0f;
    const float discardWidth = 72.0f;
    const float previewWidth = 80.0f;
    const float applyWidth = 92.0f;
    const float buttonsWidth =
        undoWidth + discardWidth + previewWidth + applyWidth + gap * 3.0f;
    const float leftWidth = std::max(80.0f, layout.mainWidth - buttonsWidth - tokens.metrics.space24);
    std::string pendingText;
    if (state.pendingChanges.empty()) {
        pendingText =
            Tr(state.english, "没有待应用更改 · 可撤销批次 ", "No pending changes · undoable batches ") +
            std::to_string(state.undoManifests.size());
    } else {
        pendingText =
            Tr(state.english, "待应用 ", "Pending ") +
            std::to_string(state.pendingChanges.size()) +
            Tr(state.english, " 项 · HKCU 当前用户", " changes · current user HKCU");
    }
    if (state.preparingChanges) {
        pendingText += Tr(state.english, " · 正在准备", " · Preparing");
    }
    if (state.batchBusy) {
        pendingText += Tr(state.english, " · 正在执行", " · Applying");
    }
    ui.text("pending.summary")
        .position(layout.mainX + tokens.metrics.space12, layout.pendingY)
        .size(leftWidth, layout.pendingHeight)
        .text(EllipsizeToWidth(pendingText, leftWidth, tokens.metrics.fontBody))
        .fontSize(tokens.metrics.fontBody)
        .fontWeight(600)
        .color(tokens.color.text)
        .verticalAlign(eui::VerticalAlign::Center)
        .build();

    float x = layout.mainX + layout.mainWidth - buttonsWidth - tokens.metrics.space12;
    components::button(ui, "pending.undo")
        .position(x, buttonY)
        .size(undoWidth, buttonHeight)
        .theme(tokens.component, false)
        .icon(0xF0E2)
        .iconSize(12.0f)
        .fontSize(tokens.metrics.fontCaption)
        .text(Tr(state.english, "撤销上一批", "Undo last"))
        .radius(tokens.metrics.radiusControl)
        .border(tokens.metrics.hairline, tokens.color.border)
        .disabled(state.undoManifests.empty() || state.batchBusy)
        .onClick([&state] { UndoLastBatch(&state); })
        .build();
    x += undoWidth + gap;
    components::button(ui, "pending.discard")
        .position(x, buttonY)
        .size(discardWidth, buttonHeight)
        .theme(tokens.component, false)
        .fontSize(tokens.metrics.fontCaption)
        .text(Tr(state.english, "放弃", "Discard"))
        .radius(tokens.metrics.radiusControl)
        .border(tokens.metrics.hairline, tokens.color.border)
        .disabled(state.batchBusy || state.pendingChanges.empty())
        .onClick([&state] { DiscardPendingChanges(&state); })
        .build();
    x += discardWidth + gap;
    components::button(ui, "pending.preview")
        .position(x, buttonY)
        .size(previewWidth, buttonHeight)
        .theme(tokens.component, false)
        .icon(0xF06E)
        .iconSize(12.0f)
        .fontSize(tokens.metrics.fontCaption)
        .text(Tr(state.english, "预览", "Preview"))
        .radius(tokens.metrics.radiusControl)
        .border(tokens.metrics.hairline, tokens.color.border)
        .disabled(state.batchBusy || state.pendingChanges.empty())
        .onClick([&state] { BeginBatchPreview(&state); })
        .build();
    x += previewWidth + gap;
    components::button(ui, "pending.apply")
        .position(x, buttonY)
        .size(applyWidth, buttonHeight)
        .theme(tokens.component, true)
        .icon(0xF00C)
        .iconSize(12.0f)
        .fontSize(tokens.metrics.fontCaption)
        .text(Tr(state.english, "应用更改", "Apply"))
        .radius(tokens.metrics.radiusControl)
        .disabled(state.batchBusy || state.preparingChanges || state.pendingChanges.empty())
        .onClick([&state] { BeginBatchPreview(&state); })
        .build();
}

void DrawStatusBar(
    eui::Ui& ui,
    const eui::Screen& screen,
    const WorkbenchLayout& layout,
    const AppState& state,
    const ui::Tokens& tokens) {
    const auto& text = Text(state.english);
    const float width = std::max(0.0f, screen.width - layout.sidebarWidth);
    ui.rect("status.surface")
        .position(layout.sidebarWidth, layout.statusY)
        .size(width, tokens.metrics.statusBarHeight)
        .color(tokens.color.surfaceSecondary)
        .build();
    ui.rect("status.border")
        .position(layout.sidebarWidth, layout.statusY)
        .size(width, tokens.metrics.hairline)
        .color(tokens.color.border)
        .build();

    std::string left = Tr(state.english, "HKCU 可写 · HKLM 只读", "HKCU writable · HKLM read-only");
    left += state.english ? "  |  " : "  ·  ";
    if (state.page != ModulePage::ContextMenu) {
        left += text.notImplemented;
    } else {
        if (!state.error.empty()) {
            left += text.scanFailed;
        } else if (state.scanning) {
            left += state.snapshotFromCache
                ? Tr(state.english, "缓存快照 · 正在刷新", "Cached snapshot · refreshing")
                : text.scanning;
        } else if (state.snapshot) {
            left += ScanStatusLabel(state.snapshot->status, state.english);
            left += (state.english ? "  |  " : "  ·  ");
            left += std::to_string(state.snapshot->items.size()) + " " + text.items;
            left += "  ·  " + std::to_string(state.snapshot->elapsedMilliseconds) + " " + text.milliseconds;
            if (state.snapshotFromCache) {
                left += state.english ? "  |  cached" : "  ·  缓存快照";
            } else if (state.cacheInvalidated) {
                left += state.english ? "  |  cache refreshed" : "  ·  缓存已刷新";
            }
        } else {
            left += text.neverScanned;
        }
        const std::size_t warnings = WarningCount(state);
        if (warnings > 0) {
            left += (state.english ? "  |  " : "  ·  ");
            left += std::string(text.scanDiagnostics) + " " + std::to_string(warnings);
        }
        if (!state.pendingChanges.empty()) {
            left += state.english ? "  |  pending " : "  ·  待应用 ";
            left += std::to_string(state.pendingChanges.size());
        }
        if (!state.undoManifests.empty()) {
            left += state.english ? "  |  undoable " : "  ·  可撤销 ";
            left += std::to_string(state.undoManifests.size());
        }
    }

    ui.text("status.left")
        .position(layout.sidebarWidth + tokens.metrics.space16, layout.statusY)
        .size(std::max(0.0f, width - 360.0f), tokens.metrics.statusBarHeight)
        .text(EllipsizeToWidth(left, std::max(80.0f, width - 376.0f), tokens.metrics.fontCaption))
        .fontSize(tokens.metrics.fontCaption)
        .color(tokens.color.textMuted)
        .verticalAlign(eui::VerticalAlign::Center)
        .build();

    const SystemTheme theme = state.snapshot ? state.snapshot->systemTheme : SystemTheme::Unknown;
    const std::string right =
        std::string(text.systemTheme) + (state.english ? ": " : "：") + ThemeLabel(theme, state.english) +
        "  ·  " + (state.english ? "Current user" : "当前用户");
    ui.text("status.right")
        .position(screen.width - 328.0f, layout.statusY)
        .size(312.0f, tokens.metrics.statusBarHeight)
        .text(EllipsizeToWidth(right, 312.0f, tokens.metrics.fontCaption))
        .fontSize(tokens.metrics.fontCaption)
        .color(tokens.color.textMuted)
        .horizontalAlign(eui::HorizontalAlign::Right)
        .verticalAlign(eui::VerticalAlign::Center)
        .build();
}

void DrawReadOnlyDialog(
    eui::Ui& ui,
    const eui::Screen& screen,
    AppState& state,
    const ui::Tokens& tokens) {
    components::DialogStyle dialogStyle(tokens.component);
    dialogStyle.radius = tokens.metrics.radiusPanel;
    dialogStyle.shadow = tokens.dialogShadow;

    components::dialog(ui, "readOnly.dialog")
        .open(state.showReadOnlyDialog)
        .screen(screen.width, screen.height)
        .size(tokens.metrics.dialogWidth, tokens.metrics.dialogHeight)
        .theme(tokens.component)
        .style(dialogStyle)
        .title(Tr(state.english, "权限范围", "Permission scope"))
        .message(Tr(
            state.english,
            "扫描和 HKCU 当前用户写入使用普通用户权限。HKLM、机器级注册项和需要管理员的编辑本期只读。\n\n"
            "每次写入都会先显示目标、影响、权限、注册表树快照和恢复路径；应用后回读验证，失败自动回滚。"
            "现代 Packaged COM 菜单项即使写入 HKCU Blocked，也仍会标记为状态未知，直到资源管理器实际可见性得到确认。",
            "Scanning and current-user HKCU writes run as the normal user. HKLM, machine-scope registrations, and "
            "administrator edits remain read-only in this phase.\n\nEach write previews the target, effect, permission, "
            "registry-tree snapshot, and recovery path, then verifies by reading back and rolls back on failure. "
            "Packaged COM modern-menu items remain marked unknown even after a reversible HKCU Blocked value until "
            "Explorer visibility is verified."))
        .primaryText(Tr(state.english, "知道了", "Acknowledge"))
        .secondaryText(Tr(state.english, "关闭", "Close"))
        .onPrimary([&state] { state.showReadOnlyDialog = false; })
        .onSecondary([&state] { state.showReadOnlyDialog = false; })
        .onOpenChange([&state](bool open) { state.showReadOnlyDialog = open; })
        .build();
}

DslAppConfig BuildAppConfig() {
    return DslAppConfig{}
        .title("win-butler")
        .pageId("winbutler")
        .appId("winbutler")
        .clearColor(ui::Rgb(0xF3F6FA))
        .logicalWindowSize(1280, 800)
        .minWindowSize(1024, 680)
        .highDpi(true)
        .textFont(UiFontPath())
        .fps(30.0)
        .showDebugStatsInTitle(false);
}

}  // namespace

const DslAppConfig& dslAppConfig() {
    static const DslAppConfig config = BuildAppConfig();
    return config;
}

void compose(eui::Ui& ui, const eui::Screen& screen) {
    auto& state = ui.state<AppState>("winbutler.state");
    BeginInitialScan(&state);

    const auto tokens = ui::MakeTokens(state.systemDark);
    const WorkbenchLayout layout = ComputeLayout(screen, tokens, state);
    ui.rect("app.background")
        .size(screen.width, screen.height)
        .color(tokens.color.background)
        .build();

    DrawSidebar(ui, screen, layout, state, tokens);
    DrawPageHeader(ui, layout, state, tokens);
    if (state.page == ModulePage::ContextMenu) {
        DrawSceneNavigation(ui, layout, state, tokens);
        DrawToolbar(ui, layout, state, tokens);
        DrawContextMenuView(ui, layout, state, tokens);
        if (!state.overviewSelected) {
            DrawDetailsPanel(ui, layout, state, tokens, SelectedItem(state));
        }
        DrawPendingBar(ui, layout, state, tokens);
    } else {
        DrawPlaceholderPage(ui, layout, state, tokens);
    }
    DrawStatusBar(ui, screen, layout, state, tokens);
    DrawActionDialog(ui, screen, state, tokens);
    DrawFeatureDialog(ui, screen, state, tokens);
    DrawShellPreviewDialog(ui, screen, state, tokens);
    DrawModernCaptureDialog(ui, screen, state, tokens);
    DrawBatchDialog(ui, screen, state, tokens);
    DrawResultDialog(ui, screen, state, tokens);
    DrawReadOnlyDialog(ui, screen, state, tokens);
}

}  // namespace app
