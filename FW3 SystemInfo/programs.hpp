#pragma once

#include "inventory.hpp"
#include <functional>
#include <span>
#include <stop_token>

namespace sysinfo {

enum class ProgramScope { user, machine64, machine32 };

struct Program {
    ProgramScope scope;
    Text key;
    Text name, version, publisher, install_date, location, icon, uninstall;
    std::optional<ULONGLONG> estimated_bytes;
    bool msi = false;
    bool removable = false;
    bool traced = false;
};

struct ProgramList {
    std::vector<Program> entries;
    std::vector<Text> warnings;
};

struct ProgramFile {
    Text path;
    ULONGLONG bytes;
    const wchar_t* source;
    ULONGLONG modified = 0;
};

struct ProgramRegistryKey {
    ProgramScope scope;
    Text subkey;
    Text reference;
};

struct ProgramRegistryProbe {
    HKEY root;
    REGSAM view;
    Text subkey;
    std::optional<Text> value;
    std::optional<Text> expected;
};

struct ProgramRegistry {
    Text path;
    const wchar_t* source;
    std::optional<ProgramRegistryKey> key;
    std::optional<ProgramRegistryProbe> probe;
};

struct ProgramScan {
    Text id, name;
    ULONGLONG bytes = 0, file_count = 0;
    std::vector<ProgramFile> files;
    std::vector<ProgramRegistry> registry;
    std::vector<Text> warnings;
    std::vector<fs::path> named_data_folders;
};

struct ProgramScanSummary {
    Text id, name;
    ULONGLONG bytes = 0, files = 0;
    size_t registry = 0;
    std::vector<Text> warnings;
    Text error;
};

struct ProgramForcePlan {
    Program program;
    ProgramScan scan;
    fs::path exclusive_root;
    std::vector<bool> can_remove_file;
    std::vector<bool> can_remove_registry;
    Text restriction;
    bool leftovers = false;
    std::vector<fs::path> removable_data_folders;
};

struct ProgramForceSelection {
    std::vector<size_t> files;
    std::vector<size_t> registry;
};

struct ProgramForceResult {
    size_t changed = 0;
    std::vector<Text> errors;
};

Text program_id(const Program& program);
bool is_program_id(View id);
Text program_scope(ProgramScope scope);
Text program_registry_path(const Program& program);
ProgramList list_programs(bool include_traces = false);
Program inspect_program(View id);
ProgramScan scan_program(const Program& program, std::stop_token cancellation = {});
ProgramScan scan_program_detailed(const Program& program, std::stop_token cancellation = {});
void scan_programs(std::span<const Program> programs, const std::function<void(ProgramScanSummary)>& report,
                   std::stop_token cancellation = {});
void install_program(HWND owner, const fs::path& installer);
struct InstallTraceResult {
    size_t programs = 0, files = 0, registry = 0;
    fs::path event_log;
    bool finished_early = false;
    std::vector<Text> warnings;
};
InstallTraceResult trace_installation(const fs::path& installer, std::stop_token finish = {},
                                      const std::function<void(size_t, size_t)>& progress = {});
void uninstall_program(HWND owner, const Program& program);
Handle launch_uninstaller(HWND owner, const Program& program);
bool program_unregistered(const Program& program);
ProgramForcePlan plan_program_removal(const Program& program, std::stop_token cancellation = {});
ProgramForcePlan plan_uninstall_review(const Program& program, std::stop_token cancellation = {});
ProgramForcePlan scan_uninstall_leftovers(ProgramForcePlan before, std::stop_token cancellation = {});
ProgramForceSelection all_program_targets(const ProgramForcePlan& plan);
ProgramForceResult force_remove_program(const ProgramForcePlan& plan, const ProgramForceSelection& selection);

} // namespace sysinfo

