#pragma once

namespace app {

struct Strings {
    const char* appName;
    const char* appTagline;
    const char* contextMenuTitle;
    const char* contextMenuSubtitle;
    const char* readOnly;
    const char* readOnlyMode;
    const char* refresh;
    const char* refreshing;
    const char* language;
    const char* search;
    const char* allCategories;
    const char* modernCategory;
    const char* classicCategory;
    const char* allScenes;
    const char* name;
    const char* category;
    const char* type;
    const char* scene;
    const char* state;
    const char* source;
    const char* details;
    const char* noSelection;
    const char* noMatches;
    const char* noMenuItems;
    const char* scanning;
    const char* scanFailed;
    const char* retry;
    const char* scanDiagnostics;
    const char* scanComplete;
    const char* scanPartial;
    const char* scanPermissionLimited;
    const char* unsupported;
    const char* permissionLimitedBody;
    const char* partialSuccessBody;
    const char* systemTheme;
    const char* light;
    const char* dark;
    const char* unknown;
    const char* items;
    const char* milliseconds;
    const char* neverScanned;
    const char* notImplemented;
    const char* notImplementedBody;
    const char* plannedPhase;
    const char* currentMenuStyle;
    const char* modernMenu;
    const char* classicMenu;
    const char* mixedMenu;
    const char* friendlyNameSource;
    const char* stateEvidence;
    const char* registryPath;
    const char* clsid;
    const char* package;
    const char* executable;
    const char* capabilities;
    const char* visibility;
    const char* diagnostics;
    const char* inspectOnly;
    const char* elevationRequired;
    const char* noElevationRequired;
    const char* readOnlyDialogTitle;
    const char* readOnlyDialogMessage;
    const char* acknowledge;
    const char* close;
    const char* file;
    const char* allFilesystemObjects;
    const char* directory;
    const char* directoryBackground;
    const char* drive;
    const char* folder;
    const char* desktopBackground;
    const char* shellVerb;
    const char* shellExtension;
    const char* packagedCom;
    const char* enabled;
    const char* disabled;
    const char* conditional;
    const char* notBlocked;
};

inline constexpr Strings kZh{
    "win-butler",
    "Windows 系统工具",
    "上下文菜单",
    "扫描并管理当前用户上下文菜单项",
    "权限范围",
    "当前用户可写",
    "刷新扫描",
    "正在扫描",
    "English",
    "搜索名称、注册表项或 CLSID",
    "全部",
    "现代",
    "经典",
    "全部场景",
    "名称",
    "菜单类别",
    "类型",
    "场景",
    "状态",
    "来源",
    "详情",
    "选择一项查看详情",
    "没有匹配项",
    "尚未发现上下文菜单项",
    "正在后台扫描上下文菜单...",
    "扫描失败",
    "重试",
    "扫描诊断",
    "扫描完成",
    "部分成功",
    "权限不足",
    "不支持",
    "部分注册表范围无法读取。当前列表只显示成功读取的真实结果。",
    "部分扫描结果可用，诊断信息列出了无法完整读取或解析的项目。",
    "系统主题",
    "浅色",
    "深色",
    "未知",
    "项",
    "毫秒",
    "未扫描",
    "尚未实现",
    "此模块尚未进入当前开发阶段。上下文菜单页已提供只读扫描和当前用户可逆管理。",
    "计划阶段",
    "当前样式",
    "现代上下文菜单",
    "经典上下文菜单",
    "混合菜单状态",
    "名称来源",
    "状态依据",
    "注册表项",
    "CLSID",
    "包",
    "可执行文件",
    "能力",
    "可见条件",
    "诊断",
    "仅支持检查",
    "修改需要管理员权限",
    "当前用户范围可读取",
    "权限范围",
    "扫描和当前用户写入使用普通用户权限。HKLM、机器级注册项和需要管理员的编辑本期只读。\n\n"
    "每次写入都会先显示目标、影响、权限、注册表树快照和恢复路径；应用后回读验证，失败自动回滚。",
    "知道了",
    "关闭",
    "文件",
    "所有文件系统对象",
    "文件夹",
    "文件夹背景",
    "驱动器",
    "文件夹对象",
    "桌面背景",
    "Shell 命令项（Shell verb）",
    "Shell 扩展",
    "Packaged COM",
    "启用",
    "禁用",
    "条件可见",
    "未阻止",
};

inline constexpr Strings kEn{
    "win-butler",
    "Windows system tools",
    "Context menu",
    "Scan and manage current-user context-menu items",
    "Scope",
    "Current user writable",
    "Rescan",
    "Scanning",
    "中文",
    "Search name, registry key, or CLSID",
    "All",
    "Modern",
    "Classic",
    "All scenes",
    "Name",
    "Menu category",
    "Type",
    "Scene",
    "State",
    "Source",
    "Details",
    "Select an item to inspect",
    "No matching items",
    "No context-menu items found",
    "Scanning context menus in the background...",
    "Scan failed",
    "Retry",
    "Scan diagnostics",
    "Complete",
    "Partial success",
    "Permission limited",
    "Unsupported",
    "Some registry scopes could not be read. The list contains only real results that were read successfully.",
    "Some scan results are available. Diagnostics identify items that could not be fully read or parsed.",
    "System theme",
    "Light",
    "Dark",
    "Unknown",
    "items",
    "ms",
    "Not scanned",
    "Not implemented",
    "This module is not part of the current development phase. The context-menu page provides read-only scanning and reversible current-user management.",
    "Planned phase",
    "Current style",
    "Modern context menu",
    "Classic context menu",
    "Mixed menu state",
    "Name source",
    "State evidence",
    "Registry key",
    "CLSID",
    "Package",
    "Executable",
    "Capabilities",
    "Visibility conditions",
    "Diagnostics",
    "Inspect only",
    "Changes require administrator rights",
    "Current-user scope is readable",
    "Permission scope",
    "Scanning and current-user writes run as the normal user. HKLM, machine-scope registrations, and administrator edits remain read-only in this phase.\n\n"
    "Each write previews the target, effect, permission, registry-tree snapshot, and recovery path, then verifies by reading back and rolls back on failure.",
    "Acknowledge",
    "Close",
    "Files",
    "All filesystem objects",
    "Folders",
    "Folder background",
    "Drives",
    "Folder objects",
    "Desktop background",
    "Shell command item (Shell verb)",
    "Shell extension",
    "Packaged COM",
    "Enabled",
    "Disabled",
    "Conditionally visible",
    "Not blocked",
};

inline const Strings& Text(bool english) {
    return english ? kEn : kZh;
}

}  // namespace app
