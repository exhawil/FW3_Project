#pragma once
#include "Fw3Ui.hpp"
#include <span>
#include <string>

namespace docedit {
struct Choice {
    int id;
    std::wstring name;
    std::wstring detail;
};
// Returns -1 on dismissal. The caller retains the backing strings until the modal dialog closes.
int choose_action(HWND owner, fw3::ui::Theme theme, const wchar_t* title,
                  std::span<const Choice> choices, int initial = 0);
}
