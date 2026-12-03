#pragma once

#include "inventory.hpp"

#include <functional>
#include <stop_token>

namespace sysinfo {

enum class InstallOperation { create_file, write_file, change_file, delete_file, rename_from, rename_to,
                              create_key, change_key, delete_key, set_value, delete_value };

struct InstallEvent {
    InstallOperation operation;
    Text path;
    std::optional<Text> value;
    DWORD pid;
    ULONGLONG timestamp;
    bool confirmed = true;
};

struct RecordedInstall {
    fs::path log;
    std::vector<InstallEvent> events;
    std::vector<Text> warnings;
    DWORD exit_code = STILL_ACTIVE;
    bool finished_early = false;
};

// finish ends the recording while leaving the installer and its children running.
RecordedInstall record_install_events(const fs::path& executable, View arguments, const fs::path& directory, std::stop_token finish,
                                      const std::function<void(size_t, size_t)>& progress = {});

} // namespace sysinfo
