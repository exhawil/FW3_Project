#pragma once

#include "inventory.hpp"
#include <stop_token>

namespace sysinfo {

struct BrokenStartShortcut {
    fs::path path;
    Text target;
    bool common;
    ULONGLONG volume, file_id, modified, size;
};

struct StartMenuScan {
    std::vector<BrokenStartShortcut> entries;
    std::vector<Text> warnings;
};

struct StartShortcutBackup {
    fs::path relative_path;
    Text contents;
};

StartMenuScan scan_start_menu(std::stop_token cancellation = {});
CleanupResult clean_start_menu(std::span<const BrokenStartShortcut> selection);
fs::path save_start_menu_backup(std::span<const StartShortcutBackup> entries);

} // namespace sysinfo
