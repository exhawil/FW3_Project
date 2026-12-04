#pragma once

#include "inventory.hpp"
#include <stop_token>

namespace sysinfo {

enum class StorageKind { temporary, diagnostics, recycle };

struct StorageItem {
    StorageKind kind;
    Text id, name, location;
    std::optional<ULONGLONG> bytes;
    ULONGLONG date;
};

struct StorageScan {
    std::vector<StorageItem> entries;
    std::vector<Text> warnings;
};

StorageScan scan_storage(std::stop_token cancellation = {});
CleanupResult clean_storage(std::span<const StorageItem> selection);
View storage_kind_name(StorageKind kind);

} // namespace sysinfo
