#pragma once

#include "Fw3Ui.hpp"
#include "programs.hpp"

namespace sysinfo {

HRESULT choose_installer(HWND owner, fs::path& path);
Text display_bytes(std::optional<ULONGLONG> bytes);
void show_program_links(HWND owner, fw3::ui::Theme theme, const ProgramScan& scan);
void show_association_cleanup(HWND owner, fw3::ui::Theme theme);
void show_app_paths_cleanup(HWND owner, fw3::ui::Theme theme);
void show_shell_extension_diagnostics(HWND owner, fw3::ui::Theme theme);
void show_task_cleanup(HWND owner, fw3::ui::Theme theme);
void show_file_audit(HWND owner, fw3::ui::Theme theme, Text path);
void show_startup_file_audit(HWND owner, fw3::ui::Theme theme, std::vector<Entry> entries);
void reveal_startup_target(HWND owner, const Text& path);
void show_startup_registration(HWND owner, fw3::ui::Theme theme, const Id& id);
void show_startup_audit(HWND owner, fw3::ui::Theme theme, bool capture);
void show_service_links(HWND owner, fw3::ui::Theme theme, Id service);
void show_start_menu_cleanup(HWND owner, fw3::ui::Theme theme);
void show_residue_cleanup(HWND owner, fw3::ui::Theme theme);
void show_storage_cleanup(HWND owner, fw3::ui::Theme theme);
void show_disk_benchmark(HWND owner, fw3::ui::Theme theme);
std::optional<ProgramForceSelection> show_program_removal(HWND owner, fw3::ui::Theme theme,
                                                         const ProgramForcePlan& plan);

} // namespace sysinfo

