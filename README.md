# win-butler

[English](README.en.md)

win-butler 是一个面向 Windows 的系统管理工具。一期聚焦资源管理器右键菜单管理。

## 当前状态

M0 技术验证、第 1 期只读工作台和第 2 期上下文菜单管理已经完成：

- 32 位 Win32 扫描器可识别 Shell 命令项、Shell 扩展、Windows 11 Packaged COM、文件类型/ProgID、新建、发送到、打开方式、WinX 和当前系统保留的 IE MenuExt
- 扫描快照提供友好名称来源、真实图标缓存、命令/处理程序、注册视图、支持状态、状态依据、系统主题、当前菜单样式和逐项能力矩阵
- 上下文菜单页以现代/经典分组的折叠菜单树展示，读取 `SubCommands`/`ExtendedSubCommandsKey` 层级
- 可在确认后通过 `IContextMenu::QueryContextMenu` 后台加载真实 Shell 菜单，显示实际子菜单、禁用项和分隔符
- 可在切换到 Explorer 打开真实 Windows 11 现代菜单后，通过 UI Automation 只读捕获当前可见项
- 主 UI 字体使用已安装的 `MesloLGM Nerd Font`，CJK 使用系统回退；现代菜单图标分别解析包 Logo、COM DLL 或注册图标
- 扫描完整性区分完成、部分成功、权限不足和未知，并保留诊断类别
- EUI-NEO 桌面应用采用窄侧栏、紧凑页头、搜索/筛选、列表/详情和状态栏，未实现模块显示“尚未实现”
- 已提供可选本地诊断夹具：经典 Shell 项、ShellEx DLL、Packaged COM MSIX
- 当前扫描在本机约 1.0 到 1.8 秒，结果按菜单项聚合
- 当前用户 Shell 命令项支持编辑、启用/禁用、导出恢复和删除 WinButler 自建项
- Shell 扩展和 Packaged COM 使用 HKCU Blocked 可逆切换；现代菜单最终可见性无法由当前 Windows API 确认时保持“未知”
- HKLM 和需要管理员的编辑仍只读；写入前显示目标、影响、权限、注册表树快照和恢复路径，应用后回读验证

## 一期目标

- Windows 11 现代右键菜单与经典右键菜单样式切换
- 文件、文件夹、文件夹背景、驱动器等场景的菜单项盘点
- 经典上下文菜单中的 Shell 命令项与 Shell 扩展管理
- Windows 11 Packaged COM 右键扩展识别与管理
- 高级用户编辑第三方菜单命令
- 可回滚的注册表变更、变更预览和本地审计记录

## 技术方向

- Shell 层：纯 C++，直接使用 Win32、COM、注册表和 Windows 包 API
- UI：EUI-NEO `v0.6.5`
- 构建：CMake 3.24+、MSVC 2022 或更新版本
- 目标：Windows 11 x86，32 位进程
- 交付：便携版 ZIP，不提供安装程序
- 许可证：MIT

UI 进程默认不提权。机器级写入将由受控提权代理执行白名单操作。

## 构建

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A Win32
cmake --build build --config Release --parallel
```

运行桌面应用：

```powershell
.\build\Release\win_butler.exe
```

运行只读扫描器：

```powershell
.\build\Release\win_butler_scan.exe --summary
.\build\Release\win_butler_scan.exe
```

诊断写入事务（默认只预览；带 `--apply` 才执行）：

```powershell
.\build\Release\win_butler_scan.exe --disable <stable-id>
.\build\Release\win_butler_scan.exe --disable <stable-id> --apply
.\build\Release\win_butler_scan.exe --restore <backup-path> --apply
```

可选：运行仓库已有的单元测试（不是本机验收门槛）：

```powershell
ctest --test-dir build -C Release --output-on-failure
```

## 测试夹具

- `fixtures/classic-shell`：传统 shell 动词注册
- `fixtures/shellex`：可构建的 32 位 `IContextMenu` DLL
- `fixtures/packaged-com`：可构建、签名并显式安装的 64 位 Packaged COM MSIX

夹具只用于可恢复的本机诊断。Packaged COM 夹具默认只构建和签名，不安装；安装需用户明确操作。

## 文档

- [开发规则](AGENTS.md)
- [全产品开发方案与逐期 AI 提示词](docs/DEVELOPMENT_PLAN.md)
- [上下文菜单技术设计](docs/CONTEXT_MENU_TECHNICAL_DESIGN.md)
- [M0 技术验证记录](docs/M0_TECHNICAL_VALIDATION.md)
- [第 1 期技术验证记录](docs/M1_TECHNICAL_VALIDATION.md)
- [第 2 期技术验证记录](docs/M2_TECHNICAL_VALIDATION.md)
- [参考软件与许可证边界](docs/REFERENCE_ANALYSIS.md)

## 参考项目

- [Sordum Windows 11 Classic Context Menu](https://www.sordum.org/14479/windows-11-classic-context-menu-v1-3/)
- [BluePointLilac ContextMenuManager](https://github.com/BluePointLilac/ContextMenuManager)

参考项目只用于功能对照和公开机制研究。win-butler 不复制 ContextMenuManager 的 GPL-3.0 源代码。

## 许可证

[MIT](LICENSE)
