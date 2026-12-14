#include "source_syntax.hpp"

#include <ILexer.h>
#include <Lexilla.h>
#include <Scintilla.h>
#include <SciLexer.h>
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

void style_source(HWND view, const ui::Context& ui, const SyntaxProfile* profile,
                  std::string_view lexer) {
    const auto send = [view](UINT message, WPARAM wp = 0, LPARAM lp = 0) {
        return SendMessageW(view, message, wp, lp);
    };
    const auto& c = ui.colors();
    const auto text = ui::document_color(ui, ui::SyntaxColor::normal);
    const auto normal = ui::document_font_style(true, false);
    const auto bold = ui::document_font_style(true, true);
    char normalFace[LF_FACESIZE]{}, boldFace[LF_FACESIZE]{};
    WideCharToMultiByte(CP_UTF8, 0, normal.face, -1, normalFace, LF_FACESIZE, nullptr, nullptr);
    WideCharToMultiByte(CP_UTF8, 0, bold.face, -1, boldFace, LF_FACESIZE, nullptr, nullptr);
    const auto setFont = [&](int style, const char* face, LONG weight) {
        send(SCI_STYLESETFONT, style, reinterpret_cast<LPARAM>(face));
        send(SCI_STYLESETWEIGHT, style, weight);
    };
    send(SCI_STYLESETFORE, STYLE_DEFAULT, text);
    send(SCI_STYLESETBACK, STYLE_DEFAULT, c.surface);
    setFont(STYLE_DEFAULT, normalFace, normal.weight);
    send(SCI_STYLESETSIZEFRACTIONAL, STYLE_DEFAULT, ui::metrics::bodyText * 75);
    send(SCI_STYLECLEARALL);
    send(SCI_STYLESETFORE, STYLE_LINENUMBER, c.muted);
    send(SCI_STYLESETBACK, STYLE_LINENUMBER, c.subtle);
    send(SCI_STYLESETFORE, STYLE_BRACELIGHT, c.accent);
    send(SCI_STYLESETBACK, STYLE_BRACELIGHT, c.pressed);
    setFont(STYLE_BRACELIGHT, boldFace, bold.weight);
    send(SCI_STYLESETFORE, STYLE_BRACEBAD, c.error);
    send(SCI_STYLESETBACK, STYLE_BRACEBAD, c.subtle);
    send(SCI_SETELEMENTCOLOUR, SC_ELEMENT_CARET, opaque(text));
    send(SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_BACK, opaque(ui.high_contrast() ? c.accent : c.pressed));
    send(SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_TEXT, opaque(ui.high_contrast() ? c.onAccent : text));
    send(SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_INACTIVE_BACK, opaque(c.subtle));
    const bool cpp = lexer == "cpp" && profile == default_syntax("cpp");
    for (const auto& style : syntax_styles(lexer)) {
        if (style.index == STYLE_LINENUMBER || style.index == STYLE_BRACELIGHT ||
            style.index == STYLE_BRACEBAD || style.index == STYLE_DEFAULT) continue;
        send(SCI_STYLESETFORE, style.index, ui::document_color(ui, cpp ? cpp_color(style) : style.color,
             cpp ? ui::SyntaxPalette::cpp : ui::SyntaxPalette::standard));
        if (!cpp && style.bold) setFont(style.index, boldFace, bold.weight);
        send(SCI_STYLESETITALIC, style.index, style.italic);
    }
}

} // namespace fw3::text
