#include "winbutler/shell/catalog.h"
#include "winbutler/shell/menu_preview.h"
#include "winbutler/shell/operations.h"

#include <Windows.h>

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>

namespace {

std::string JsonEscape(const std::string& value) {
    std::ostringstream output;
    for (const unsigned char ch : value) {
        switch (ch) {
            case '"':
                output << "\\\"";
                break;
            case '\\':
                output << "\\\\";
                break;
            case '\b':
                output << "\\b";
                break;
            case '\f':
                output << "\\f";
                break;
            case '\n':
                output << "\\n";
                break;
            case '\r':
                output << "\\r";
                break;
            case '\t':
                output << "\\t";
                break;
            default:
                if (ch < 0x20) {
                    output << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                           << static_cast<int>(ch) << std::dec;
                } else {
                    output << static_cast<char>(ch);
                }
                break;
        }
    }
    return output.str();
}

void WriteDiagnostics(std::ostream& output, const std::vector<winbutler::shell::Diagnostic>& diagnostics) {
    output << '[';
    for (std::size_t index = 0; index < diagnostics.size(); ++index) {
        if (index != 0) {
            output << ',';
        }
        output << "{\"code\":\"" << JsonEscape(diagnostics[index].code) << "\",\"severity\":\""
               << winbutler::shell::DiagnosticSeverityName(diagnostics[index].severity)
               << "\",\"category\":\""
               << winbutler::shell::DiagnosticCategoryName(diagnostics[index].category)
               << "\",\"message\":\"" << JsonEscape(diagnostics[index].message) << "\"}";
    }
    output << ']';
}

void WriteJson(const winbutler::shell::ScanResult& result) {
    std::cout << "{\n";
    std::cout << "  \"elapsedMilliseconds\":" << result.elapsedMilliseconds << ",\n";
    std::cout << "  \"status\":\"" << winbutler::shell::ScanStatusName(result.status) << "\",\n";
    std::cout << "  \"packageCandidates\":" << result.packageCandidates << ",\n";
    std::cout << "  \"packagesWithContextMenus\":" << result.packagesWithContextMenus << ",\n";
    std::cout << "  \"systemTheme\":\"" << winbutler::shell::ThemeName(result.systemTheme) << "\",\n";
    std::cout << "  \"menuStyle\":{\"style\":\"" << winbutler::shell::MenuStyleName(result.menuStyle.style)
              << "\",\"primaryClassicOverridePresent\":"
              << (result.menuStyle.primaryClassicOverridePresent ? "true" : "false")
              << ",\"secondaryClassicOverridePresent\":"
              << (result.menuStyle.secondaryClassicOverridePresent ? "true" : "false")
              << ",\"evidence\":\"" << JsonEscape(result.menuStyle.evidence) << "\"},\n";
    std::cout << "  \"capabilities\":{\"canScanReadOnly\":"
              << (result.capabilities.canScanReadOnly ? "true" : "false")
              << ",\"canSwitchMenuStyle\":" << (result.capabilities.canSwitchMenuStyle ? "true" : "false")
              << ",\"canModifyItems\":" << (result.capabilities.canModifyItems ? "true" : "false")
              << ",\"canModifyCurrentUserItems\":"
              << (result.capabilities.canModifyCurrentUserItems ? "true" : "false")
              << ",\"canModifyMachineItems\":" << (result.capabilities.canModifyMachineItems ? "true" : "false")
              << ",\"canCreateCustomItems\":" << (result.capabilities.canCreateCustomItems ? "true" : "false")
              << ",\"canDeleteOwnedItems\":" << (result.capabilities.canDeleteOwnedItems ? "true" : "false")
              << ",\"canExportBackup\":" << (result.capabilities.canExportBackup ? "true" : "false")
              << ",\"canRestoreBackup\":" << (result.capabilities.canRestoreBackup ? "true" : "false")
              << ",\"canOpenRegistry\":" << (result.capabilities.canOpenRegistry ? "true" : "false")
              << ",\"canOpenFile\":" << (result.capabilities.canOpenFile ? "true" : "false")
              << ",\"canRestartExplorer\":" << (result.capabilities.canRestartExplorer ? "true" : "false")
              << "},\n";
    std::cout << "  \"featureMatrix\":[";
    for (std::size_t index = 0; index < result.featureMatrix.size(); ++index) {
        if (index != 0) {
            std::cout << ',';
        }
        const auto& feature = result.featureMatrix[index];
        std::cout << "{\"id\":\"" << JsonEscape(feature.id) << "\",\"name\":\""
                  << JsonEscape(feature.name) << "\",\"status\":\""
                  << winbutler::shell::FeatureStatusName(feature.status) << "\",\"note\":\""
                  << JsonEscape(feature.note) << "\"}";
    }
    std::cout << "],\n";
    std::cout << "  \"items\":[";
    for (std::size_t index = 0; index < result.items.size(); ++index) {
        const auto& item = result.items[index];
        if (index != 0) {
            std::cout << ',';
        }
        std::cout << "\n    {"
                  << "\"stableId\":\"" << JsonEscape(item.stableId) << "\","
                  << "\"displayName\":\"" << JsonEscape(item.displayName) << "\","
                  << "\"scene\":\"" << winbutler::shell::SceneName(item.scene) << "\","
                  << "\"kind\":\"" << winbutler::shell::KindName(item.kind) << "\","
                  << "\"category\":\"" << winbutler::shell::CategoryName(item.category) << "\","
                  << "\"friendlyNameSource\":\""
                  << winbutler::shell::FriendlyNameSourceName(item.friendlyNameSource) << "\","
                  << "\"registrationView\":\"" << winbutler::shell::RegistrationViewName(item.registrationView) << "\","
                  << "\"supportStatus\":\"" << winbutler::shell::SupportStatusName(item.supportStatus) << "\","
                  << "\"supportReason\":\"" << JsonEscape(item.supportReason) << "\","
                  << "\"hive\":\"" << winbutler::shell::HiveName(item.hive) << "\","
                  << "\"state\":\"" << winbutler::shell::StateName(item.state) << "\","
                  << "\"stateEvidence\":\"" << JsonEscape(item.stateEvidence) << "\","
                  << "\"registryPath\":\"" << JsonEscape(item.registryPath) << "\","
                  << "\"sourcePath\":\"" << JsonEscape(item.sourcePath) << "\","
                  << "\"clsid\":\"" << JsonEscape(item.clsid) << "\","
                  << "\"handler\":\"" << JsonEscape(item.handler) << "\","
                  << "\"packageFullName\":\"" << JsonEscape(item.packageFullName) << "\","
                  << "\"packageFamilyName\":\"" << JsonEscape(item.packageFamilyName) << "\","
                  << "\"executablePath\":\"" << JsonEscape(item.executablePath) << "\","
                  << "\"command\":\"" << JsonEscape(item.command) << "\","
                  << "\"icon\":\"" << JsonEscape(item.icon) << "\","
                  << "\"iconLocation\":\"" << JsonEscape(item.iconLocation) << "\","
                  << "\"iconSource\":\"" << JsonEscape(item.iconSource) << "\","
                  << "\"iconPngPath\":\"" << JsonEscape(item.iconPngPath) << "\","
                  << "\"extensionType\":\"" << JsonEscape(item.extensionType) << "\","
                  << "\"parentStableId\":\"" << JsonEscape(item.parentStableId) << "\","
                  << "\"submenuSource\":\"" << JsonEscape(item.submenuSource) << "\","
                  << "\"menuDepth\":" << item.menuDepth << ','
                  << "\"hasSubmenu\":" << (item.hasSubmenu ? "true" : "false") << ','
                  << "\"requiresElevation\":" << (item.requiresElevation ? "true" : "false") << ','
                  << "\"capabilities\":{\"canInspect\":" << (item.capabilities.canInspect ? "true" : "false")
                  << ",\"canEnable\":" << (item.capabilities.canEnable ? "true" : "false")
                  << ",\"canDisable\":" << (item.capabilities.canDisable ? "true" : "false")
                  << ",\"canEdit\":" << (item.capabilities.canEdit ? "true" : "false")
                  << ",\"canRename\":" << (item.capabilities.canRename ? "true" : "false")
                  << ",\"canChangeIcon\":" << (item.capabilities.canChangeIcon ? "true" : "false")
                  << ",\"canDelete\":" << (item.capabilities.canDelete ? "true" : "false")
                  << ",\"canReorder\":" << (item.capabilities.canReorder ? "true" : "false")
                  << ",\"canOpenRegistry\":" << (item.capabilities.canOpenRegistry ? "true" : "false")
                  << ",\"canOpenFile\":" << (item.capabilities.canOpenFile ? "true" : "false")
                  << ",\"canExportBackup\":" << (item.capabilities.canExportBackup ? "true" : "false")
                  << ",\"canRestoreBackup\":" << (item.capabilities.canRestoreBackup ? "true" : "false")
                  << ",\"requiresElevation\":" << (item.capabilities.requiresElevation ? "true" : "false")
                  << ",\"requiresExplorerRestart\":"
                  << (item.capabilities.requiresExplorerRestart ? "true" : "false") << "},"
                  << "\"itemTypes\":[";
        for (std::size_t typeIndex = 0; typeIndex < item.itemTypes.size(); ++typeIndex) {
            if (typeIndex != 0) {
                std::cout << ',';
            }
            std::cout << '"' << JsonEscape(item.itemTypes[typeIndex]) << '"';
        }
        std::cout << "],"
                  << "\"rawRegistryData\":[";
        for (std::size_t rawIndex = 0; rawIndex < item.rawRegistryData.size(); ++rawIndex) {
            if (rawIndex != 0) {
                std::cout << ',';
            }
            std::cout << '"' << JsonEscape(item.rawRegistryData[rawIndex]) << '"';
        }
        std::cout << "],"
                  << "\"diagnostics\":";
        WriteDiagnostics(std::cout, item.diagnostics);
        std::cout << '}';
    }
    std::cout << "\n  ],\n  \"diagnostics\":";
    WriteDiagnostics(std::cout, result.diagnostics);
    std::cout << "\n}\n";
}

void WritePlanJson(const winbutler::shell::ContextMenuChangePlan& plan) {
    std::cout << "{\"allowed\":" << (plan.allowed ? "true" : "false")
              << ",\"error\":\"" << JsonEscape(plan.error)
              << "\",\"kind\":\"" << winbutler::shell::ContextMenuOperationName(plan.kind)
              << "\",\"title\":\"" << JsonEscape(plan.title)
              << "\",\"target\":\"" << JsonEscape(plan.target)
              << "\",\"effect\":\"" << JsonEscape(plan.effect)
              << "\",\"permission\":\"" << JsonEscape(plan.permission)
              << "\",\"snapshot\":\"" << JsonEscape(plan.snapshotSummary)
              << "\",\"recoveryPath\":\"" << JsonEscape(plan.recoveryPath)
              << "\",\"backupPath\":\"" << JsonEscape(plan.backupPath)
              << "\",\"changes\":[";
    for (std::size_t index = 0; index < plan.changes.size(); ++index) {
        if (index != 0) {
            std::cout << ',';
        }
        std::cout << '"' << JsonEscape(plan.changes[index]) << '"';
    }
    std::cout << "]}\n";
}

void WriteResultJson(const winbutler::shell::ContextMenuChangeResult& result) {
    std::cout << "{\"ok\":" << (result.ok ? "true" : "false")
              << ",\"rolledBack\":" << (result.rolledBack ? "true" : "false")
              << ",\"message\":\"" << JsonEscape(result.message)
              << "\",\"backupPath\":\"" << JsonEscape(result.backupPath)
              << "\",\"verification\":\"" << JsonEscape(result.verification)
              << "\",\"changes\":[";
    for (std::size_t index = 0; index < result.changes.size(); ++index) {
        if (index != 0) {
            std::cout << ',';
        }
        std::cout << '"' << JsonEscape(result.changes[index]) << '"';
    }
    std::cout << "]}\n";
}

void WriteMenuNodes(const std::vector<winbutler::shell::ShellMenuPreviewNode>& nodes) {
    std::cout << '[';
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        if (index != 0) {
            std::cout << ',';
        }
        const auto& node = nodes[index];
        std::cout << "{\"stableId\":\"" << JsonEscape(node.stableId)
                  << "\",\"displayName\":\"" << JsonEscape(node.displayName)
                  << "\",\"verb\":\"" << JsonEscape(node.verb)
                  << "\",\"helpText\":\"" << JsonEscape(node.helpText)
                  << "\",\"depth\":" << node.depth
                  << ",\"enabled\":" << (node.enabled ? "true" : "false")
                  << ",\"separator\":" << (node.separator ? "true" : "false")
                  << ",\"submenu\":" << (node.submenu ? "true" : "false")
                  << ",\"children\":";
        WriteMenuNodes(node.children);
        std::cout << '}';
    }
    std::cout << ']';
}

std::optional<winbutler::shell::MenuScene> ParseScene(const std::string& value) {
    if (value == "file") {
        return winbutler::shell::MenuScene::File;
    }
    if (value == "directory") {
        return winbutler::shell::MenuScene::Directory;
    }
    if (value == "background") {
        return winbutler::shell::MenuScene::DirectoryBackground;
    }
    if (value == "drive") {
        return winbutler::shell::MenuScene::Drive;
    }
    if (value == "desktop") {
        return winbutler::shell::MenuScene::DesktopBackground;
    }
    return std::nullopt;
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    const bool summary = argc > 1 && std::string(argv[1]) == "--summary";
    const auto result = winbutler::shell::ScanReadOnly();
    if (argc > 1 && std::string(argv[1]) == "--capture-modern") {
        const auto preview = winbutler::shell::ProbeModernMenu(winbutler::shell::MenuScene::File, 8000);
        std::cout << "{\"ok\":" << (preview.ok ? "true" : "false")
                  << ",\"modern\":true,\"error\":\"" << JsonEscape(preview.error)
                  << "\",\"scene\":\"" << winbutler::shell::SceneName(preview.scene)
                  << "\",\"elapsedMilliseconds\":" << preview.elapsedMilliseconds
                  << ",\"items\":";
        WriteMenuNodes(preview.items);
        std::cout << "}\n";
        return preview.ok ? 0 : 6;
    }
    if (argc > 2 && std::string(argv[1]) == "--probe-menu") {
        const auto scene = ParseScene(argv[2]);
        if (!scene) {
            std::cerr << "Unknown scene. Use file, directory, background, drive, or desktop.\n";
            return 2;
        }
        const auto preview = winbutler::shell::ProbeShellMenu(*scene);
        std::cout << "{\"ok\":" << (preview.ok ? "true" : "false")
                  << ",\"error\":\"" << JsonEscape(preview.error)
                  << "\",\"scene\":\"" << winbutler::shell::SceneName(preview.scene)
                  << "\",\"elapsedMilliseconds\":" << preview.elapsedMilliseconds
                  << ",\"items\":";
        WriteMenuNodes(preview.items);
        std::cout << "}\n";
        return preview.ok ? 0 : 5;
    }
    if (argc > 2) {
        const std::string operation = argv[1];
        if (operation == "--restore") {
            const std::string backupPath = argv[2];
            const bool apply = argc > 3 && std::string(argv[3]) == "--apply";
            if (apply) {
                WriteResultJson(winbutler::shell::RestoreContextMenuBackup(backupPath));
            } else {
                std::cout << "{\"operation\":\"RestoreBackup\",\"backupPath\":\"" << JsonEscape(backupPath)
                          << "\",\"apply\":false}\n";
            }
            return 0;
        }

        const std::string stableId = argv[2];
        const auto found = std::find_if(result.items.begin(), result.items.end(), [&](const auto& item) {
            return item.stableId == stableId;
        });
        if (found == result.items.end()) {
            std::cerr << "No context-menu item matched the requested stable ID.\n";
            return 2;
        }
        winbutler::shell::ContextMenuOperationRequest request;
        if (operation == "--disable") {
            request.kind = winbutler::shell::ContextMenuOperationKind::Disable;
        } else if (operation == "--enable") {
            request.kind = winbutler::shell::ContextMenuOperationKind::Enable;
        } else if (operation == "--export") {
            request.kind = winbutler::shell::ContextMenuOperationKind::ExportBackup;
        } else {
            std::cerr << "Unknown operation. Use --disable, --enable, --export, or --restore.\n";
            return 2;
        }
        const auto plan = winbutler::shell::PrepareContextMenuChange(*found, request);
        const bool apply = argc > 3 && std::string(argv[3]) == "--apply";
        if (apply) {
            if (!plan.allowed) {
                return 3;
            }
            const auto change = winbutler::shell::ApplyContextMenuChange(plan);
            WriteResultJson(change);
            return change.ok ? 0 : 4;
        }
        WritePlanJson(plan);
        return 0;
    }
    if (summary) {
        std::size_t shellVerbs = 0;
        std::size_t shellEx = 0;
        std::size_t packagedCom = 0;
        std::size_t auxiliary = 0;
        for (const auto& item : result.items) {
            switch (item.kind) {
                case winbutler::shell::MenuItemKind::ShellVerb:
                    ++shellVerbs;
                    break;
                case winbutler::shell::MenuItemKind::ContextMenuHandler:
                    ++shellEx;
                    break;
                case winbutler::shell::MenuItemKind::PackagedComCommand:
                    ++packagedCom;
                    break;
                default:
                    ++auxiliary;
                    break;
            }
        }
        std::cout << "status=" << winbutler::shell::ScanStatusName(result.status)
                  << " items=" << result.items.size() << " shellVerbs=" << shellVerbs
                  << " shellEx=" << shellEx << " packagedCom=" << packagedCom
                  << " auxiliary=" << auxiliary
                  << " packageCandidates=" << result.packageCandidates
                  << " packagesWithContextMenus=" << result.packagesWithContextMenus
                  << " elapsedMs=" << result.elapsedMilliseconds << '\n';
        return 0;
    }

    WriteJson(result);
    return 0;
}
