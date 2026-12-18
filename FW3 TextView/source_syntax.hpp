#pragma once
#include "syntax_profile.hpp"

namespace fw3::text {

inline constexpr auto wrapSettings = L"FW3 TextView\\View";
inline bool word_wrap() { return ui::read_setting(wrapSettings, L"WordWrap", 1) != 0; }
void configure_source_text(HWND view);
class ZoomSave {
public:
    static constexpr UINT_PTR timer = 0x46573A;
    void schedule(HWND owner, const wchar_t* settings, int points);
    void flush(HWND owner);
private:
    const wchar_t* settings_{};
    int points_{};
};
void set_source_wrap(HWND view, bool enabled);

bool set_source_lexer(HWND view, const SyntaxProfile* syntax, const char* name);
void set_source_selection(HWND view, const ui::Context& ui, COLORREF highlight = CLR_INVALID);
void style_source(HWND view, const ui::Context& ui, const SyntaxProfile* profile,
                  std::string_view lexer, COLORREF foreground = CLR_INVALID, COLORREF background = CLR_INVALID);

} // namespace fw3::text
