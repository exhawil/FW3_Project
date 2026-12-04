#pragma once

#include "inventory.hpp"
#include <stop_token>

namespace sysinfo {

struct TaskCleanupEntry {
    Text name, path, trigger, command, target, evidence;
    Health health = Health::unknown;
    bool enabled = false;
    Snapshot snapshot;
};

struct TaskCleanupScan {
    std::vector<TaskCleanupEntry> entries;
    std::vector<Text> warnings;
};

TaskCleanupScan scan_task_cleanup(std::stop_token cancellation = {});
TaskCleanupEntry inspect_task_cleanup(const Id& id);
Snapshot set_task_cleanup_state(const Id& id, const Snapshot& expected, bool enable);
Text disable_broken_task(const TaskCleanupEntry& entry);
void restore_broken_task(View token);
std::vector<Change> task_cleanup_history(std::vector<Text>& warnings);

} // namespace sysinfo
