#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace winbutler::shell {

enum class Hive {
    CurrentUser,
    LocalMachine
};

enum class MenuScene {
    File,
    AllFilesystemObjects,
    Directory,
    DirectoryBackground,
    Drive,
    Folder,
    DesktopBackground,
    Extension,
    ProgId,
    New,
    SendTo,
    OpenWith,
    WinX,
    Ie
};

enum class MenuItemKind {
    ShellVerb,
    ContextMenuHandler,
    PackagedComCommand,
    ShellNew,
    SendTo,
    OpenWith,
    WinXShortcut,
    IeMenuExtension
};

enum class MenuCategory {
    Classic,
    Modern,
    Unknown
};

enum class FriendlyNameSource {
    MuiVerb,
    DefaultValue,
    ApprovedList,
    ManifestVerb,
    ServerDisplayName,
    CommandFileDescription,
    CommandFileName,
    ComServerDescription,
    ComServerFileName,
    AssociatedTypeName,
    FileSystemName,
    PackageDisplayName,
    RegistryKeyName,
    ClassId,
    Unknown
};

enum class EffectiveState {
    Enabled,
    Disabled,
    Conditional,
    Unknown
};

enum class DiagnosticSeverity {
    Info,
    Warning,
    Error
};

enum class DiagnosticCategory {
    General,
    Permission,
    Unsupported,
    DataIntegrity,
    MissingResource
};

enum class ScanStatus {
    Complete,
    Partial,
    PermissionLimited,
    Unknown
};

enum class SupportStatus {
    Supported,
    ReadOnly,
    RequiresElevation,
    UnsupportedByApi,
    NotApplicable,
    Unknown
};

enum class FeatureStatus {
    Implemented,
    Partial,
    Later,
    UnsupportedByApi,
    NotApplicable,
    Unknown
};

enum class RegistrationView {
    Native64,
    Native32,
    FileSystem,
    PackageManifest,
    Unknown
};

struct Diagnostic {
    std::string code;
    std::string message;
    DiagnosticSeverity severity = DiagnosticSeverity::Warning;
    DiagnosticCategory category = DiagnosticCategory::General;
};

struct ContextMenuFeature {
    std::string id;
    std::string name;
    FeatureStatus status = FeatureStatus::Unknown;
    std::string note;
};

struct ItemCapabilities {
    bool canInspect = true;
    bool canEnable = false;
    bool canDisable = false;
    bool canEdit = false;
    bool canRename = false;
    bool canChangeIcon = false;
    bool canDelete = false;
    bool canReorder = false;
    bool canOpenRegistry = false;
    bool canOpenFile = false;
    bool canExportBackup = false;
    bool canRestoreBackup = false;
    bool requiresElevation = false;
    bool requiresExplorerRestart = false;
};

struct ShellCapabilities {
    bool canScanReadOnly = true;
    bool canSwitchMenuStyle = false;
    bool canModifyItems = false;
    bool canModifyCurrentUserItems = false;
    bool canModifyMachineItems = false;
    bool canCreateCustomItems = false;
    bool canDeleteOwnedItems = false;
    bool canExportBackup = false;
    bool canRestoreBackup = false;
    bool canOpenRegistry = false;
    bool canOpenFile = false;
    bool canRestartExplorer = false;
};

enum class SystemTheme {
    Light,
    Dark,
    Unknown
};

enum class MenuStyle {
    Modern,
    Classic,
    Mixed,
    Unknown
};

struct MenuStyleSnapshot {
    MenuStyle style = MenuStyle::Unknown;
    bool primaryClassicOverridePresent = false;
    bool secondaryClassicOverridePresent = false;
    std::string primaryClsid;
    std::string secondaryClsid;
    std::string evidence;
    bool changeRequiresExplorerRestart = true;
};

struct MenuItem {
    std::string stableId;
    std::string displayName;
    MenuScene scene = MenuScene::File;
    MenuItemKind kind = MenuItemKind::ShellVerb;
    MenuCategory category = MenuCategory::Unknown;
    FriendlyNameSource friendlyNameSource = FriendlyNameSource::Unknown;
    RegistrationView registrationView = RegistrationView::Unknown;
    SupportStatus supportStatus = SupportStatus::Unknown;
    std::string supportReason;
    Hive hive = Hive::CurrentUser;
    std::string registryPath;
    std::string sourcePath;
    std::string clsid;
    std::string handler;
    std::string packageFullName;
    std::string packageFamilyName;
    std::string executablePath;
    std::string command;
    std::string icon;
    std::string iconLocation;
    std::string iconSource;
    std::string iconPngPath;
    std::string publisher;
    std::string version;
    std::string extensionType;
    std::string parentStableId;
    std::string submenuSource;
    int menuDepth = 0;
    bool hasSubmenu = false;
    EffectiveState state = EffectiveState::Unknown;
    std::string stateEvidence;
    std::vector<std::string> visibilityConditions;
    std::vector<std::string> rawRegistryData;
    bool requiresElevation = false;
    ItemCapabilities capabilities;
    std::vector<std::string> itemTypes;
    std::vector<Diagnostic> diagnostics;
};

struct ScanResult {
    std::vector<MenuItem> items;
    std::vector<Diagnostic> diagnostics;
    ScanStatus status = ScanStatus::Unknown;
    std::uint64_t elapsedMilliseconds = 0;
    std::size_t packageCandidates = 0;
    std::size_t packagesWithContextMenus = 0;
    SystemTheme systemTheme = SystemTheme::Unknown;
    MenuStyleSnapshot menuStyle;
    ShellCapabilities capabilities;
    std::vector<ContextMenuFeature> featureMatrix;
};

ScanResult ScanReadOnly();

std::string ToUtf8(const std::wstring& value);
std::wstring ToWide(const std::string& value);

std::string HiveName(Hive hive);
std::string SceneName(MenuScene scene);
std::string KindName(MenuItemKind kind);
std::string CategoryName(MenuCategory category);
std::string StateName(EffectiveState state);
std::string ThemeName(SystemTheme theme);
std::string MenuStyleName(MenuStyle style);
std::string DiagnosticSeverityName(DiagnosticSeverity severity);
std::string DiagnosticCategoryName(DiagnosticCategory category);
std::string ScanStatusName(ScanStatus status);
std::string SupportStatusName(SupportStatus status);
std::string FeatureStatusName(FeatureStatus status);
std::string RegistrationViewName(RegistrationView view);
std::string FriendlyNameSourceName(FriendlyNameSource source);

}  // namespace winbutler::shell
