#pragma once

#include "winbutler/shell/catalog.h"

#include <cstdint>
#include <string>
#include <vector>

namespace winbutler::shell {

enum class ContextMenuOperationKind {
    Enable,
    Disable,
    Edit,
    Rename,
    ChangeIcon,
    EditCommand,
    CreateCustom,
    DeleteOwned,
    ExportBackup,
    RestoreBackup
};

struct ContextMenuOperationRequest {
    ContextMenuOperationKind kind = ContextMenuOperationKind::Enable;
    MenuScene scene = MenuScene::File;
    std::string displayName;
    std::string icon;
    std::string command;
};

struct ContextMenuValueChange {
    std::string relativeKey;
    std::string valueName;
    std::uint32_t type = 0;
    std::vector<std::uint8_t> data;
    bool remove = false;
};

struct ContextMenuChangePlan {
    bool allowed = false;
    std::string error;
    ContextMenuOperationKind kind = ContextMenuOperationKind::Enable;
    std::string stableId;
    std::string title;
    std::string target;
    std::string effect;
    std::string permission;
    std::string snapshotSummary;
    std::string recoveryPath;
    std::string originalHash;
    std::string expectedAfterHash;
    std::string backupPath;
    std::string targetHive;
    std::string targetPath;
    bool targetExisted = false;
    bool deleteKey = false;
    std::vector<std::string> changes;
    std::vector<ContextMenuValueChange> values;
    std::string verification;
};

struct ContextMenuChangeResult {
    bool ok = false;
    bool rolledBack = false;
    std::string message;
    std::string backupPath;
    std::string verification;
    std::vector<std::string> changes;
};

struct ContextMenuBatchResult {
    bool ok = false;
    bool rolledBack = false;
    std::string message;
    std::string verification;
    std::string manifestPath;
    std::vector<std::string> backupPaths;
    std::vector<std::string> changes;
};

ContextMenuChangePlan PrepareContextMenuChange(
    const MenuItem& item,
    const ContextMenuOperationRequest& request);

ContextMenuChangeResult ApplyContextMenuChange(const ContextMenuChangePlan& plan);

ContextMenuBatchResult ApplyContextMenuChangeBatch(
    const std::vector<ContextMenuChangePlan>& plans);

ContextMenuChangeResult RestoreContextMenuBackup(const std::string& backupPath);

ContextMenuBatchResult UndoContextMenuChangeBatch(const std::string& manifestPath);

std::string ExportContextMenuBackup(const MenuItem& item, std::string* error);

bool OpenRegistryLocation(const MenuItem& item, std::string* error);

bool OpenItemFileLocation(const MenuItem& item, std::string* error);

std::string ContextMenuOperationName(ContextMenuOperationKind kind);

}  // namespace winbutler::shell
