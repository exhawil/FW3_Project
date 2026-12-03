#pragma once

#include "Fw3Ui.hpp"
#include "programs.hpp"

namespace sysinfo {

HRESULT choose_installer(HWND owner, fs::path& path);
Text display_bytes(std::optional<ULONGLONG> bytes);
void show_program_links(HWND owner, fw3::ui::Theme theme, const ProgramScan& scan);
std::optional<ProgramForceSelection> show_program_removal(HWND owner, fw3::ui::Theme theme,
                                                         const ProgramForcePlan& plan);

} // namespace sysinfo

