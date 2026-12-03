#pragma once

#include "Fw3Ui.hpp"
#include <optional>
#include <string>

namespace docedit {

struct ExtensionChoice {
    std::wstring extension;
    bool mail = false;
};

std::optional<ExtensionChoice> choose_extension(HWND owner, HWND button, const fw3::ui::Context& ui,
                                                std::wstring_view current);
void remember_extension(std::wstring_view extension);

} // namespace docedit
