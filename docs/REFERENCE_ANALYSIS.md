# 参考软件、Shell 机制与第 0 期审计

- 审计日期：2026-11-26
- 仓库基线：`main`，提交 `5ac5710a1a8ffba4e75e63f3efa6bf779079b111`
- 审计范围：仓库基线、现有 demo 行为、九个参考软件的公开资料、上下文菜单注册机制、UI 技术取舍和本机资源基线
- 约束：本文件只记录可核实事实、明确的平台实现依赖和待核实项。参考软件没有公开说明的内部实现、备份行为或权限范围，不按产品名称推断。

## 1. 审计结论

1. 当前 demo 是一个可构建、可启动的原生 C++ 只读菜单目录。它已经能扫描传统 Shell 命令项、ShellEx ContextMenuHandlers 和 Windows 11 Packaged COM，但还没有菜单管理、样式切换、注册表写入、备份或撤销。
2. 当前数据模型缺少“现代/经典菜单类别”、友好名称来源、图标来源、启用状态证据和条件可见性字段。仅靠 `kind`、`scene` 和 `state` 不能完整表达一个菜单项。
3. 当前 UI 使用 EUI-NEO `v0.6.5`，与仓库的 C++20、CMake、x86 Win32、低空闲资源目标一致。没有证据表明需要迁移到 Win32/WTL、C++/WinRT + WinUI 3 或 Qt Widgets。
4. 当前本机为 Windows 11 专业版 26H2，系统 build `10.0.26300.9974`；两个经典菜单覆盖 CLSID 的 HKCU 项均不存在，HKLM 项均存在，当前检测结果为 Windows 11 默认现代菜单。
5. 当前 demo 的本机基线为：扫描 49 到 67 ms；冷启动约 558 ms；60 秒稳定空闲 CPU 为 0；私有内存约 92.9 MiB；发布 ZIP 约 5.28 MiB。数据来自现有发布 ZIP，不是统计意义上的多轮性能基准。
6. 下一期应进入第 1 期：先冻结只读菜单数据契约和字段来源，再建立工作台 UI 外壳。第 2 期之前不应开放注册表写入。

## 2. 来源核实

访问日期均为 2026-11-26。下表记录本次实际读取的 README、官方页面或官方文档。

| 参考 | 本次核实版本/日期 | 来源 | 许可证/实现备注 |
| --- | --- | --- | --- |
| ContextMenuManager | 最新 Release `3.3.3.1`，发布日期 2021-08-28；仓库最近推送 2024-08-17 | [GitHub README](https://github.com/BluePointLilac/ContextMenuManager) | GPL-3.0；README 明确分为 .NET 3.5 和 .NET 4.0 版本 |
| Sordum Windows 11 Classic Context Menu | `v1.3`，页面更新 2026-11-24 | [官方页面](https://www.sordum.org/14479/windows-11-classic-context-menu-v1-3/) | 免费软件；页面给出两个 CLSID 和 `reg.exe` 命令 |
| Windows Update Blocker | `v1.8`，页面日期 2023-06-10 | [官方页面](https://www.sordum.org/9470/windows-update-blocker-v1-8/) | 免费便携工具；页面说明服务列表和 `Wub.ini` |
| Registry Key Jumper | `v1.3`，页面日期 2019-05-18 | [官方页面](https://www.sordum.org/8110/registry-key-jumper-v1-3/) | 免费便携工具 |
| Drive Icon Manager | `v2.2`，发布日期 2024-08-24 | [GitHub README](https://github.com/Return-Log/Drive-Icon-Manager) | GPL-3.0；README 公开 Python 3.12、PyQt6、pywin32 等依赖 |
| WinTune | `v2.8.0`，发布日期 2026-03-18 | [GitHub README](https://github.com/tranht17/WinTune) | GPL-3.0；官方入口脚本要求 AutoHotkey 2.0 |
| Advanced Renamer | `4.29`，发布日期 2026-11-17；用户指南版权年份 2026 | [Getting Started](https://www.advancedrenamer.com/user_guide/gettingstarted)、[方法列表](https://www.advancedrenamer.com/user_guide/methods)、[标签](https://www.advancedrenamer.com/user_guide/tags)、[下载页](https://www.advancedrenamer.com/download) | 商业软件，个人/商业许可；Windows 10 或更高版本 |
| Firewall App Blocker | `v1.9`，页面日期 2022-09-28 | [官方页面](https://www.sordum.org/8125/firewall-app-blocker-fab-v1-9/) | 免费软件；页面提供命令行示例 |
| NeoHtop | `v1.3.0`，发布日期 2026-10-29 | [GitHub README](https://github.com/Abdenasser/neohtop) | MIT；Rust + Tauri + Svelte，Windows 发布为 x64 安装包 |

## 3. 功能矩阵

状态说明：

- `部分只读`：现有 demo 能扫描或展示，但不能管理。
- `未实现`：当前仓库没有对应页面、数据模型或系统操作。
- `不嵌入`：技术上可以参考，但不把参考项目的 WebView 技术栈引入本项目。

| 模块 | 参考功能范围 | 当前 demo 状态 | 第 0 期结论 |
| --- | --- | --- | --- |
| 上下文菜单管理 | 文件、文件夹、新建、发送到、打开方式、文件类型、IE、WinX、自定义项、启停/改名/图标/删除/定位 | 部分只读；仅 7 类场景、3 类来源 | 进入第 1 期完善只读契约，第 2 期再开放管理 |
| Win11 菜单样式 | 现代/经典切换、状态检测、Explorer 重启提示 | 未实现 | 第 3 期实现；必须同时处理两个 CLSID |
| Windows Update Blocker | 服务启停、保护设置、`Wub.ini` 服务列表、计划任务/进程策略 | 未实现 | 第 4 期前先核实 `Wub.ini` 和命令行细节 |
| Registry Key Jumper | 注册表路径识别、热键、收藏、导入导出、托盘和 Shell 入口 | 未实现 | 第 5 期实现；跳转不等于写入 |
| Drive Icon Manager | 当前用户 SID 下的第三方图标删除、备份、ACL 锁定 | 未实现 | 第 6 期实现；ACL 解锁未验证前不得开放锁定 |
| WinTune | 系统/隐私/Explorer/可选优化、启动项、Hosts、JSON、主题、多语言 | 未实现 | 第 7 期按稳定 tweak ID 实现，不能把注册表集合做成笼统“优化” |
| Advanced Renamer | 批次、方法链、预览、元数据、正则、脚本、复制/移动、撤销 | 未实现 | 第 8 到 10 期分阶段实现 |
| Firewall App Blocker | 程序规则、入站/出站、白名单、本地子网、Explorer 集成、命令行 | 未实现 | 第 11 期使用 Windows Firewall COM API，不解析本地化 `netsh` 文本 |
| NeoHtop | 进程、CPU、内存、GPU、存储、网络、托盘监控 | 未实现 | 不嵌入 Tauri/WebView；第 12 期只评估外部启动或原生重做 |

## 4. 逐项核实

### 4.1 ContextMenuManager

| 审计字段 | 核实结果 |
| --- | --- |
| 参考版本/来源 | GitHub `BluePointLilac/ContextMenuManager`，最新 Release `3.3.3.1`；README 与 Release 元数据已读取 |
| 具体能力 | 启用或禁用文件、文件夹、新建、发送到、打开方式、自定义文件格式、IE、WinX 等菜单项；改名、改图标、定位注册表、定位文件、永久删除；自定义添加菜单项和命令；支持多语言和 150% 缩放 |
| 关联 Windows API 或外部依赖 | README 明确需要 .NET Framework 3.5 或 4.0。参考实现的内部 Windows API 调用未在 README 说明，标为待核实。win-butler 若要重做，平台依赖是 Registry、COM/Shell、文件系统和图标资源 API |
| 所需权限 | README 未明确写“必须管理员”。HKCU 操作和用户级文件通常为普通权限；HKLM、系统文件、机器级注册需要管理员，具体哪些操作提权待核实 |
| 数据持久化 | 修改 Windows 注册表和菜单相关文件；应用自身设置、备份或日志位置未在 README 说明，待核实 |
| 备份/撤销 | README 说明程序尽可能使用系统键值隐藏菜单项，也明确存在“永久删除”；没有公开说明统一备份和撤销机制。备份格式、恢复入口和永久删除的不可逆边界待核实 |
| 兼容限制 | README 明示 Windows 10、8.1、8、7、Vista，32/64 位；没有在 README 中声明 Windows 11 为正式支持范围。当前本地样本版本为 `3.3.3.1`，不能据此扩展官方兼容声明 |
| 与现有 demo 的差距 | 现有 demo 只扫描 7 个经典场景，没有文件类型、ProgID、新建、发送到、打开方式、WinX；没有改名、改图标、启停、删除、自定义项、定位或备份 |

需要特别保留的边界：README 明确提示不同右键管理工具可能使用不同禁用方法，不能把其他工具隐藏的项直接当作不存在；当前 demo 的“扫描到注册表项”不能等同于“资源管理器实际显示该项”。

#### 第 2 期功能对照状态（2026-11-27）

| ContextMenuManager 公开功能 | Win-Butler 第 2 期状态 | 说明 |
| --- | --- | --- |
| 文件、文件夹、文件夹背景、驱动器扫描 | 本期实现 | 按 HKCU/HKLM 分别保留实际注册来源。 |
| Shell 命令项发现 | 本期实现 | 读取 MUIVerb、默认值、命令、图标、条件与原始值。 |
| Shell 扩展发现 | 本期实现 | 解析 ContextMenuHandlers、CLSID、COM 服务器、Approved/Blocked。 |
| Windows 11 现代菜单 Packaged COM 发现 | 本期部分实现 | 可发现并写入可逆 Blocked；当前 Windows API 无法确认最终可见性，状态保持未知。 |
| 文件类型与 ProgID 扩展 | 本期实现 | 扫描 SystemFileAssociations、扩展名类和关联 ProgID。 |
| 新建（New）发现 | 本期部分实现 | 只读盘点 ShellNew；安全编辑留后续期。 |
| 发送到（Send To）发现 | 本期部分实现 | 只读盘点当前用户 SendTo 文件；写入留后续期。 |
| 打开方式（Open With）发现 | 本期部分实现 | 只读盘点 Applications Shell 命令项；关联编辑留后续期。 |
| WinX 发现 | 本期部分实现 | 只读盘点 WinX 快捷方式；维护留后续期。 |
| IE 菜单发现 | 当前系统部分实现 | 系统仍保留 IE MenuExt，只读展示；写入未开放。 |
| 启用、禁用 | 本期实现 | 当前用户 Shell 命令项用 LegacyDisable；Shell 扩展/Packaged COM 用 HKCU Blocked。 |
| 改名、改图标、编辑命令 | 本期实现 | 仅当前用户 Shell 命令项；预览、快照、回读验证。 |
| 自定义添加 | 本期实现 | 写入允许的 HKCU `Software\Classes` 场景，并带 WinButler 管理标记。 |
| 删除 | 本期部分实现 | 只删除 WinButler 自建且带标记的项，未知/系统项不盲目删除。 |
| 导出与恢复 | 本期实现 | 精确注册表树快照；恢复前校验外部变化。 |
| 打开注册表/文件位置 | 本期部分实现 | 文件位置用 Shell 定位；Regedit 无文档化路径参数，复制精确路径后打开。 |
| 搜索、筛选、详情 | 本期实现 | 真实快照驱动，支持场景、类别、状态和原始数据。 |
| 菜单样式切换 | 后续期 | 第 3 期实现两个 CLSID 的检测、快照与恢复。 |
| 批量启用/禁用 | 后续期 | 先稳定单项事务。 |
| 任意调整菜单顺序 | 系统/API 不支持 | Windows Shell 没有可靠的跨来源排序 API。 |
| 永久删除系统/第三方项 | 系统/API 不支持 | 缺少恢复保证，仅提供可逆隐藏。 |

### 4.2 Sordum Windows 11 Classic Context Menu

| 审计字段 | 核实结果 |
| --- | --- |
| 参考版本/来源 | Sordum 官方页面 `v1.3`，更新日期 2026-11-24；页面明确本次修复了 26H2 更新后的切换问题 |
| 具体能力 | 启用 Windows 11 经典右键菜单；恢复 Windows 11 默认现代菜单；检测 Explorer 是否需要重启；提供命令行参数入口；可显示“Command Line Info” |
| 关联 Windows API 或外部依赖 | 页面公开的是注册表路径和 `reg.exe` 命令，内部实现 API 待核实。平台实现需要注册表创建/删除/写入、Shell 变更通知和 Explorer 重启能力 |
| 所需权限 | 页面给出的 CMD 示例要求“以管理员身份运行命令提示符”，但实际写入的是 HKCU。GUI 是否总是提权、是否支持普通用户当前用户切换，页面未说明，待核实 |
| 数据持久化 | 当前用户注册表中的两个 CLSID 覆盖项：`HKCU\Software\Classes\CLSID\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}\InprocServer32` 和 `HKCU\Software\Classes\CLSID\{51668040-5e31-4023-bbe3-149163bd80f1}\InprocServer32`，默认值为空字符串 |
| 备份/撤销 | 页面给出反向 `reg.exe delete` 命令，但没有说明程序是否自动保存原键值、是否支持一键恢复或变更历史。应用级备份/撤销待核实 |
| 兼容限制 | 页面标注仅支持 Windows 11；必须重启 Explorer 生效。26H2 需要两个 CLSID，不能只处理旧版单 CLSID |
| 与现有 demo 的差距 | 当前 demo 没有菜单样式检测，也没有写入或 Explorer 重启入口；只在扫描中区分传统 Shell 项和 Packaged COM，没有把“当前菜单样式”作为独立状态展示 |

本机核实结果：

- 两个 CLSID 的 HKCU `InprocServer32` 均不存在。
- 两个 CLSID 的 HKLM `InprocServer32` 均存在，默认值指向 `C:\Windows\System32\Windows.UI.FileExplorer.dll`。
- 因此当前机器应显示 Windows 11 默认现代菜单；本次没有执行切换。

### 4.3 Windows Update Blocker

| 审计字段 | 核实结果 |
| --- | --- |
| 参考版本/来源 | Sordum 官方页面 `v1.8`，页面日期 2023-06-10 |
| 具体能力 | 启用或禁用 Windows 自动更新；显示 Windows Update 服务状态；选择“Disable Service”后点“Apply Now”；保护服务设置；在 `Wub.ini` 中加入其他服务；Service List Options 最多管理 25 个服务；`wuauserv` 只读显示；提供命令行自动化入口；打开服务管理器和更新疑难解答 |
| 关联 Windows API 或外部依赖 | 页面说明通过服务和 `Wub.ini` 工作。平台实现需要 Service Control Manager、注册表服务启动类型/状态和相关系统任务 API。页面没有公开内部 API；计划任务列表、进程阻止/关闭列表和确切命令行参数待核实 |
| 所需权限 | 修改服务启动类型、运行状态和保护设置需要管理员权限。页面没有逐项写出权限模型，具体动作的提权边界待核实 |
| 数据持久化 | 服务配置持久化在 Windows 服务数据库/注册表；工具自己的配置在 `Wub.ini`。页面明确服务列表使用 `[Service_List]`，示例提到 `dosvc=2,4` |
| 备份/撤销 | 页面说明可以重新选择启用服务并删除 `Wub.ini` 中新增的服务行；没有说明自动保存服务旧值、计划任务旧值、进程策略或 ACL。保护服务设置可能改变 ACL，恢复路径未公开，待核实 |
| 兼容限制 | 支持 Windows 11、10、8.1、8、7、Vista、XP，32/64 位；页面明确该软件不阻止 Microsoft Defender 更新。关闭更新服务可能导致 Microsoft Store、语音输入等组件异常，页面的评论也记录了相关兼容问题 |
| 与现有 demo 的差距 | 完全没有服务查询、服务写入、`Wub.ini` 编辑、任务/进程策略或提权代理 |

对开发计划中“计划任务列表”和“进程阻止/关闭列表”的约束：这些能力在当前官方页面没有逐项核实，不能把它们写成已确认功能。第 4 期开始前应读取官方 `Wub.ini`、实际发布包或可复现行为，再决定是否进入范围。

### 4.4 Registry Key Jumper

| 审计字段 | 核实结果 |
| --- | --- |
| 参考版本/来源 | Sordum 官方页面 `v1.3`，页面日期 2019-05-18 |
| 具体能力 | 选中或复制注册表路径后按 `Ctrl+Alt+X` 跳转；从夹带其他文字的文本中提取路径；收藏增删；导入/导出列表和 HTML 导出；搜索、跳转、删除重复项、创建桌面快捷方式；置顶；启动时隐藏；桌面或“此电脑”上下文菜单；可配置热键和自定义注册表编辑器；托盘快速跳转和“Jump in Clipboard” |
| 关联 Windows API 或外部依赖 | 页面说明会打开 Windows 注册表编辑器，并支持自定义编辑器。平台实现需要注册表路径解析、注册表存在性检查、剪贴板、全局热键、Shell 集成和外部编辑器启动。参考实现的内部 API 未公开，待核实 |
| 所需权限 | 页面未说明普通使用需要管理员。跳转和收藏通常不应修改目标键；桌面/“此电脑”集成、启动项和热键配置的写入位置及权限待核实 |
| 数据持久化 | 收藏列表和设置的位置未在页面说明，待核实；Shell 集成会写入注册表，启动时隐藏、置顶和热键属于工具设置 |
| 备份/撤销 | 页面未说明收藏或设置备份；Shell 集成是否提供安装/移除和恢复流程未说明。跳转本身是导航操作，不应需要修改目标键 |
| 兼容限制 | 页面支持 Windows 11、10、8.1、8、7、Vista、XP，32/64 位；多语言；路径解析必须正确处理方括号、引号、前后缀和 `.reg` 文本 |
| 与现有 demo 的差距 | 没有路径解析、热键、剪贴板、收藏、导入导出、托盘、Shell 集成或外部编辑器入口 |

### 4.5 Drive Icon Manager

| 审计字段 | 核实结果 |
| --- | --- |
| 参考版本/来源 | GitHub `Return-Log/Drive-Icon-Manager`，`v2.2`，发布日期 2024-08-24 |
| 具体能力 | 删除“此电脑”和资源管理器侧边栏中的第三方图标；自动获取当前用户 SID；列出可删除项；按项备份 `.reg`；双击 `.reg` 恢复；一键锁定注册表写入权限，阻止图标再次写入；提示“此电脑”中可能有两个重复项 |
| 关联 Windows API 或外部依赖 | README 明确使用 Python 3.12、PyQt6、`winreg`、`ctypes`、`pywin32`、`pyperclip`、`win32security`、`win32con`、`RegistryPermissionsManager` 等。平台实现涉及注册表枚举/删除、用户 SID、DACL 和 `.reg` 导入导出 |
| 所需权限 | README 明确“使用管理员权限运行软件会自动读取注册表”。删除注册表项和修改权限需要管理员权限 |
| 数据持久化 | 注册表中的 `MyComputer\NameSpace` 和 `Desktop\NameSpace` 项；`.reg` 备份写在程序根目录；ACL 锁定会持久化注册表权限变更 |
| 备份/撤销 | 提供按项 `.reg` 备份和手工双击恢复；删除是永久性的，页面明确要求仔细确认；ACL 锁定后如何自动解锁没有在 README 说明，属于高风险且恢复流程待验证 |
| 兼容限制 | 仅支持 Windows 10/11 非精简版系统；侧边栏路径包含当前用户 SID，不能复制其他用户的路径；锁定后其他软件甚至本程序自身也可能无法读取对应注册表 |
| 与现有 demo 的差距 | 没有驱动器/命名空间图标扫描、SID 关联、删除、备份、ACL 锁定或解锁 |

实现建议的审计结论：删除功能可以先设计为按项备份和恢复；ACL 锁定在保存原 DACL、验证解锁流程并在本机往返成功之前，不应作为可用功能开放。

### 4.6 WinTune

| 审计字段 | 核实结果 |
| --- | --- |
| 参考版本/来源 | GitHub `tranht17/WinTune`，`v2.8.0`，发布日期 2026-03-18；官方入口脚本 `WinTune.ahk` 声明 AutoHotkey 2.0 |
| 具体能力 | 系统优化、隐私优化、Explorer 优化、可选优化、启动项管理、Hosts 编辑、清理开始菜单、功能提示、JSON 配置保存/载入、自截图、多主题、多语言；命令行 `/User`、`/SaveConfig`、`/LoadConfig` |
| 关联 Windows API 或外部依赖 | AutoHotkey 2.0；官方源码可见注册表读写、服务控制、Task Scheduler COM（`Schedule.Service`）、启动项注册表/文件夹、Hosts 文件、开始菜单布局和包管理。没有使用本项目可接受的 C++ 原生 UI 栈 |
| 所需权限 | README 明确要求管理员权限；入口脚本调用 `CheckAdmin`，不满足时会以 `RunAs` 重新启动 |
| 数据持久化 | 注册表、服务、计划任务、启动项、开始菜单布局、Hosts 文件、包状态；优化配置保存为 JSON。示例配置包含 `ClassicContextMenu`、`DisableWindowsSearch`、`DisableMSDefender`、`DisableSystemRestore`、`HostsEdit` 等大量状态键 |
| 备份/撤销 | README 未说明统一旧值备份或撤销。检查官方配置实现可见 `SaveOptimizeConfigAll` 保存的是当前优化状态，`LoadOptimizeConfig` 按配置重新应用目标状态；这不是自动旧值快照。是否存在单独恢复入口待核实 |
| 兼容限制 | Windows 10 或更高版本，Windows Server 2016 或更高；必须管理员；大量系统 tweak 可能受版本、策略、组件安装状态影响；Defender、Windows Search、System Restore 等高风险项不能默认应用 |
| 与现有 demo 的差距 | 没有 WinTune 页面、tweak 数据模型、配置导入导出、启动项、Hosts、服务、任务或包管理 |

实现建议的审计结论：WinTune 只能作为功能与配置键的行为参考，不能直接复制 AutoHotkey 源码。每个 tweak 必须单独记录适用 build、当前值、目标值、权限、旧值快照、恢复方式和组策略检测。

### 4.7 Advanced Renamer

| 审计字段 | 核实结果 |
| --- | --- |
| 参考版本/来源 | Advanced Renamer `4.29`，发布日期 2026-11-17；官方 Getting Started、方法列表、标签和下载页已读取 |
| 具体能力 | 添加文件/文件夹、拖放、重命名文件夹；方法按顺序组合；实时查看新文件名；Start Batch 前预览；F9 启动；Undo Window 撤销整批；支持复制和移动；官方方法为 Add、List、List Replace、Move、New Case、New Name、Remove、Remove Pattern、Renumber、Replace、Script、Swap、Timestamp、Trim；支持正则、脚本、文件/编号/日期/图片/视频/音频/文档/GPS 标签、标签回退和格式参数 |
| 关联 Windows API 或外部依赖 | 官方页面没有说明内部 Windows API 或运行时依赖，标为待核实。平台实现需要文件系统枚举/重命名/复制/移动、Unicode 路径、元数据读取、撤销记录和冲突检测。Windows 版要求 Windows 10 或更高版本 |
| 所需权限 | 页面没有说明必须管理员；实际操作受源文件/目标目录 ACL、只读属性和文件锁定影响。精确的跨卷、系统目录和权限行为待核实 |
| 数据持久化 | 文件系统改名/复制/移动是持久化结果；批次配置保存/载入、撤销记录位置和格式没有在 Getting Started 中说明，待核实 |
| 备份/撤销 | Getting Started 明确提供 Undo Window 撤销整批；撤销是否覆盖 Copy/Move、跨卷、部分成功和脚本方法，页面没有逐项说明，待核实 |
| 兼容限制 | Windows 10 或更高；网站同时提供 macOS/Linux 版本，不能把 Windows API 行为直接视为跨平台行为；元数据标签依赖文件格式和可读元数据 |
| 与现有 demo 的差距 | 没有批次列表、方法链、预览、元数据、正则、脚本、执行、冲突处理或撤销 |

开发计划中已确认的方法列表与官方方法页一致。文件对、批次保存/载入、命令行和外部元数据工具的细节不在本次 Getting Started 范围内，应继续标记待核实。

### 4.8 Firewall App Blocker

| 审计字段 | 核实结果 |
| --- | --- |
| 参考版本/来源 | Sordum 官方页面 `v1.9`，页面日期 2022-09-28 |
| 具体能力 | 拖放或浏览添加程序；阻止/允许/删除；添加进程；入站和出站分别管理；白名单模式；允许本地子网；阻止互联网；限制防火墙选项；`.exe` Explorer 右键集成，可设置为按住 Shift 才显示；Netsh Commands 菜单；命令行支持；多选进程和按最近添加排序 |
| 关联 Windows API 或外部依赖 | 页面明确有 Netsh Commands 菜单和命令行示例。平台实现应优先使用 Windows Firewall COM API（`INetFwPolicy2`、`INetFwRules`）读写规则，不依赖解析本地化命令行输出。参考工具内部是否使用 COM 或 `netsh` 未公开，待核实 |
| 所需权限 | 创建、修改或删除 Windows 防火墙规则需要管理员权限。页面没有逐项写权限要求，具体 UAC 行为和提权入口待核实 |
| 数据持久化 | Windows 防火墙规则；Explorer 右键集成会写入注册表；白名单和规则配置的保存位置未在页面说明 |
| 备份/撤销 | 页面提供 Allow 和 Delete，CLI 示例也有 `/d` 删除；没有说明自动快照、批量恢复或白名单模式的一键回滚。变更前保存相关规则、变更后验证的流程必须由 win-butler 自己设计 |
| 兼容限制 | 支持 Windows 11、10、8.1、8、7、Vista，32/64 位；Windows 防火墙必须启用；不修改 Windows 防火墙默认规则；第三方安全软件可能关闭或接管 Windows 防火墙；白名单会阻止所有未放行的网络访问，打印机等局域网设备可能受影响 |
| 与现有 demo 的差距 | 没有程序选择、防火墙规则扫描、入站/出站规则、白名单、Explorer 集成或命令行 |

### 4.9 NeoHtop

| 审计字段 | 核实结果 |
| --- | --- |
| 参考版本/来源 | GitHub `Abdenasser/neohtop`，`v1.3.0`，发布日期 2026-10-29 |
| 具体能力 | CPU、内存、GPU、存储、网络、进程列表；进程树和进程族；搜索、过滤器、端口搜索；原生应用图标；菜单栏/托盘概览；24 个主题；刷新间隔、暂停和恢复；约两分钟内存图表；关闭主窗口后可选继续运行；设置自动保存和迁移；独立 CLI 项目 |
| 关联 Windows API 或外部依赖 | 官方 Cargo 配置使用 `sysinfo`、`nvml-wrapper`、Windows `DXGI` API、`file_icon_provider`；整体为 Rust + Tauri 2 + Svelte，构建需要 Node.js 22、Rust 1.88+ 和 Tauri 依赖。Tauri 在 Windows 上使用系统 WebView |
| 所需权限 | README 明确“不自动请求提权”；端口/套接字可见性取决于操作系统权限；GPU 计数取决于驱动和硬件。没有把管理员权限作为启动前提 |
| 数据持久化 | 设置自动保存并迁移；图表约两分钟历史保存在内存；官方构建会发送不含持久标识的基础启动计数和版本，功能使用统计可选择性开启 |
| 备份/撤销 | 不适用；这是监控工具，不是系统配置修改工具。设置迁移和恢复由应用自身处理，具体文件位置未在 README 说明 |
| 兼容限制 | 官方 Windows 包为 x64 安装包；GPU 支持依赖 NVIDIA NVML、DXGI 或驱动暴露的计数器；部分传感器和端口信息在权限不足或驱动不支持时保持不可用 |
| 与现有 demo 的差距 | 没有监控模块。不能把 NeoHtop 作为内嵌 UI 依赖，因为会引入 WebView；最多评估外部启动入口，或用原生 Win32/PDH/PSAPI/DXGI 重新实现明确指标 |

## 5. 现代菜单与经典菜单注册机制审计

### 5.1 两类菜单不是一个字段

Windows 11 的“现代菜单”和“经典菜单”首先是一个显示样式状态，不是每个菜单项的统一注册表字段：

- 经典/传统菜单项通常来自 `Software\Classes` 下的 `shell` 和 `shellex\ContextMenuHandlers`。
- Windows 11 现代菜单项主要来自声明 `windows.fileExplorerContextMenus` 的打包应用清单和 Packaged COM 注册。
- 当前用户通过两个 CLSID 覆盖项切换到经典样式后，资源管理器仍可能同时存在经典项和“显示更多选项”中的项。
- 因此每个菜单项至少需要独立的 `menuCategory`、`registration` 和 `stateEvidence`，不能只靠 `kind` 推断。

### 5.2 经典 Shell 命令项

扫描位置：

- `HKCU\Software\Classes\<scope>\shell`
- `HKLM\Software\Classes\<scope>\shell`
- 需要分别保留 Hive，不能只用 HKCR 合并视图做写入目标。

`<scope>` 至少包括：

- `*`
- `AllFilesystemObjects`
- `Directory`
- `Directory\Background`
- `Drive`
- `Folder`
- `DesktopBackground`
- `SystemFileAssociations\<ext>`
- `<ProgID>`

可读取字段：

- 默认值或 `MUIVerb`：显示名称来源。
- `Icon`：图标路径、索引或资源引用。
- `Command` 默认值：命令文本。
- `DelegateExecute`：委托执行 CLSID。
- `Extended`：仅在按住 Shift 等扩展条件显示，不等于禁用。
- `LegacyDisable`：经典隐藏/禁用候选证据。
- `ProgrammaticAccessOnly`：普通用户界面不显示，不能简单等同于“用户禁用”。
- `AppliesTo`：条件可见性。
- `Position`：菜单位置。
- `SubCommands`：子菜单。
- `MultiSelectModel`：多选行为。

### 5.3 经典 ShellEx 处理程序

扫描位置：

- `HKCU\Software\Classes\<scope>\shellex\ContextMenuHandlers`
- `HKLM\Software\Classes\<scope>\shellex\ContextMenuHandlers`

每个处理程序需要保留：

- 处理程序子键名称。
- 默认值或子键名称中的 CLSID。
- `HKCU/HKLM\Software\Classes\CLSID\<CLSID>\InprocServer32`。
- `LocalServer32`、`AppID`、`TreatAs`、`ProgID` 等可选关联。
- Shell Extensions Approved 描述。
- Shell Extensions Blocked 状态。

扫描不得加载第三方 DLL，也不得执行菜单命令。文件路径、版本和签名只能通过文件元数据读取。

### 5.4 Windows 11 Packaged COM

扫描位置：

- `HKLM\Software\Classes\PackagedCom\Package`
- `HKCU\Software\Classes\PackagedCom\Package`
- 包安装位置和 `AppxManifest.xml`。

筛选条件：

- 清单必须声明 `windows.fileExplorerContextMenus`。
- 读取 `desktop4:FileExplorerContextMenus` 下的 `ItemType` 和 `Verb`。
- `Verb` 至少包含 `Id` 和 `Clsid`。
- 与 `PackagedCom\Package\<PackageFullName>\Class\<CLSID>` 和 `Server\<Index>` 关联。

不能把 `PackagedCom\Package` 下的每个 COM 类都当作右键菜单项。当前 demo 已经执行了清单筛选，但显示名称仍可能回退为 verb ID 或资源字符串，图标来源也没有完整解析。

### 5.5 启用状态

当前可作为状态证据的机制：

- 经典 Shell 命令项：`LegacyDisable`、`ProgrammaticAccessOnly`。
- 经典 ShellEx：HKCU/HKLM `Shell Extensions\Blocked` 中以 CLSID 命名的值。
- Packaged COM：M0 已在 Windows Sandbox build 26100 观察到 Blocked 值会使扫描状态从 Enabled 变为 Disabled，再恢复为 Enabled；当前开发机上的资源管理器可见效果仍待人工确认。
- 样式切换：两个 CLSID 的 HKCU 覆盖项是否存在，只能说明菜单样式覆盖状态，不能说明某个菜单项是否启用。

状态不能只存 `Enabled/Disabled`，还应保存：

- 状态证据类型和原始值。
- 是否只是隐藏、是否条件显示、是否被策略阻止。
- 是否需要 Explorer 重启或重新扫描。
- 最近验证时间和验证方式。

### 5.6 字段要求

建议的只读记录字段：

| 字段 | 作用 | 当前 demo 状态 |
| --- | --- | --- |
| `menuCategory` | `Windows11Modern`、`Classic`、`Unknown`，与来源和当前样式分开 | 缺失 |
| `objectScope` | 文件、所有文件系统对象、文件夹、背景、驱动器、扩展名、ProgID、WinX 等 | 只有 7 个 `MenuScene` |
| `friendlyName` | 用户可见名称 | 有 `displayName`，但来源未记录 |
| `friendlyNameSource` | `MUIVerb`、默认值、Approved 描述、包显示名、服务器显示名、回退值 | 缺失 |
| `icon` | 图标路径、索引或资源标识 | 有字段，UI 未展示；ShellEx/Packaged COM 未完整解析 |
| `iconSource` | Shell 值、命令文件、CLSID DefaultIcon、包清单、资源 DLL | 缺失 |
| `registration.hive` | HKCU/HKLM | 有 `hive` |
| `registration.view` | 32/64 位注册表视图 | 代码固定使用 64 位视图，数据模型未显式保存 |
| `registration.path` | 精确注册表路径 | 有 `registryPath` |
| `registration.clsid` | COM 类标识 | 有 `clsid` |
| `registration.packageFullName` | 包完整名 | 有 |
| `registration.packageFamilyName` | 包族名，稳定标识使用 | 有 |
| `enabledState` | 启用、禁用、未知、条件可见、策略阻止 | 只有三种状态 |
| `stateEvidence` | 具体键值、Blocked 值、LegacyDisable 等 | 缺失 |
| `visibilityConditions` | `Extended`、`AppliesTo`、`ProgrammaticAccessOnly`、策略 | 缺失 |
| `kind` | Shell 命令项、ShellEx、Packaged COM | 有 |
| `capabilities` | 可检查、启用、禁用、编辑、删除、排序、提权、重启 Explorer | 缺失 |
| `risk` | 系统项、用户项、包项、第三方项、不可逆风险 | 缺失 |
| `diagnostics` | 缺文件、无效 CLSID、清单损坏、权限不足 | 有部分诊断 |

### 5.7 第 2 期后的实际映射

- `MenuScene` 已覆盖文件、所有文件系统对象、文件夹、文件夹背景、驱动器、文件夹对象、桌面背景、文件类型、ProgID、新建、发送到、打开方式、WinX 和 IE。
- `MenuItemKind` 已覆盖 Shell 命令项、Shell 扩展、Packaged COM、Shell 新建项、发送到项、打开方式命令、WinX 快捷方式和 IE 菜单扩展。
- `ScanShellVerbs`/`ScanShellEx` 已扩展到 `SystemFileAssociations`、扩展名类、关联 ProgID 和 `Applications`。
- `ScanPackagedCom` 读取包显示名、清单 Verb、DLL/Logo 路径和 Blocked 证据；最终可见性仍保持未知。
- 启用状态记录具体证据；Shell 扩展和 Packaged COM 不再仅凭注册值声明实际可见。
- UI 使用“Shell 命令项（Shell verb）”，并在详情显示菜单类别、友好名称来源、图标来源、支持状态、状态证据和原始注册数据。
- UI 已改为现代/经典分组的可折叠菜单树，并可选加载 `IContextMenu::QueryContextMenu` 返回的实际 HMENU 预览；没有子菜单证据的条目不会伪造箭头。
- 扫描固定使用 64 位注册表视图并在 DTO 中显式记录；32 位独立视图仍属于后续兼容性工作。

## 6. UI 技术取舍

### 6.1 保持现状：C++20 + EUI-NEO

建议继续使用。理由是：

- 当前 demo 已在本机完成 32 位 Release 构建、启动和只读扫描。
- EUI-NEO 已提供窗口、输入、字体、图像、异步和基础控件能力，当前 UI 不依赖 WebView。
- 静态 MSVC 运行库、便携 ZIP 和低空闲资源目标已经成立。
- 后续工作主要是补齐工作台布局、共享 token、可访问性和系统页面，不需要先承担一次 UI 框架迁移。

代价：

- EUI-NEO 不是 Windows 原生控件库，复杂表格、对话框、键盘焦点和系统主题需要按实际组件能力补齐。
- 当前构建会带入 EUI-NEO 的完整资源和第三方依赖，发布体积需要单独收敛。

### 6.2 Win32/WTL

适合资源极小、完全依赖系统控件的工具。对本项目的实际取舍：

- 优点：系统控件、依赖少、可控、容易做普通 Win32 提权和 Shell 集成。
- 代价：现有 EUI-NEO 页面和状态要重写；复杂布局、高 DPI、焦点、表格和现代视觉需要自行实现。
- 结论：当前没有证据表明 EUI-NEO 已成为阻塞项，不迁移。

### 6.3 C++/WinRT + WinUI 3

优点：

- 原生 C++，不是 WebView。
- XAML、控件、主题和现代 Windows 视觉成熟。

实际代价：

- 引入 Windows App SDK 和 XAML 部署模型，便携 ZIP、x86 运行和本机验证成本增加。
- 需要重新验证窗口、DPI、打包/非打包启动和系统集成。
- 当前 demo 的 UI 规模还不足以证明 WinUI 3 会降低总开发成本。

结论：保留为未来评估项，不作为第 1 期的迁移目标。

### 6.4 Qt Widgets

优点：

- 成熟的 C++ 桌面控件和布局体系。
- 不依赖 WebView。

实际代价：

- 引入 Qt 运行时和额外部署、许可、体积与升级负担。
- 与现有 EUI-NEO 代码不兼容，需要重写。
- 当前仓库没有 Qt，新增框架违反“不添加第二套 UI 工具包”的仓库边界。

结论：不采用。

### 6.5 Electron/WebView

不采用。原因不是“Electron 不能做 Windows 工具”，而是它不符合本仓库的明确约束：

- 仓库要求原生 C++，不引入 Electron 或 WebView。
- 低空闲 CPU、低内存、便携 ZIP 和系统工具属性更适合原生栈。
- NeoHtop 使用 Tauri/Svelte，其 Windows 端依赖系统 WebView；直接嵌入会把这类运行时和渲染开销带入 Win-Butler。

## 7. 本机运行与资源基线

### 7.1 测量方法

使用的发布物：`artifacts/win-butler-0.1.0-x86.zip`，解压到系统临时目录后运行。测量结束后删除临时目录。

| 指标 | 方法 |
| --- | --- |
| 扫描耗时 | 连续运行 `win_butler_scan.exe --summary` 三次，读取工具输出的 `elapsedMs` |
| 冷启动 | `Process.Start` 后调用 `WaitForInputIdle(15000)`，并轮询 `MainWindowHandle`，记录到首个窗口句柄出现的毫秒数 |
| 稳定空闲 CPU | 窗口出现后等待 10 秒，读取 `TotalProcessorTime`，再等待 60 秒读取一次，计算 CPU 秒差/60 秒 |
| 内存 | 同时读取 `PrivateMemorySize64`、`WorkingSet64` 和 `PagedMemorySize64` |
| 发布体积 | ZIP 文件大小、解压后文件总大小、主程序和扫描器文件大小 |

### 7.2 本机结果

- 操作系统：Windows 11 专业版 26H2，版本 `10.0.26300.9974`
- Explorer：`10.0.26100.9949`
- CPU 逻辑处理器数：32
- 扫描结果：161 项，其中 Shell 命令项 72、ShellEx 59、Packaged COM 30
- 包候选：68 个唯一包名；声明右键菜单的包 15 个
- 扫描耗时：67 ms、49 ms、51 ms
- 冷启动：557.8 ms，窗口标题 `win-butler`，进程响应正常
- 60 秒空闲 CPU：CPU 时间差 0 秒，单核百分比 0.0%，全逻辑处理器百分比 0.0%
- 70 秒时私有内存：97,378,304 字节，约 92.9 MiB
- 70 秒时工作集：107,974,656 字节，约 103.0 MiB
- ZIP：5,537,701 字节，约 5.28 MiB
- 解压后：8,363,358 字节，约 7.98 MiB，32 个文件
- 主程序：2,105,344 字节，约 2.01 MiB
- 扫描器：361,984 字节，约 0.35 MiB

测量限制：

- 冷启动是单次首轮启动，没有清理系统文件缓存，也没有做多轮统计。
- 空闲 CPU 以 60 秒窗口测量，未覆盖 Explorer 交互、菜单打开或系统扫描并发。
- 当前发布 ZIP 包含音乐、演示着色器、额外字体和图像等 EUI-NEO 资源，体积不是最小发布包基线。
- 150% DPI 的既有 M0 记录仍有效，但本次没有重新做 DPI 截图验证。

### 7.3 构建验证

本机使用 Visual Studio 2026 Build Tools 的 CMake 和 MSVC 做了临时目录构建：

- CMake：`4.1.1-msvc1`
- MSVC：`19.50.35722.0`
- Windows SDK：`10.0.26100.0`，目标版本 `10.0.26300`
- 配置：`Visual Studio 18 2026`，`Win32`，`Release`
- `win_butler`、`win_butler_scan`、`win_butler_tests` 构建成功
- `ctest` 1/1 通过，耗时 0.10 秒
- 构建期间出现临时目录 `MSB8029` 警告和 EUI-NEO 头文件 `C4100` 未引用参数警告；不是本次源码失败

### 7.4 本机菜单状态

- 两个经典菜单覆盖 CLSID 的 HKCU 项均不存在。
- 两个 CLSID 的 HKLM 项均存在，指向 `Windows.UI.FileExplorer.dll`。
- 当前检测为 Windows 11 默认现代菜单。
- HKCU/HKLM Shell Extensions Blocked 列表当前均为空。
- 本次没有修改菜单样式、注册表、服务、任务、防火墙或文件系统状态。

## 8. 当前 demo 的实际行为

从第 2 期源码、交互截图和本机运行核对：

- 应用启动后自动在后台执行一次真实扫描，支持“刷新扫描”。
- 支持中英文切换、搜索、场景筛选、单项选择和详情查看。
- 表格列包括名称、菜单类别、类型、场景、状态、支持状态和来源。
- 详情区显示真实图标、名称、类别、类型、场景、状态、支持说明、状态依据、注册视图、命令/处理程序、注册表路径、CLSID、包、可执行文件和原始注册数据。
- 当前用户 Shell 命令项提供编辑、启用/禁用、导出恢复和自建项删除；Shell 扩展/Packaged COM 提供 HKCU Blocked 可逆切换。
- HKLM 和需要管理员的编辑显示“需要管理员权限”，不暴露直接写入。
- “禁用”操作先打开预览，列出目标、影响、权限、快照和恢复路径；应用后回读验证。
- 功能矩阵对话框显示本期实现、部分实现、后续期和系统/API 不支持状态。
- 150% DPI 与 100% 等效布局已人工检查；截图见 `docs/M2_TECHNICAL_VALIDATION.md` 记录。

## 9. 风险与实现要求

| 风险项 | 主要风险 | 进入实现前必须满足 |
| --- | --- | --- |
| Win11 菜单样式切换 | 26H2 需要两个 CLSID，错误键值或未重启 Explorer 会表现为“未生效” | 保存两个键的原始状态，修改后回读，明确 Explorer 重启提示和恢复路径 |
| 经典 Shell 项启停 | `LegacyDisable`、`Extended`、`AppliesTo`、`ProgrammaticAccessOnly` 语义不同 | 记录原始值和可见性条件，不把“隐藏”误报为“禁用” |
| ShellEx Blocked | 一个 CLSID 可能影响多个场景，且 HKCU/HKLM 作用域不同 | 保留 Blocked 列表原值，按 Hive 记录证据，重启后验证可见效果 |
| Packaged COM | 当前只验证了 Blocked 状态读取，未在当前 build 验证 Explorer 可见效果 | 在可恢复本机测试中验证安装、阻止、恢复和重启后状态 |
| Windows Update 服务 | 影响系统更新、Store、语音输入等组件，保护 ACL 可能难以恢复 | 逐项显示服务名/显示名/旧值/权限，保存 ACL 或明确不支持保护 |
| 注册表跳转 | 路径解析错误可能跳到错误键或误执行外部命令 | 只导航，不执行写入；严格解析并展示目标 |
| 驱动器图标/ACL | 删除永久、ACL 锁定可能导致本程序也无法读取 | 按项 `.reg` 备份；ACL 解锁未验证前不开放锁定 |
| WinTune tweak | 大量系统项、Defender/更新/还原点等高风险设置 | 每项稳定 ID、版本、策略检测、旧值快照和恢复路径 |
| Advanced Renamer | 重名、覆盖、跨卷、锁定文件、部分成功和脚本执行 | 执行前预览，冲突阻止或显式选择策略，生成可验证撤销记录 |
| Firewall 白名单 | 可能阻断大量程序、打印机和局域网访问 | 保存规则快照，二次确认，应用后验证并提供一键恢复 |
| 发布体积 | 当前 ZIP 包含未使用的音乐、着色器和字体资源 | 第 1 期评估按实际资源裁剪，不删除现有用户数据 |

## 10. 未决问题

1. `Wub.ini` 中计划任务列表、进程阻止/关闭列表和命令行参数的精确格式尚未从官方页面核实。
2. ContextMenuManager 的备份、恢复、提权和永久删除边界未在 README 中完整说明。
3. Sordum 两个工具的 GUI 是否总以管理员运行、是否自动保存原值，公开页面没有逐项说明。
4. Packaged COM 的 Blocked 列表在当前开发机 Windows 11 26H2 上的可见菜单效果尚未人工确认。
5. 友好名称的 MUI 资源解析、图标资源提取和包清单显示名解析仍需要样本级验证。
6. 文件类型、ProgID、新建、发送到、打开方式、WinX 和 IE 场景的扫描范围尚未进入当前数据模型。
7. WinTune 是否存在独立于 JSON 状态配置的旧值备份或回滚入口，需要继续检查官方实现和实际运行。
8. Advanced Renamer 的批次保存/载入、文件对、脚本沙箱和元数据依赖没有在 Getting Started 中全部说明。
9. Firewall App Blocker 的规则快照、白名单回滚和第三方防火墙交互未在官方页面说明。
10. 当前发布 ZIP 的资源裁剪需要在第 1 期结合 EUI-NEO 组件实际依赖决定，不能在审计阶段直接删除。

## 11. 下一期

下一期是第 3 期：Windows 11 菜单样式切换。

进入条件：

- 保留现有 C++20、CMake、x86 Win32、EUI-NEO 技术栈。
- 基于第 2 期已有 DTO、能力矩阵、事务快照和恢复校验扩展样式键值。
- 在当前 Windows build 验证两个经典菜单 CLSID 的检测与混合状态。
- 切换前保存精确键值，切换后回读并明确 Explorer 重启影响。
- 没有可恢复证据时不宣称样式切换成功。

第 3 期仍不扩展到服务、防火墙、文件批处理或机器级提权代理。

## 12. 本机检查记录

| 检查 | 结果 | 说明 |
| --- | --- | --- |
| `git status` | 通过 | 审计开始时 `main...origin/main` 干净 |
| 仓库规则、开发计划、README | 通过 | 已读取 |
| 现有 CMake/源码/测试/打包脚本 | 通过 | 已读取 |
| 临时目录 Release 构建 | 通过 | `win_butler`、扫描器、单元测试均构建成功 |
| 现有单元测试 | 通过 | `ctest` 1/1，0.10 秒 |
| 扫描器运行 | 通过 | 3 次扫描，49 到 67 ms |
| 桌面程序启动 | 通过 | 窗口出现，进程响应 |
| 60 秒空闲 CPU | 通过 | 0.0% |
| 内存采样 | 通过 | 私有内存约 92.9 MiB |
| 发布体积 | 通过 | ZIP 约 5.28 MiB |
| 菜单样式切换 | 未执行 | 只读检查，不修改系统 |
| 菜单可见效果 | 未验证 | 未打开 Explorer 做人工视觉核对 |
| 管理员操作 | 未验证 | 本次没有执行服务、ACL、防火墙或机器级写入 |
| 100%/150%/200% DPI | 部分沿用既有记录 | M0 记录 150% 通过；本次未重新截图 |

## 13. 许可证与代码边界

ContextMenuManager、Drive Icon Manager 和 WinTune 的公开仓库标明 GPL-3.0。win-butler 是 MIT 许可证，因此：

- 可以阅读公开 README、文档和源码以理解 Windows 机制。
- 不复制参考项目源码、资源、文案、图标或数据结构。
- 不以反编译结果直接生成产品代码。
- 只记录可独立验证的注册表路径、COM 接口、行为矩阵和测试场景。
- 如果未来需要直接复用 GPL 代码，必须先单独评估并调整许可证。

Sordum 和 Advanced Renamer 是外部软件，当前只做公开行为、官方页面和机制对照，不重新分发其二进制或资源。

## 14. 差异化目标

参考软件各自侧重不同：

- Sordum 聚焦样式切换、更新服务、注册表跳转和防火墙的窄功能路径。
- ContextMenuManager 聚焦经典右键菜单管理，覆盖面广，但现代 Packaged COM 不是其核心。
- WinTune 是 AutoHotkey 驱动的系统 tweak 集合。
- Advanced Renamer 是成熟的批量文件工作流工具。
- Drive Icon Manager 是高风险的命名空间图标和 ACL 工具。
- NeoHtop 是 WebView 技术栈的系统监控工具，不能直接嵌入。

win-butler 的差异化目标保持不变：

- 在统一目录模型中区分经典 Shell、ShellEx 和 Windows 11 Packaged COM。
- 显示名称、图标、来源、包身份、适用对象和状态证据。
- 所有写操作有预览、权限说明、旧值快照、回读验证、恢复和审计记录。
- UI 默认不提权，高风险动作通过受控路径执行。
- 保持原生 C++、低空闲资源和便携发布。
