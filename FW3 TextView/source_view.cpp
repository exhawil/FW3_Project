#include "source_view.hpp"
#include "source_syntax.hpp"

#include <ILexer.h>
#include <Lexilla.h>
#include <Scintilla.h>
#include <algorithm>
#include <stdexcept>

namespace fw3::text {
namespace {

LRESULT CALLBACK route_shortcuts(HWND window, UINT message, WPARAM wp, LPARAM lp,
                                 UINT_PTR id, DWORD_PTR) noexcept {
    if (message == WM_MOUSEWHEEL && (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL)) return 0;
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, route_shortcuts, id);
    return DefSubclassProc(window, message, wp, lp);
}

constexpr int firstMarker = 8, annotationColors = 4;
static_assert(ui::document_font_quality == ANTIALIASED_QUALITY);


} // namespace

std::string source_utf8(std::wstring_view text) {
    if (text.empty()) return {};
    const auto units = static_cast<int>(text.size());
    const auto length = WideCharToMultiByte(CP_UTF8, 0, text.data(), units, nullptr, 0, nullptr, nullptr);
    if (!length) throw std::runtime_error("Could not convert the document to UTF-8.");
    std::string data(static_cast<size_t>(length), '\0');
    if (!WideCharToMultiByte(CP_UTF8, 0, text.data(), units, data.data(), length, nullptr, nullptr))
        throw std::runtime_error("Could not convert the document to UTF-8.");
    return data;
}

std::vector<std::string> available_lexers() {
    std::vector<std::string> names;
    for (int i = 0; i < GetLexerCount(); ++i) {
        char name[128]{};
        GetLexerName(static_cast<unsigned>(i), name, sizeof(name));
        if (*name && std::string_view(name) != "null") names.emplace_back(name);
    }
    std::sort(names.begin(), names.end());
    return names;
}

bool SourceView::create(HWND parent, HINSTANCE instance) {
    static const bool registered = Scintilla_RegisterClasses(instance) != FALSE;
    if (!registered) return false;
    hwnd_ = CreateWindowExW(0, L"Scintilla", L"원본 문서", WS_CHILD | WS_TABSTOP | WS_CLIPSIBLINGS,
                            0, 0, 0, 0, parent, nullptr, instance, nullptr);
    if (!hwnd_) return false;
    SetWindowSubclass(hwnd_, route_shortcuts, 1, 0);
    send(SCI_SETFONTQUALITY, SC_EFF_QUALITY_ANTIALIASED);
    send(SCI_SETCODEPAGE, SC_CP_UTF8);
    send(SCI_SETREADONLY, TRUE);
    send(SCI_SETUNDOCOLLECTION, FALSE);
    send(SCI_SETIDLESTYLING, SC_IDLESTYLING_TOVISIBLE);
    send(SCI_SETSCROLLWIDTHTRACKING, TRUE);
    send(SCI_SETENDATLASTLINE, TRUE);
    send(SCI_SETTABWIDTH, 4);
    send(SCI_SETWRAPINDENTMODE, SC_WRAPINDENT_SAME);
    send(SCI_SETMARGINLEFT, 0, ui_.px(ui::space::sm));
    send(SCI_SETMARGINS, 2);
    send(SCI_SETMARGINTYPEN, 0, SC_MARGIN_NUMBER);
    send(SCI_SETMARGINTYPEN, 1, SC_MARGIN_SYMBOL);
    send(SCI_SETMARGINMASKN, 1, SC_MASK_FOLDERS);
    send(SCI_SETMARGINSENSITIVEN, 1, TRUE);
    send(SCI_SETAUTOMATICFOLD, SC_AUTOMATICFOLD_SHOW | SC_AUTOMATICFOLD_CLICK | SC_AUTOMATICFOLD_CHANGE);
    send(SCI_MARKERDEFINE, SC_MARKNUM_FOLDER, SC_MARK_BOXPLUS);
    send(SCI_MARKERDEFINE, SC_MARKNUM_FOLDEROPEN, SC_MARK_BOXMINUS);
    send(SCI_MARKERDEFINE, SC_MARKNUM_FOLDERSUB, SC_MARK_VLINE);
    send(SCI_MARKERDEFINE, SC_MARKNUM_FOLDERTAIL, SC_MARK_LCORNER);
    send(SCI_MARKERDEFINE, SC_MARKNUM_FOLDERMIDTAIL, SC_MARK_TCORNER);
    send(SCI_MARKERDEFINE, SC_MARKNUM_FOLDEREND, SC_MARK_BOXPLUSCONNECTED);
    send(SCI_MARKERDEFINE, SC_MARKNUM_FOLDEROPENMID, SC_MARK_BOXMINUSCONNECTED);
    for (int i = 0; i < annotationColors; ++i) {
        const auto indicator = i + firstMarker;
        send(SCI_INDICSETSTYLE, indicator, INDIC_STRAIGHTBOX);
        send(SCI_INDICSETUNDER, indicator, TRUE);
        send(SCI_INDICSETFORE, indicator, ui::annotation_color(i));
        send(SCI_INDICSETALPHA, indicator, 108);
        send(SCI_INDICSETOUTLINEALPHA, indicator, 0);
    }
    for (int id : {12, 13}) {
        send(SCI_INDICSETSTYLE, id, INDIC_STRAIGHTBOX);
        send(SCI_INDICSETUNDER, id, TRUE);
        send(SCI_INDICSETALPHA, id, id == 13 ? 155 : 62);
        send(SCI_INDICSETOUTLINEALPHA, id, id == 13 ? 235 : 0);
    }
    return true;
}

LRESULT SourceView::send(UINT message, WPARAM wp, LPARAM lp) const {
    return SendMessageW(hwnd_, message, wp, lp);
}

void SourceView::set_document(std::string_view utf8, size_t lines) {
    send(WM_SETREDRAW, FALSE);
    send(SCI_SETILEXER);
    send(SCI_SETREADONLY, FALSE);
    send(SCI_CLEARALL);
    if (!utf8.empty()) send(SCI_APPENDTEXT, utf8.size(), reinterpret_cast<LPARAM>(utf8.data()));
    send(SCI_SETREADONLY, TRUE);
    send(SCI_SETSCROLLWIDTH, 1);
    lines_ = lines;
    marked_ = false;
    findFirst_ = findLast_ = 0;
    lexer_.clear();
    profile_ = nullptr;
    send(WM_SETREDRAW, TRUE);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SourceView::set_syntax(const SyntaxProfile* syntax, const char* name) {
    if (profile_ == syntax && lexer_ == name) return;
    profile_ = syntax;
    lexer_ = set_source_lexer(hwnd_, syntax, name) ? name : "";
}

void SourceView::appearance() {
    if (!hwnd_) return;
    send(SCI_SETMARGINLEFT, 0, ui_.px(ui::space::sm));
    colors();
    margins();
    (void)ui::style_scrollbars(ui_, hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SourceView::set_zoom(int points) {
    if (!hwnd_ || zoom_ == points) return;
    zoom_ = points;
    send(SCI_SETZOOM, points);
    margins();
}

void SourceView::margins() {
    const auto digits = std::to_string(lines_).size();
    const std::string sample(digits, '9');
    const auto width = send(SCI_TEXTWIDTH, STYLE_LINENUMBER, reinterpret_cast<LPARAM>(sample.c_str()));
    send(SCI_SETMARGINWIDTHN, 0, width + ui_.px(ui::space::md));
    send(SCI_SETMARGINWIDTHN, 1, lexer_.empty() ? 0 : ui_.px(ui::metrics::commandIcon));
}

void SourceView::colors() {
    for (int id : {12, 13}) send(SCI_INDICSETFORE, id, ui_.colors().accent);
    style_source(hwnd_, ui_, profile_, lexer_);
    const auto& c = ui_.colors();
    send(SCI_SETFOLDMARGINCOLOUR, TRUE, c.subtle);
    send(SCI_SETFOLDMARGINHICOLOUR, TRUE, c.subtle);
    for (int marker = SC_MARKNUM_FOLDEREND; marker <= SC_MARKNUM_FOLDEROPEN; ++marker) {
        send(SCI_MARKERSETFORE, marker, c.subtle);
        send(SCI_MARKERSETBACK, marker, c.muted);
    }
}

size_t SourceView::first_line() const {
    return static_cast<size_t>(send(SCI_DOCLINEFROMVISIBLE, send(SCI_GETFIRSTVISIBLELINE))) + 1;
}

void SourceView::set_wrap(bool enabled) {
    if (!hwnd_ || send(SCI_GETWRAPMODE) == (enabled ? SC_WRAP_WORD : SC_WRAP_NONE)) return;
    const auto line = first_line();
    send(SCI_SETWRAPMODE, enabled ? SC_WRAP_WORD : SC_WRAP_NONE);
    send(SCI_SETHSCROLLBAR, !enabled);
    if (enabled) send(SCI_SETXOFFSET, 0);
    go_to_line(line);
}

void SourceView::go_to_line(size_t line) {
    if (!line) return;
    // Ensuring a visible line would force Scintilla to wrap the whole pending document.
    if (!send(SCI_GETLINEVISIBLE, line - 1)) send(SCI_ENSUREVISIBLE, line - 1);
    const auto visible = send(SCI_VISIBLEFROMDOCLINE, line - 1);
    send(SCI_SETFIRSTVISIBLELINE, visible);
}

void SourceView::focus_line(size_t line) {
    go_to_line(line);
    send(SCI_SETEMPTYSELECTION, send(SCI_POSITIONFROMLINE, line - 1));
}

void SourceView::update_braces() {
    auto position = send(SCI_GETCURRENTPOS);
    const auto is_brace = [&](LRESULT index) {
        if (index < 0) return false;
        const auto ch = send(SCI_GETCHARAT, index);
        return ch > 0 && ch < 128 && std::string_view("()[]{}").find(static_cast<char>(ch)) != std::string_view::npos;
    };
    if (!is_brace(position - 1) && !is_brace(position)) {
        send(SCI_BRACEHIGHLIGHT, static_cast<WPARAM>(-1), -1);
        return;
    }
    if (is_brace(position - 1)) --position;
    const auto match = send(SCI_BRACEMATCH, position);
    if (match < 0) send(SCI_BRACEBADLIGHT, position);
    else send(SCI_BRACEHIGHLIGHT, position, match);
}

std::optional<TextRange> SourceView::selection() const {
    const auto first = send(SCI_GETSELECTIONSTART);
    const auto last = send(SCI_GETSELECTIONEND);
    if (first == last) return {};
    const auto point = [&](LRESULT position) {
        const auto line = send(SCI_LINEFROMPOSITION, position);
        const auto start = send(SCI_POSITIONFROMLINE, line);
        return TextPoint{static_cast<uint32_t>(line), 0,
                         static_cast<uint32_t>(send(SCI_COUNTCODEUNITS, start, position))};
    };
    return TextRange{point(first), point(last)};
}

void SourceView::clear_selection() {
    send(SCI_SETEMPTYSELECTION, send(SCI_GETCURRENTPOS));
}

void SourceView::set_marks(std::span<const Mark> marks) {
    if (!hwnd_ || !lines_) return;
    if (marked_) {
        const auto length = send(SCI_GETLENGTH);
        for (int i = 0; i < annotationColors; ++i) {
            send(SCI_SETINDICATORCURRENT, i + firstMarker);
            send(SCI_INDICATORCLEARRANGE, 0, length);
        }
        marked_ = false;
    }
    const auto position = [&](const TextPoint& point) {
        const auto start = send(SCI_POSITIONFROMLINE, point.row);
        const auto end = send(SCI_GETLINEENDPOSITION, point.row);
        const auto units = send(SCI_COUNTCODEUNITS, start, end);
        return send(SCI_POSITIONRELATIVECODEUNITS, start, std::min<LRESULT>(point.offset, units));
    };
    for (const auto& mark : marks) {
        if (mark.preview || mark.range.first.row >= lines_ || mark.range.last.row >= lines_) continue;
        const auto first = position(mark.range.first);
        const auto last = position(mark.range.last);
        if (first >= last) continue;
        send(SCI_SETINDICATORCURRENT, firstMarker + mark.color);
        send(SCI_INDICATORFILLRANGE, first, last - first);
        marked_ = true;
    }
}

void SourceView::reveal_match(FindMatch hit, size_t length) {
    const auto start = send(SCI_POSITIONFROMLINE, hit.row);
    const auto first = send(SCI_POSITIONRELATIVECODEUNITS, start, hit.offset);
    const auto last = send(SCI_POSITIONRELATIVECODEUNITS, first, length);
    if (!send(SCI_GETLINEVISIBLE, hit.row)) send(SCI_ENSUREVISIBLE, hit.row);
    if (send(SCI_GETWRAPMODE) != SC_WRAP_NONE) {
        const auto target = send(SCI_VISIBLEFROMDOCLINE, hit.row);
        const auto top = send(SCI_GETFIRSTVISIBLELINE);
        const auto bottom = top + send(SCI_LINESONSCREEN);
        if (target >= bottom || static_cast<LRESULT>(hit.row) < send(SCI_DOCLINEFROMVISIBLE, top))
            send(SCI_SETFIRSTVISIBLELINE, target);
        // Scintilla wraps visible lines at paint time. Resolve the target row before scrolling to a column.
        UpdateWindow(hwnd_);
    }
    send(SCI_SCROLLRANGE, first, last);
}

void SourceView::paint_find(const Document* doc, const FindIndex* index, std::optional<FindMatch> active) {
    if (!hwnd_) return;
    if (findLast_ > findFirst_) {
        for (int id : {12, 13}) {
            send(SCI_SETINDICATORCURRENT, id);
            send(SCI_INDICATORCLEARRANGE, findFirst_, findLast_ - findFirst_);
        }
        findFirst_ = findLast_ = 0;
    }
    if (!doc || !index || !index->count()) return;

    RECT area{};
    GetClientRect(hwnd_, &area);
    const auto height = send(SCI_TEXTHEIGHT);
    const auto left = send(SCI_GETMARGINWIDTHN, 0) + send(SCI_GETMARGINWIDTHN, 1) + send(SCI_GETMARGINLEFT);
    if (height <= 0 || left >= area.right) return;
    const auto top = send(SCI_GETFIRSTVISIBLELINE);
    const auto displayRows = (area.bottom + height - 1) / height;
    for (LRESULT i = 0; i < displayRows; ++i) {
        const auto row = send(SCI_DOCLINEFROMVISIBLE, top + i);
        if (row < 0 || static_cast<size_t>(row) >= std::min(lines_, doc->starts.size())) break;
        const auto start = send(SCI_POSITIONFROMLINE, row);
        const auto end = send(SCI_GETLINEENDPOSITION, row);
        const auto y = std::min<LRESULT>(area.bottom - 1, i * height + height / 2);
        const auto first = std::clamp(send(SCI_CHARPOSITIONFROMPOINT, left, y), start, end);
        auto last = std::clamp(send(SCI_CHARPOSITIONFROMPOINT, area.right - 1, y), first, end);
        // Include a character cut off by the right edge. On wrapped rows it may be on the next display row.
        if (last < end) last = std::min(end, send(SCI_POSITIONAFTER, last));
        if (last <= first) continue;
        const auto from = send(SCI_COUNTCODEUNITS, start, first);
        const auto to = from + send(SCI_COUNTCODEUNITS, first, last);
        index->visit(*doc, static_cast<uint32_t>(row), 0, from, to, [&](FindMatch hit) {
            const auto begin = send(SCI_POSITIONRELATIVECODEUNITS, first, static_cast<LRESULT>(hit.offset) - from);
            const auto finish = send(SCI_POSITIONRELATIVECODEUNITS, begin, index->term_size());
            if (!findLast_) findFirst_ = begin;
            else findFirst_ = std::min(findFirst_, begin);
            findLast_ = std::max(findLast_, finish);
            send(SCI_SETINDICATORCURRENT, active == hit ? 13 : 12);
            send(SCI_INDICATORFILLRANGE, begin, finish - begin);
        });
    }
}

} // namespace fw3::text
