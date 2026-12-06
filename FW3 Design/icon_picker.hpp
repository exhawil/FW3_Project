#pragma once

#include "Fw3Ui.hpp"

namespace fw3::design {

std::optional<ui::ToolIcon> pick_icon(HINSTANCE instance, HWND owner, ui::Theme theme,
                                      ui::ToolIcon initial = ui::ToolIcon::none);

} // namespace fw3::design
