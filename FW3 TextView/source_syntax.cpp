#include "source_syntax.hpp"

#include <ILexer.h>
#include <Lexilla.h>
#include <Scintilla.h>
#include <SciLexer.h>
#include <Fw3Markdown.h>
#include <string>

namespace fw3::text {
namespace {

COLORREF opaque(COLORREF color) { return color | 0xff000000; }

ui::SyntaxColor cpp_color(const StyleSpec& style) noexcept {
    using Color = ui::SyntaxColor;
    // Lexilla adds this bit to styles inside an inactive preprocessor branch.
    constexpr unsigned inactive = 64;
    if (style.index & inactive) return Color::comment;
    switch (style.index) {
    case SCE_C_IDENTIFIER: return Color::normal;
    case SCE_C_WORD2: return Color::type;
    case SCE_C_GLOBALCLASS: return Color::identifier;
    case SCE_C_ESCAPESEQUENCE: return Color::number;
    case SCE_C_STRINGEOL: return Color::error;
    default: return style.color;
    }
}

} // namespace

static LRESULT CALLBACK source_scroll(HWND view,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR) {
    if ((msg==WM_VSCROLL || msg==WM_HSCROLL) && LOWORD(wp)==SB_THUMBTRACK && !lp) {
        const int axis=msg==WM_VSCROLL ? SB_VERT : SB_HORZ;
        SCROLLINFO info{sizeof(info),SIF_TRACKPOS};
        if (GetScrollInfo(view,axis,&info))
            return SendMessageW(view,axis==SB_VERT ? SCI_SETFIRSTVISIBLELINE : SCI_SETXOFFSET,
                                ui::scroll_track_position(view,axis,info),0);
    }
    if (msg==WM_NCDESTROY) RemoveWindowSubclass(view,source_scroll,id);
    return DefSubclassProc(view,msg,wp,lp);
}

void configure_source_text(HWND view) {
    SetWindowSubclass(view,source_scroll,0,0);
    // DirectWrite measures and draws fallback glyphs at the current zoom, including Hangul.
    SendMessageW(view, SCI_SETTECHNOLOGY, SC_TECHNOLOGY_DIRECTWRITEDC, 0);
    SendMessageW(view, SCI_SETLAYOUTCACHE, SC_CACHE_PAGE, 0);
    SendMessageW(view, SCI_SETCODEPAGE, SC_CP_UTF8, 0);
    SendMessageW(view, SCI_SETFONTQUALITY, SC_EFF_QUALITY_ANTIALIASED, 0);
}

void ZoomSave::schedule(HWND owner, const wchar_t* settings, int points) {
    settings_ = settings;
    points_ = points;
    if (!SetTimer(owner, timer, 300, nullptr)) flush(owner);
}

void ZoomSave::flush(HWND owner) {
    if (!settings_) return;
    KillTimer(owner, timer);
    (void)ui::write_setting(settings_, L"TextPoints", points_);
    settings_ = nullptr;
}

void set_source_wrap(HWND view, bool enabled) {
    const auto mode = enabled ? SC_WRAP_WORD : SC_WRAP_NONE;
    if (!view || SendMessageW(view, SCI_GETWRAPMODE, 0, 0) == mode) return;
    const auto first = SendMessageW(view, SCI_GETFIRSTVISIBLELINE, 0, 0);
    const auto line = SendMessageW(view, SCI_DOCLINEFROMVISIBLE, first, 0);
    SendMessageW(view, SCI_SETWRAPINDENTMODE, SC_WRAPINDENT_SAME, 0);
    SendMessageW(view, SCI_SETWRAPMODE, mode, 0);
    SendMessageW(view, SCI_SETHSCROLLBAR, !enabled, 0);
    if (enabled) SendMessageW(view, SCI_SETXOFFSET, 0, 0);
    const auto top = SendMessageW(view, SCI_VISIBLEFROMDOCLINE, line, 0);
    SendMessageW(view, SCI_SETFIRSTVISIBLELINE, top, 0);
}

bool set_source_lexer(HWND view, const SyntaxProfile* syntax, const char* name) {
    const auto send = [view](UINT message, WPARAM wp = 0, LPARAM lp = 0) {
        return SendMessageW(view, message, wp, lp);
    };
    send(SCI_CLEARDOCUMENTSTYLE);
    auto* lexer = *name ? CreateLexer(name) : nullptr;
    if (lexer) {
        lexer->PropertySet("fold", "1");
        lexer->PropertySet("fold.comment", "1");
        lexer->PropertySet("fold.compact", "0");
        if (std::string_view(name) == "hypertext" || std::string_view(name) == "xml") lexer->PropertySet("fold.html", "1");
        if (syntax) {
            for (size_t i = 0; i < syntax->keywords.size(); ++i)
                if (syntax->keywords[i]) lexer->WordListSet(static_cast<int>(i), syntax->keywords[i]);
            std::string_view options(syntax->properties);
            while (!options.empty()) {
                const auto end = options.find('\n');
                const auto line = options.substr(0, end);
                const auto separator = line.find('=');
                if (separator != line.npos) {
                    const std::string key(line.substr(0, separator));
                    const std::string value(line.substr(separator + 1));
                    lexer->PropertySet(key.c_str(), value.c_str());
                }
                if (end == options.npos) break;
                options.remove_prefix(end + 1);
            }
        }
    }
    send(SCI_SETILEXER, 0, reinterpret_cast<LPARAM>(lexer));
    // Clearing the old styles also advances Scintilla's styling position to EOF.
    // Restart styling so the new lexer runs as the occupied lines are painted.
    if (lexer) send(SCI_STARTSTYLING, 0);
    return lexer != nullptr;
}

void set_source_selection(HWND view, const ui::Context& ui, COLORREF highlight) {
    const auto& c = ui.colors();
    const bool search = highlight != CLR_INVALID;
    const auto back = ui.high_contrast() ? c.accent : search ? highlight : c.pressed;
    const int brightness = 299 * GetRValue(back) + 587 * GetGValue(back) + 114 * GetBValue(back);
    const auto fore = ui.high_contrast() ? c.onAccent :
        search ? (brightness >= 128000 ? RGB(0,0,0) : RGB(255,255,255)) :
        ui::document_color(ui, ui::SyntaxColor::normal);
    SendMessageW(view, SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_BACK, opaque(back));
    SendMessageW(view, SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_TEXT, opaque(fore));
    SendMessageW(view, SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_INACTIVE_BACK, opaque(search ? back : c.subtle));
    SendMessageW(view, search ? SCI_SETELEMENTCOLOUR : SCI_RESETELEMENTCOLOUR,
                 SC_ELEMENT_SELECTION_INACTIVE_TEXT, opaque(fore));
}

void style_source(HWND view, const ui::Context& ui, const SyntaxProfile* profile,
                  std::string_view lexer, COLORREF foreground, COLORREF background) {
    const auto send = [view](UINT message, WPARAM wp = 0, LPARAM lp = 0) {
        return SendMessageW(view, message, wp, lp);
    };
    const auto& c = ui.colors();
    send(SCI_SETMARGINRIGHT, 0, ui.high_contrast() ? 0 : ui.px(ui::metrics::verticalScrollbarWidth));
    const bool customText = foreground != CLR_INVALID && !ui.high_contrast();
    const auto text = customText ? foreground : ui::document_color(ui, ui::SyntaxColor::normal);
    const auto paper = background != CLR_INVALID && !ui.high_contrast() ? background : c.surface;
    const auto normal = ui::document_font_style(true, false);
    const auto bold = ui::document_font_style(true, true);
    char normalFace[LF_FACESIZE]{}, boldFace[LF_FACESIZE]{};
    // DirectWrite takes the family name and weight separately. The GDI semilight
    // face name can resolve to a proportional fallback and break tab alignment.
    const auto family = send(SCI_GETTECHNOLOGY) == SC_TECHNOLOGY_DEFAULT ? normal.face : bold.face;
    WideCharToMultiByte(CP_UTF8, 0, family, -1, normalFace, LF_FACESIZE, nullptr, nullptr);
    WideCharToMultiByte(CP_UTF8, 0, bold.face, -1, boldFace, LF_FACESIZE, nullptr, nullptr);
    const auto setFont = [&](int style, const char* face, LONG weight) {
        send(SCI_STYLESETFONT, style, reinterpret_cast<LPARAM>(face));
        send(SCI_STYLESETWEIGHT, style, weight);
    };
    send(SCI_STYLESETFORE, STYLE_DEFAULT, text);
    send(SCI_STYLESETBACK, STYLE_DEFAULT, paper);
    setFont(STYLE_DEFAULT, normalFace, normal.weight);
    send(SCI_STYLESETSIZEFRACTIONAL, STYLE_DEFAULT, ui::metrics::bodyText * 75);
    // Verify the actual face at each size before using fixed advances for
    // printable ASCII. Fallback fonts and non-ASCII text still use shaping.
    send(SCI_STYLESETCHECKMONOSPACED, STYLE_DEFAULT, send(SCI_GETTECHNOLOGY) == SC_TECHNOLOGY_DIRECTWRITEDC);
    send(SCI_STYLECLEARALL);
    send(SCI_STYLESETFORE, STYLE_LINENUMBER, c.muted);
    send(SCI_STYLESETBACK, STYLE_LINENUMBER, c.subtle);
    send(SCI_STYLESETFORE, STYLE_BRACELIGHT, c.accent);
    send(SCI_STYLESETBACK, STYLE_BRACELIGHT, c.pressed);
    setFont(STYLE_BRACELIGHT, boldFace, bold.weight);
    send(SCI_STYLESETFORE, STYLE_BRACEBAD, c.error);
    send(SCI_STYLESETBACK, STYLE_BRACEBAD, c.subtle);
    send(SCI_SETELEMENTCOLOUR, SC_ELEMENT_CARET, opaque(text));
    set_source_selection(view, ui);
    const bool cpp = lexer == "cpp" && profile == default_syntax("cpp");
    for (const auto& style : syntax_styles(lexer)) {
        if (style.index == STYLE_LINENUMBER || style.index == STYLE_BRACELIGHT ||
            style.index == STYLE_BRACEBAD || style.index == STYLE_DEFAULT) continue;
        const auto role = cpp ? cpp_color(style) : style.color;
        if (role != ui::SyntaxColor::normal || !customText)
            send(SCI_STYLESETFORE, style.index, ui::document_color(ui, role,
                 cpp ? ui::SyntaxPalette::cpp : ui::SyntaxPalette::standard));
        if (!cpp && style.bold) setFont(style.index, boldFace, bold.weight);
        send(SCI_STYLESETITALIC, style.index, style.italic);
    }
    if (lexer == "markdown" && !send(SCI_GETREADONLY)) {
        for (const int marker : {SCE_MARKDOWN_HEADER1, SCE_MARKDOWN_HEADER2, SCE_MARKDOWN_HEADER3,
                 SCE_MARKDOWN_HEADER4, SCE_MARKDOWN_HEADER5, SCE_MARKDOWN_HEADER6, SCE_MARKDOWN_ULIST_ITEM,
                 SCE_MARKDOWN_OLIST_ITEM, SCE_MARKDOWN_BLOCKQUOTE, SCE_MARKDOWN_HRULE,
                 SCE_MARKDOWN_FRONT_MARK, SCE_MARKDOWN_DELIMITER}) {
            send(SCI_STYLESETFORE, marker, ui.high_contrast() ? c.onAccent : c.accent);
            send(SCI_STYLESETBACK, marker, ui.high_contrast() ? c.accent : c.pressed);
        }
    }
}

} // namespace fw3::text
