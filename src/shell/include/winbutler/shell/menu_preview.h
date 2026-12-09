#pragma once

#include "winbutler/shell/catalog.h"

#include <cstdint>
#include <string>
#include <vector>

namespace winbutler::shell {

struct ShellMenuPreviewNode {
    std::string stableId;
    std::string displayName;
    std::string verb;
    std::string helpText;
    int depth = 0;
    bool enabled = true;
    bool separator = false;
    bool submenu = false;
    std::vector<ShellMenuPreviewNode> children;
};

struct ShellMenuPreview {
    bool ok = false;
    bool modern = false;
    std::string error;
    MenuScene scene = MenuScene::File;
    std::uint64_t elapsedMilliseconds = 0;
    std::vector<ShellMenuPreviewNode> items;
};

ShellMenuPreview ProbeShellMenu(MenuScene scene);

ShellMenuPreview ProbeModernMenu(MenuScene scene, std::uint32_t waitMilliseconds);

}  // namespace winbutler::shell
