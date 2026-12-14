#pragma once
#include "syntax_profile.hpp"

namespace fw3::text {

inline constexpr auto wrapSettings = L"FW3 TextView\\View";
inline bool word_wrap() { return ui::read_setting(wrapSettings, L"WordWrap", 1) != 0; }
void set_source_wrap(HWND view, bool enabled);

bool set_source_lexer(HWND view, const SyntaxProfile* syntax, const char* name);
void style_source(HWND view, const ui::Context& ui, const SyntaxProfile* profile,
                  std::string_view lexer);

} // namespace fw3::text
