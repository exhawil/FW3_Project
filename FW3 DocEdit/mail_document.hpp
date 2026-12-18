#pragma once
#include "docedit.hpp"

#include <optional>

namespace fw3::ui { class Context; }
namespace docedit {
DWORD color_argb(COLORREF color);
std::optional<COLORREF> choose_document_color(HWND owner, HWND anchor, const fw3::ui::Context& theme,
    std::optional<COLORREF> selection, COLORREF fallback, const wchar_t* title, const wchar_t* automatic);
int run_mail_document(HINSTANCE instance, std::span<wchar_t*> arguments, int show);
void new_mail_document();
}
