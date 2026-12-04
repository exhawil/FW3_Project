#pragma once

#include "programs.hpp"

namespace sysinfo {

enum class ShellExtensionState { missing_dll, no_native_server, unresolved, present };

struct ShellExtension {
    ProgramScope scope;
    Text file_class, handler, clsid, registry_path, server_registry_path, server_value, dll;
    ShellExtensionState state = ShellExtensionState::unresolved;
};

struct ShellExtensionScan {
    std::vector<ShellExtension> entries;
    std::vector<Text> warnings;
};

ShellExtensionScan scan_shell_extensions(std::stop_token cancellation = {});
View shell_extension_state(ShellExtensionState state);

} // namespace sysinfo
