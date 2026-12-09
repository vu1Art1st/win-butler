#pragma once

#include "winbutler/shell/catalog.h"

#include <cstdint>
#include <string>

namespace winbutler::shell {

struct ContextMenuSnapshotCache {
    ScanResult snapshot;
    std::uint64_t fingerprint = 0;
    std::uint64_t savedAtUnixSeconds = 0;
};

bool LoadContextMenuSnapshotCache(ContextMenuSnapshotCache* cache, std::string* error);

bool SaveContextMenuSnapshotCache(
    const ScanResult& snapshot,
    std::uint64_t fingerprint,
    std::string* error);

bool DeleteContextMenuSnapshotCache(std::string* error);

std::uint64_t ComputeContextMenuSnapshotFingerprint(std::string* error);

}  // namespace winbutler::shell
