# win-butler

[中文](README.md)

win-butler is a Windows system-management tool. Phase one focuses on File Explorer context-menu management.

## Status

M0 technical validation, the Phase 1 read-only workbench, and Phase 2 context-menu management are complete:

- A 32-bit Win32 scanner recognizes Shell command items, Shell extensions, Windows 11 Packaged COM, file-type/ProgID entries, New, Send To, Open With, WinX, and IE MenuExt registrations still present on the system.
- Scan snapshots expose friendly-name source, cached real icons, command/handler data, registration view, support status, state evidence, system theme, current menu style, and per-item capability matrices.
- The context-menu page renders modern/classic grouped collapsible menu trees and reads `SubCommands`/`ExtendedSubCommandsKey` hierarchy.
- After confirmation, `IContextMenu::QueryContextMenu` can load the real Shell menu in the background, including actual submenus, disabled items, and separators.
- A UI Automation capture path can read the currently visible Windows 11 modern menu after the user opens it in Explorer.
- The UI uses the installed MesloLGM Nerd Font with system CJK fallback; modern-menu icons resolve separately from package logos, COM DLLs, or registered icon values.
- Scan completeness distinguishes complete, partial success, permission-limited, and unknown states with categorized diagnostics.
- The EUI-NEO desktop app uses a narrow sidebar, compact page header, search/filtering, list/details, and a status bar; unavailable modules show "Not implemented".
- Optional local diagnostic fixtures cover classic Shell items, ShellEx DLLs, and Packaged COM MSIX packages.
- The scan currently completes in roughly 1.0 to 1.8 seconds on the development machine.
- Current-user Shell command items support editing, enable/disable, export/recovery, and deletion of WinButler-owned items.
- Shell extensions and Packaged COM use reversible HKCU Blocked entries; modern-menu visibility remains Unknown when the current Windows API cannot confirm the final effect.
- HKLM and administrator edits remain read-only; every write previews target, effect, permission, registry-tree snapshot, and recovery path, then verifies by reading back.

## Phase One Scope

- Windows 11 modern/classic context-menu style switching
- Inventory for files, folders, folder background, and drives
- Management of Shell command items and Shell extensions in classic context menus
- Windows 11 Packaged COM context-menu discovery and management
- Advanced editing of third-party menu commands
- Reversible registry changes, change previews, and local audit history

## Technical Direction

- Shell layer: native C++ using Win32, COM, Registry, and Windows package APIs
- UI: EUI-NEO `v0.6.5`
- Build: CMake 3.24+ with MSVC 2022 or newer
- Target: Windows 11 x86, 32-bit process
- Delivery: portable ZIP only, no installer
- License: MIT

The UI runs unelevated by default. Machine-wide writes will be routed through an allowlisted elevation broker.

## Build

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A Win32
cmake --build build --config Release --parallel
```

Run the desktop app:

```powershell
.\build\Release\win_butler.exe
```

Run the read-only scanner:

```powershell
.\build\Release\win_butler_scan.exe --summary
.\build\Release\win_butler_scan.exe
```

Diagnostic write transactions (preview by default; add `--apply` to execute):

```powershell
.\build\Release\win_butler_scan.exe --disable <stable-id>
.\build\Release\win_butler_scan.exe --disable <stable-id> --apply
.\build\Release\win_butler_scan.exe --restore <backup-path> --apply
```

Optional: run the existing focused unit tests when useful for local diagnosis:

```powershell
ctest --test-dir build -C Release --output-on-failure
```

## Fixtures

- `fixtures/classic-shell`: classic shell verb registration
- `fixtures/shellex`: buildable 32-bit `IContextMenu` DLL
- `fixtures/packaged-com`: buildable and signed 64-bit Packaged COM MSIX

Fixtures are for reversible local diagnosis. The Packaged COM fixture is built and signed but not installed by default.

## Documentation

- [Repository development rules](AGENTS.md)
- [Product development plan and per-phase AI prompts](docs/DEVELOPMENT_PLAN.md)
- [Context-menu technical design](docs/CONTEXT_MENU_TECHNICAL_DESIGN.md)
- [M0 technical validation record](docs/M0_TECHNICAL_VALIDATION.md)
- [Phase 1 technical validation record](docs/M1_TECHNICAL_VALIDATION.md)
- [Phase 2 technical validation record](docs/M2_TECHNICAL_VALIDATION.md)
- [Reference analysis and license boundary](docs/REFERENCE_ANALYSIS.md)

## License

[MIT](LICENSE)
