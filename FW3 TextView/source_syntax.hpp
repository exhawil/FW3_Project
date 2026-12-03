#pragma once
#include "syntax_profile.hpp"

namespace fw3::text {

bool set_source_lexer(HWND view, const SyntaxProfile* syntax, const char* name);
void style_source(HWND view, const ui::Context& ui, const SyntaxProfile* profile,
                  std::string_view lexer);

} // namespace fw3::text
