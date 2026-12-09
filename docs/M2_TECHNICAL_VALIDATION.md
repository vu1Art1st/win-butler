# 第 2 期技术验证

日期：2026-11-27

## 范围

本期交付上下文菜单只读发现、归一化分类、当前用户可逆管理和 UI 操作：

- 扫描文件、目录、目录背景、桌面背景、驱动器、文件类型、ProgID、新建、发送到、打开方式、WinX 和 IE MenuExt。
- 使用 Shell/COM/文件元数据解析友好名称和图标；无法解析时使用描述、文件名或通用回退，不把注册表值名当作主标题。
- 当前用户 Shell 命令项支持编辑、启用/禁用、导出恢复和删除 WinButler 自建项。
- Shell 扩展和 Packaged COM 使用 HKCU Blocked 可逆切换；Packaged COM 的最终可见性保持未知。
- 所有写入先生成注册表树快照和恢复文件，应用后回读验证；失败自动回滚。

## 本机环境

- Windows 11 专业版 26H2，版本 `10.0.26300.9974`，64 位。
- 系统显示缩放 150%。
- Visual Studio 18 2026 Build Tools，Win32 x86 Release。
- 应用以当前用户权限启动；没有执行 HKLM 写入或提权代理。

## 构建与检查

- CMake Release 构建成功：`win_butler`、`win_butler_scan`、`win_butler_tests`。
- `ctest --test-dir build-phase1 -C Release --output-on-failure`：1/1 通过，1.34 秒。
- 扫描结果：956 项。
- 来源计数：Shell 命令项 698、Shell 扩展 156、Packaged COM 30、辅助来源 72。
- 包候选 68，声明上下文菜单的包 15。
- 扫描耗时：首次全图标缓存约 1.54 秒；最终缓存后三次为 1.10、0.58、0.56 秒。
- 扫描状态为 `Partial`，来自真实的缺失资源、包路径和资源解析诊断。

## 场景与图标

本机扫描到的场景计数：

| 场景 | 数量 |
| --- | ---: |
| File | 40 |
| AllFilesystemObjects | 14 |
| Directory | 40 |
| DirectoryBackground | 20 |
| Drive | 28 |
| Folder | 14 |
| DesktopBackground | 7 |
| Extension | 178 |
| ProgId | 542 |
| New | 2 |
| SendTo | 7 |
| OpenWith | 40 |
| WinX | 20 |
| Ie | 3 |

本次修正后，现代菜单图标按各自包资源或 COM DLL 分开缓存；抽样结果：

- 文件：`Compare using MobaDiff`，HKCU Shell 命令项，图标来自 Shell Icon 值。
- 目录：`Compare using MobaDiff`，HKCU Shell 命令项，图标来自 Shell Icon 值。
- 桌面背景：HKLM `DesktopBackground\shell\EditStickers`，只读，通用 Shell 图标回退。
- 驱动器：`Find text using MobaFind`，HKCU Shell 命令项，图标来自 Shell Icon 值。
- 文件类型：`.pdf` 的 `PDF转化/提取/压缩`，HKCU Shell 命令项。
- 新建：`.contact\ShellNew`，只读。
- 发送到：`Compressed (zipped) Folder`，只读，图标来自快捷方式目标。
- WinX：`01a - Windows PowerShell`，只读，图标来自快捷方式。
- IE：当前系统仍保留 `Internet Explorer\MenuExt`，只读展示。

### P0/P1 本机修正验证

- 现代菜单 13 个条目原先全部指向同一个 `4067286528702930683.png`；根因是 `Program Files\WindowsApps` 被误判为 `%LOCALAPPDATA%\Microsoft\WindowsApps` 执行别名。修正后除 Photos 两个同源条目外，各应用使用独立图标。
- 文件实际 Shell 菜单目标改为真实 `win_butler.exe`，不再使用临时 `.txt`。
- UI 主字体运行时使用已安装的 `MesloLGM Nerd Font`；CJK 使用系统回退，EUI-NEO 文本渲染加入 normal-hinting 构建补丁。
- “现代捕获”入口在 Explorer 中打开真实 `.exe` 现代右键菜单后，UI Automation 实测捕获 17 个去重可见项：打开、共享对象、以管理员身份运行、固定到“开始”、添加到收藏夹、压缩到、复制文件地址、属性、火绒安全软件、WinRAR、在记事本中编辑、显示更多选项等。

## UI 人工检查

- 150% DPI：窗口物理尺寸约 1942×1256；主界面、工具栏、列表、详情和状态栏完整显示。
- 100% 等效：临时使用 `uiScale=2/3` 在 150% 系统缩放下得到约 1302×856 物理窗口，布局无裁切或重叠；检查后已恢复最终 `uiScale=1.0`。
- 主内容已从技术表格改为菜单树：默认“现代 + 文件”视图显示真实应用名、图标、禁用态和折叠箭头；未解析资源进入默认折叠的“未解析或资源引用”组。
- 经典菜单中的 `ExtendedSubCommandsKey` 子项可展开，例如“文件所有权 → 个人”。
- “真实菜单”按钮先显示安全确认，再在后台通过 `IContextMenu::QueryContextMenu` 枚举实际 Shell 菜单；实测文件菜单包含“打开”“打开方式”“授予访问权限”“发送到”等真实层级、子菜单、禁用项和分隔符。
- “现代捕获”会先要求切换到 Explorer 并在目标文件上打开 Win11 现代菜单；UI Automation 只读取当前可见项，不点击或执行菜单命令。
- 实际 Shell 菜单预览不执行菜单命令；第三方扩展在枚举中触发异常时会显示失败状态，不会假报成功。
- 真实条目详情显示名称、类别、类型、场景、状态、支持说明、状态依据、注册视图、命令、注册表路径、可执行文件和原始注册数据。
- HKCU Shell 扩展详情显示“禁用”操作；HKLM 项显示“需要管理员权限”且不暴露直接写入操作。
- “禁用”操作打开预览对话框，显示精确目标 `HKCU\Software\Microsoft\Windows\CurrentVersion\Shell Extensions\Blocked`、影响、权限、快照说明、恢复路径和变更项。
- 功能矩阵对话框可滚动，显示本期实现、部分实现、后续期和系统/API 不支持状态。
- 表格方向键和鼠标选择已实际触发详情更新；对话框提供取消/关闭按钮和 Escape 焦点作用域。

截图位于被忽略的 `artifacts/`：

- `phase2-final-menu-tree-150.png`：最终 150% 菜单树主界面。
- `phase2-p0-p1-final-150.png`：P0/P1 修复后的最终 150% 界面。
- `phase2-menu-tree-modern-150.png`：现代菜单树和真实应用名。
- `phase2-real-menu-entry-150.png`：真实菜单入口。
- `phase2-real-menu-confirm-150.png`：加载实际 Shell 菜单前的安全确认。
- `phase2-real-menu-loaded-150.png`：真实 Shell 菜单树、子菜单和分隔符。
- `phase2-selected-150.png`：真实 HKLM 条目详情。
- `phase2-hkcu-actions-150.png`：HKCU Shell 扩展详情和可写操作。
- `phase2-preview-150.png`：禁用预览对话框。
- `phase2-feature-final-150.png`：可滚动功能矩阵。
- `phase2-dpi100-equivalent.png`：100% 等效布局检查。

## 可恢复写入检查

使用仓库已有的 `fixtures/classic-shell/Install.ps1`，只写当前用户 `HKCU\Software\Classes\*\shell\WinButlerFixture`。

- 安装后扫描器找到稳定 ID：`verb|HKCU|File|HKCU\Software\Classes\*\shell\WinButlerFixture`。
- 预检计划目标为 `HKCU\Software\Classes\*\shell\WinButlerFixture`，允许执行。
- 应用禁用后回读验证通过，备份写入 `%LOCALAPPDATA%\WinButler\backups`。
- 使用备份恢复后回读验证通过，`LegacyDisable` 已移除。
- 最后运行 fixture 的 `-Uninstall`，确认 `WinButlerFixture` 不存在，零残留。
- 全过程未写入 HKLM，未要求管理员权限。

## Pulse 补强阶段 A/B 本机验证（2026-11-29）

### 构建与只读扫描

- Visual Studio 18 2026 Build Tools，Win32 x86 Release；重新配置 `build-phase1` 后构建成功：`win_butler`、`win_butler_scan`、`win_butler_tests`。
- `ctest --test-dir build-phase1 -C Release --output-on-failure`：1/1 通过，0.95 秒。
- 真实只读扫描摘要：`status=Partial items=964 shellVerbs=706 shellEx=156 packagedCom=30 auxiliary=72 packageCandidates=68 packagesWithContextMenus=15 elapsedMs=412`。
- 扫描仍为 `Partial`，来自真实的缺失资源、包路径和资源解析诊断，不是演示状态。

### 快照缓存

- 测试程序执行了缓存保存/加载往返，条目数、特性矩阵和指纹一致。
- 实际缓存文件：`C:\Users\H4ppy\AppData\Local\WinButler\cache\context-menu\snapshot-v1.bin`，约 922 KB。
- 启动流程先应用缓存快照，再后台完整扫描；界面来源文案会区分“缓存快照，正在刷新”和实时快照。显式刷新先删除缓存，随后以完整扫描结果重建。

### 批次应用与会话撤销

- 使用 `WINBUTLER_BATCH_SMOKE=1` 运行现有测试程序，仅创建 WinButler 自己的临时 HKCU Shell 项 `HKCU\Software\Classes\*\shell\WinButler.CodexBatchSmoke`。
- 批次禁用写入 `LegacyDisable` 后回读通过，生成 `.wbcmb` 批次清单；随后通过会话撤销接口恢复原始注册表树。
- 测试结束后确认 `WinButler.CodexBatchSmoke` 注册表项不存在，零残留；未写入 HKLM，未要求管理员权限。
- 审计记录写入 `%LOCALAPPDATA%\WinButler\logs\audit.jsonl`。

### UI 运行检查

- 最终 Release 应用可启动，默认进入“概览”，显示真实总项数、禁用、条件可见、HKCU 可写、需管理员、只读和诊断统计。
- 场景导航显示基本对象和专门菜单的真实计数；工具栏显示七类状态筛选及计数。
- 列表/详情与快照预览双标签、底部待应用栏和缓存来源文案已接入同一应用状态。
- 当前复核会话的物理桌面为约 1280×800、系统缩放 150%，低于逻辑 1024×680 最小窗口所需物理空间，因此宽布局截图右侧被桌面边界裁切，无法在本会话完成完整 150% 宽窗口视觉验收；此前 M2 的大屏记录仍是现有 150% 基线。代码布局按 `screen.width` 降级，场景栏在较窄逻辑宽度下隐藏，详情转为下方区域。

本次截图位于被忽略的 `artifacts/`：

- `phase2-pulse-overview-full.png`：默认概览和场景导航。
- `phase2-pulse-final-overview.png`：加入初始化筛选保护后的最终默认概览。

## 权限与限制

- HKLM 注册项、机器级 Shell 扩展和需要管理员的编辑本期只读；没有开放提权代理。
- Packaged COM 的 HKCU Blocked 值可逆，但当前 Windows API 无法确认现代菜单最终是否隐藏或显示，因此状态保持未知。
- Regedit 没有文档化的“直接打开指定键”参数；本期复制精确路径并打开注册表编辑器，属于部分实现。
- 新建、发送到、打开方式、WinX 和 IE 菜单本期只读发现；安全编辑留后续期。
- 任意跨来源菜单排序没有可靠 Shell API，永久删除系统/第三方项没有足够恢复保证，均标为系统/API 不支持。
- 没有新增端到端、浏览器、UI 自动化或虚拟机测试目录。
- 本阶段未实现兼容标记、残留项清理、真实菜单预览与稳定 ID 的页面内关联、慢扩展排行；这些仍按 Pulse 方案阶段 C/D/E 推进。
