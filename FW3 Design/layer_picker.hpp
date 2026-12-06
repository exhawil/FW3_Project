#pragma once

#include "design.hpp"
#include "Fw3Ui.hpp"

namespace fw3::design {

struct LayerSelection {
    int primary = -1;
    std::vector<int> additional;
    bool edit = false;
};

std::optional<LayerSelection> pick_layers(HINSTANCE instance, HWND owner, ui::Theme theme, const Document& doc,
                                         int primary, std::span<const int> selected);

} // namespace fw3::design
