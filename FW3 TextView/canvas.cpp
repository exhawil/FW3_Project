#include "canvas.hpp"
#include "markdown_clipboard.hpp"
#include "Fw3DocumentUi.hpp"

#include <windowsx.h>
#include <uxtheme.h>
#include <algorithm>
#include <climits>
#include <cstring>

namespace fw3::text {
namespace {

constexpr wchar_t canvasClass[] = L"FW3TextView.Document";
constexpr int maxScroll = INT_MAX / 4;
constexpr COLORREF noSelection = CLR_INVALID;

int extent(size_t length, int unit) {
    return static_cast<int>(std::min(length, static_cast<size_t>(maxScroll / unit))) * unit;
}

COLORREF color(const ui::Context& ui, unsigned ink, COLORREF selection) {
    if (selection != noSelection) return selection;
    const auto& palette = ui.colors();
    if (ink & error) return palette.error;
    if (ink & positive) return palette.positive;
    if (ink & accent) return palette.accent;
    if (ink & muted) return palette.muted;
    return ui::document_color(ui, ui::SyntaxColor::normal);
}

} // namespace

Canvas::~Canvas() { clear_fonts(); }

void Canvas::clear_fonts() {
    for (auto& font : fonts_) {
        if (font) DeleteObject(font);
        font = nullptr;
    }
}

bool Canvas::create(HWND parent, HINSTANCE instance) {
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = procedure;
    wc.lpszClassName = canvasClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    hwnd_ = CreateWindowExW(0, canvasClass, L"문서", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_HSCROLL | WS_VSCROLL,
                             0, 0, 0, 0, parent, nullptr, instance, this);
    return hwnd_ != nullptr;
}

void Canvas::appearance(int bodySize) {
    bodySize_ = bodySize;
    update_font_metrics();
    (void)ui::style_scrollbars(ui_, hwnd_);
    update();
}

void Canvas::set_text_size(int bodySize) {
    if (bodySize_ == bodySize) return;
    bodySize_ = bodySize;
    update_font_metrics();
    update();
}

void Canvas::set_wrap(bool enabled) {
    if (wrap_ == enabled) return;
    cancel_scroll();
    wrap_ = enabled;
    topPart_ = left_ = 0;
    wrappedRows_.clear();
    hitRows_.clear();
    update();
}

void Canvas::set_colors(COLORREF foreground, COLORREF background, COLORREF highlight) {
    foreground_ = foreground;
    background_ = background;
    highlight_ = highlight;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::set_spacing(unsigned percent, unsigned tab, bool separators) {
    if (linePercent_ == percent && tabWidth_ == tab && separators_ == separators) return;
    linePercent_ = percent;
    tabWidth_ = tab;
    separators_ = separators;
    update_font_metrics();
    update();
}

void Canvas::update_font_metrics() {
    cancel_scroll();
    clear_fonts();
    wrappedRows_.clear();
    hitRows_.clear();
    topPart_ = 0;
    HDC dc = GetDC(hwnd_);
    const auto old = SelectObject(dc, font(mono, 0));
    SIZE measured{};
    GetTextExtentPoint32W(dc, L"0", 1, &measured);
    SelectObject(dc, old);
    ReleaseDC(hwnd_, dc);
    monoWidth_ = static_cast<int>(measured.cx);
    charWidth_ = std::max(ui_.px(5), monoWidth_);
    unit_ = std::max(charWidth_, ui_.px(MulDiv(8, bodySize_, ui::metrics::bodyText)));
    lineHeight_ = std::max(1, ui_.px(MulDiv(ui::metrics::detailsRow * linePercent_, bodySize_, 100 * ui::metrics::bodyText)));
}

void Canvas::display(const Document* doc, bool preview, size_t sourceLine) {
    cancel_scroll();
    wheel_ = 0;
    const auto line = sourceLine ? sourceLine : doc && doc == doc_ ? first_line() : 0;
    if (doc != doc_) {
        asciiPrefixes_.clear();
        folded_.clear();
        visibleRows_.clear();
    }
    wrappedRows_.clear();
    hitRows_.clear();
    doc_ = doc;
    preview_ = preview;
    top_ = left_ = topPart_ = 0;
    if (line) {
        if (!preview) top_ = static_cast<int>(line - 1);
        else {
            const auto& rows = doc_->preview.rows;
            const auto pos = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.line >= line; });
            if (!rows.empty()) {
                const auto index = pos == rows.end() ? rows.size() - 1 : static_cast<size_t>(pos - rows.begin());
                if (visibleRows_.empty()) top_ = static_cast<int>(index);
                else {
                    const auto entry = std::upper_bound(visibleRows_.begin(), visibleRows_.end(), index);
                    top_ = static_cast<int>(entry - visibleRows_.begin()) - 1;
                }
            }
        }
    }
    anchor_ = selected_ = -1;
    textAnchor_.reset();
    textEnd_.reset();
    fragments_.clear();
    update();
}

size_t Canvas::first_line() const {
    return line_number(static_cast<size_t>(top_));
}

int Canvas::rows() const {
    if (!doc_) return 0;
    return static_cast<int>(std::min(preview_ ? (visibleRows_.empty() ? doc_->preview.rows.size() : visibleRows_.size())
                                               : doc_->starts.size(),
                                     static_cast<size_t>(INT_MAX - 1)));
}

size_t Canvas::line_number(size_t row) const {
    if (!doc_ || (preview_ && row >= doc_->preview.rows.size())) return 0;
    return preview_ ? doc_->preview.rows[preview_index(row)].line : row + 1;
}

int Canvas::page() const {
    RECT area{};
    GetClientRect(hwnd_, &area);
    return std::max(1L, area.bottom / std::max(1, lineHeight_));
}

void Canvas::fit_wrapped_columns() {
    wrappedColumns_.clear();
    if (!wrap_ || !preview_ || !doc_ || doc_->preview.columnWidths.empty()) return;

    const auto minimum = ui_.px(72);
    const auto padding = ui_.px(24);
    const auto available = std::max(0, wrapWidth_ - gutter_ - padding);
    const auto& widths = doc_->preview.columnWidths;
    wrappedColumns_.reserve(widths.size());
    if (widths.size() * uint64_t(minimum) >= uint64_t(available)) {
        wrappedColumns_.assign(widths.size(), minimum);
        return;
    }

    int64_t natural = 0;
    for (const auto width : widths) {
        const auto preferred = std::max(minimum, extent(width, unit_) + padding);
        wrappedColumns_.push_back(preferred);
        natural += preferred;
    }
    if (natural <= available) return;

    // Keep compact columns at their preferred width and share the remaining
    // space among the columns that would otherwise extend past the viewport.
    const auto total_at = [&](int cap) {
        int64_t total = 0;
        for (const auto width : wrappedColumns_) total += std::min(width, cap);
        return total;
    };
    int low = minimum, high = available;
    while (low < high) {
        const auto cap = low + (high - low + 1) / 2;
        if (total_at(cap) <= available) low = cap;
        else high = cap - 1;
    }
    auto remainder = available - total_at(low);
    for (auto& width : wrappedColumns_) {
        if (width <= low) continue;
        width = low;
        if (remainder > 0) { ++width; --remainder; }
    }
}

int Canvas::cell_width(size_t index) const {
    if (index < wrappedColumns_.size()) return wrappedColumns_[index];
    const auto& widths = doc_->preview.columnWidths;
    auto width = extent(index < widths.size() ? widths[index] : 0, unit_) + ui_.px(24);
    if (wrap_) {
        const auto available = std::max(1, wrapWidth_ - gutter_ - ui_.px(24));
        const auto columns = static_cast<int>(std::clamp<size_t>(widths.size(), 1, 3));
        width = std::min(width, available / columns);
    }
    return std::max(ui_.px(72), width);
}

int Canvas::content_width(HDC dc, const std::vector<Run>& runs, unsigned ink, int limit) {
    int width = 0;
    for (const auto& run : runs) {
        SelectObject(dc, font(run.ink | ink, 0));
        std::wstring_view text(run.text);
        while (!text.empty() && width < limit) {
            const auto count = std::min<size_t>(text.size(), 1024);
            const auto tab = text.substr(0, count).find(L'\t');
            const auto length = tab == text.npos ? count : tab;
            SIZE measured{};
            if (length) GetTextExtentPoint32W(dc, text.data(), static_cast<int>(length), &measured);
            width += measured.cx;
            text.remove_prefix(length);
            if (!text.empty() && text.front() == L'\t') {
                const auto tabWidth = charWidth_ * static_cast<int>(tabWidth_);
                width += tabWidth - width % tabWidth;
                text.remove_prefix(1);
            }
        }
    }
    return width;
}

void Canvas::update() {
    if (!hwnd_ || !lineHeight_ || updating_) return;
    gutter_ = ui_.px(24) + static_cast<int>(std::to_wstring(doc_ ? doc_->starts.size() : 1).size()) * unit_;
    updating_ = true;
    struct UpdateGuard {
        bool& updating;
        ~UpdateGuard() { updating = false; }
    } guard{updating_};
    RECT area{};
    GetClientRect(hwnd_, &area);
    const auto scrollInfo = [&](int bar, int length, int visible, int& position) {
        SCROLLINFO si{sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS, 0, std::max(0, length - 1),
                      static_cast<UINT>(std::max(1, visible)), position, 0};
        position = SetScrollInfo(hwnd_, bar, &si, TRUE);
    };
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (wrap_ && wrapWidth_ != area.right) {
            wrapWidth_ = area.right;
            wrappedRows_.clear();
            hitRows_.clear();
        }
        fit_wrapped_columns();
        int width = 0;
        if (doc_) {
            if (!wrap_) width = extent(preview_ ? doc_->preview.widest : doc_->widest, unit_) + ui_.px(24);
            if (preview_ && !doc_->preview.columnWidths.empty()) {
                int tableWidth = ui_.px(24);
                for (size_t i = 0; i < doc_->preview.columnWidths.size() && tableWidth < maxScroll; ++i)
                    tableWidth += cell_width(i);
                width = std::max(width, tableWidth);
            }
        }
        scrollInfo(SB_HORZ, width, static_cast<int>(area.right) - gutter_, left_);
        const int count = rows();
        const int visible = page();
        int visual = 0;
        if (wrap_ && count > 0 && count <= visible) {
            const auto dc = GetDC(hwnd_);
            if (dc) {
                const auto saved = SaveDC(dc);
                try {
                    for (int row = 0; row < count && visual <= visible; ++row)
                        visual += wrapped_row(dc, row).height;
                } catch (...) {
                    RestoreDC(dc, saved);
                    ReleaseDC(hwnd_, dc);
                    throw;
                }
                RestoreDC(dc, saved);
                ReleaseDC(hwnd_, dc);
            }
        }
        if (wrap_ && count == 1) scrollInfo(SB_VERT, visual, visible, topPart_);
        else {
            const int verticalPage = wrap_ && (count > visible || visual > visible) ? 1 : visible;
            scrollInfo(SB_VERT, count, verticalPage, top_);
            if (wrap_ && verticalPage == visible) topPart_ = 0;
        }
        RECT measured{};
        GetClientRect(hwnd_, &measured);
        if (measured.right == area.right && measured.bottom == area.bottom) break;
        area = measured;
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

HFONT Canvas::font(unsigned ink, unsigned heading) {
    const auto style = ink & (bold | italic | strike | mono);
    if (!style && !heading && bodySize_ == ui::metrics::bodyText) return ui_.font();
    auto& result = fonts_[std::min(heading, 6u) * 16 + style];
    if (!result) result = ui::create_document_font(ui_, style & mono, style & bold, style & italic, style & strike,
                                                   heading, bodySize_);
    return result ? result : ui_.font();
}

int Canvas::draw_run(HDC dc, std::wstring_view text, unsigned ink, unsigned heading, int x, int y,
                     int right, COLORREF selection, int origin, std::optional<TextPoint> point) {
    const auto face = font(ink, heading);
    SelectObject(dc, face);
    const auto foreground = foreground_ != CLR_INVALID && selection == noSelection && !ui_.high_contrast() &&
        !(ink & (accent | muted | positive | error)) ? foreground_ : color(ui_, ink, selection);
    SetTextColor(dc, foreground);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    const int baseline = y + std::max(0, (lineHeight_ - static_cast<int>(metrics.tmHeight)) / 2);
    while (!text.empty() && x < right) {
        auto count = std::min<size_t>(text.size(), 1024);
        if (count < text.size() && text[count - 1] >= 0xd800 && text[count - 1] <= 0xdbff) --count;
        const auto tab = text.substr(0, count).find(L'\t');
        if (tab != text.npos) count = tab;
        if (count) {
            const auto part = text.substr(0, count);
            std::wstring visible;
            const wchar_t* glyphs = part.data();
            if (std::any_of(part.begin(), part.end(), [](wchar_t c) { return c < 32; })) {
                visible.assign(part);
                for (auto& c : visible) if (c < 32) c = c == L'\n' ? L'↵' : static_cast<wchar_t>(0x2400 + c);
                glyphs = visible.data();
            }
            SIZE measured{};
            GetTextExtentPoint32W(dc, glyphs, static_cast<int>(count), &measured);
            if (x + measured.cx > gutter_) {
                if (point) annotate_fragment(dc, {*point, part, face, x, y, measured.cx, right}, glyphs,
                                             baseline, metrics.tmHeight, right, foreground);
                else TextOutW(dc, x, baseline, glyphs, static_cast<int>(count));
                if (ink & underline) {
                    const int top = baseline + metrics.tmAscent + ui_.px(1);
                    ui::fill(dc, {x, top, x + measured.cx, top + ui_.px(1)}, foreground);
                }
            }
            x += measured.cx;
            text.remove_prefix(count);
            if (point) point->offset += static_cast<uint32_t>(count);
        }
        if (!text.empty() && text.front() == L'\t') {
            const auto tabWidth = charWidth_ * static_cast<int>(tabWidth_);
            const auto advance = tabWidth - (x - origin) % tabWidth;
            if (point && x + advance > gutter_ && x < right)
                annotate_fragment(dc, {*point, text.substr(0, 1), face, x, y, advance, right}, nullptr,
                                  baseline, metrics.tmHeight, right, foreground);
            x += advance;
            text.remove_prefix(1);
            if (point) ++point->offset;
        }
    }
    return x;
}

COLORREF Canvas::draw_row_base(HDC dc, RECT area, size_t index, bool showNumber) {
    const auto& c = ui_.colors();
    const auto label = line_number(index);
    const int y = area.top;
    const bool selected = selected_ >= 0 && static_cast<int>(index) >= std::min(anchor_, selected_) &&
                          static_cast<int>(index) <= std::max(anchor_, selected_);
    const auto selection = selected ? (ui_.high_contrast() ? c.onAccent : c.text) : noSelection;
    if (selected) ui::fill(dc, area, ui_.high_contrast() ? c.accent : c.pressed);
    if (preview_ && doc_ && doc_->format == Format::markdown) {
        const auto& row = doc_->preview.rows[preview_index(index)];
        const auto x = gutter_ + ui_.px(6) - left_;
        if (!selected && row.codeBlock) ui::fill(dc, {x, y, area.right - ui_.px(6), area.bottom}, c.subtle);
        if (row.quoted) ui::fill(dc, {x, y, x + ui_.px(3), area.bottom}, c.accent);
    }
    if (label && showNumber) {
        const auto number = std::to_wstring(label);
        const bool foldable = preview_ && doc_->preview.rows[preview_index(index)].foldEnd;
        RECT numberArea{0, y, gutter_ - ui_.px(preview_ && doc_->format == Format::json ? 18 : 8), area.bottom};
        SelectObject(dc, font(normal, 0));
        SetTextColor(dc, selected ? selection : c.muted);
        DrawTextW(dc, number.c_str(), static_cast<int>(number.size()), &numberArea,
                  DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (foldable) {
            RECT marker{gutter_ - ui_.px(16), y, gutter_, area.bottom};
            const wchar_t* icon = folded_.contains(preview_index(index)) ? L"▸" : L"▾";
            DrawTextW(dc, icon, 1, &marker, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
    }
    return selection;
}

void Canvas::draw_row(HDC dc, RECT area, size_t index) {
    const auto& c = ui_.colors();
    const auto y = area.top;
    const auto selection = draw_row_base(dc, area, index, true);
    if (separators_ && preview_ && !doc_->preview.rows[preview_index(index)].tabular)
        ui::fill(dc, {gutter_, area.bottom - ui_.px(1), area.right, area.bottom}, c.line);
    const bool selected = selection != noSelection;
    const auto saved = SaveDC(dc);
    IntersectClipRect(dc, gutter_, y, area.right, area.bottom);
    int x = gutter_ + ui_.px(12) - left_;
    const int origin = x;
    if (!preview_) {
        auto line = doc_->line(index);
        const auto original = line;
        // Printable ASCII in the fixed-width source font can start at the first visible column.
        if (doc_->format == Format::plain && monoWidth_ > 0 && gutter_ - x > monoWidth_ * 1024 &&
            line.size() > 1024) {
            const auto [entry, inserted] = asciiPrefixes_.try_emplace(index, 0);
            if (inserted) {
                const auto end = std::find_if(line.begin(), line.end(),
                    [](wchar_t ch) { return ch < L' ' || ch > L'~'; });
                entry->second = static_cast<size_t>(end - line.begin());
            }
            const auto skip = std::min(entry->second, static_cast<size_t>((gutter_ - x) / monoWidth_));
            x += static_cast<int>(skip) * monoWidth_;
            line.remove_prefix(skip);
        }
        // Only lex and measure up to the visible prefix. Scroll positions remain in pixels.
        const auto limit = (static_cast<size_t>(std::max(0L, area.right - x)) + ui_.px(24)) /
                           std::max(1, charWidth_ / 2) + 128;
        const auto visible = line.substr(0, limit);
        size_t offset = 0;
        const auto at = [&](size_t position) {
            return TextPoint{static_cast<uint32_t>(index), 0,
                static_cast<uint32_t>((line.data() - original.data()) + position)};
        };
        for (const auto& range : syntax(doc_->format, doc_->extension, visible)) {
            x = draw_run(dc, visible.substr(offset, range.first - offset), mono, 0, x, y, area.right, selection, origin, at(offset));
            x = draw_run(dc, visible.substr(range.first, range.length), mono | range.ink, 0, x, y, area.right, selection, origin, at(range.first));
            offset = range.first + range.length;
            if (x >= area.right) break;
        }
        draw_run(dc, visible.substr(offset), mono, 0, x, y, area.right, selection, origin, at(offset));
    } else {
        const auto logical = preview_index(index);
        const auto& row = doc_->preview.rows[logical];
        if (row.rule) {
            ui::fill(dc, {x, y + lineHeight_ / 2, area.right - ui_.px(12), y + lineHeight_ / 2 + ui_.px(1)}, c.line);
        } else {
            x += extent(row.indent, ui_.px(12));
            const bool table = doc_->preview.table || row.tabular;
            for (size_t i = 0; i < row.cells.size() && x < area.right; ++i) {
                const int right = table ? x + cell_width(i) : area.right;
                if (right >= gutter_) {
                    if (table) {
                        const auto stroke = ui_.px(1);
                        if (row.tableHeader && !selected) ui::fill(dc, {x, y, right, area.bottom}, c.subtle);
                        if (!i) ui::fill(dc, {x, y, x + stroke, area.bottom}, c.line);
                        if (row.tableHeader) ui::fill(dc, {x, y, right, y + stroke}, c.line);
                        ui::fill(dc, {x, area.bottom - stroke, right, area.bottom}, c.line);
                        ui::fill(dc, {right - stroke, y, right, area.bottom}, c.line);
                    }
                    int start = x + (table ? ui_.px(6) : 0);
                    const auto ink = row.tableHeader ? bold : normal;
                    if (i < row.alignments.size() && row.alignments[i] != Alignment::left) {
                        const int available = std::max(0, right - start - ui_.px(6));
                        const auto spare = std::max(0, available - content_width(dc, row.cells[i], ink, available));
                        start += row.alignments[i] == Alignment::center ? spare / 2 : spare;
                    }
                    const int clip = SaveDC(dc);
                    IntersectClipRect(dc, x, y, right - (table ? ui_.px(4) : 0), area.bottom);
                    const int cellOrigin = start;
                    uint32_t offset = 0;
                    for (const auto& run : row.cells[i]) {
                        start = draw_run(dc, run.text, run.ink | ink, row.heading,
                                         start, y, std::min<int>(area.right, right), selection, cellOrigin,
                                         TextPoint{static_cast<uint32_t>(logical), static_cast<uint32_t>(i), offset});
                        offset += static_cast<uint32_t>(run.text.size());
                    }
                    RestoreDC(dc, clip);
                }
                x = right;
            }
        }
    }
    RestoreDC(dc, saved);
}

void Canvas::paint(HDC dc, RECT area) {
    fragments_.clear();
    const auto& c = ui_.colors();
    const auto stroke = ui_.px(1);
    ui::fill(dc, area, background_ == CLR_INVALID || ui_.high_contrast() ? c.surface : background_);
    ui::fill(dc, {0, 0, gutter_, area.bottom}, c.subtle);
    if (!doc_) return;
    const auto oldFont = SelectObject(dc, ui_.font());
    SetBkMode(dc, TRANSPARENT);
    const auto count = rows();
    int y = -pixelOffset_;
    hitRows_.clear();
    for (int i = top_; i < count && y < area.bottom; ++i) {
        if (wrap_) {
            const auto& layout = wrapped_row(dc, i);
            const int first = i == top_ ? std::min(topPart_, layout.height - 1) : 0;
            draw_wrapped_row(dc, {0, y, area.right, area.bottom}, i, first, layout);
            const int displayed = std::min<int>(layout.height - first, (area.bottom - y - 1) / lineHeight_ + 1);
            y += displayed * lineHeight_;
        } else {
            draw_row(dc, {0, y, area.right, y + lineHeight_}, static_cast<size_t>(i));
            y += lineHeight_;
        }
    }
    ui::fill(dc, {gutter_ - stroke, 0, gutter_, area.bottom}, c.line);
    if (GetFocus() == hwnd_) ui::frame(dc, area, c.focus, stroke);
    SelectObject(dc, oldFont);
}

void Canvas::move(int bar, int position) {
    SCROLLINFO si{sizeof(si), SIF_POS, 0, 0, 0, position, 0};
    auto& value = bar == SB_VERT ? (wrap_ && rows() == 1 ? topPart_ : top_) : left_;
    const auto before = value;
    const auto beforePart = topPart_;
    value = SetScrollInfo(hwnd_, bar, &si, TRUE);
    if (bar == SB_VERT && wrap_ && rows() != 1) topPart_ = 0;
    if (value != before || topPart_ != beforePart) InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::cancel_scroll() {
    motion_.cancel();
    if (pixelOffset_) {
        pixelOffset_ = 0;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void Canvas::scroll_pixels(int delta) {
    if (!delta || !lineHeight_) return;
    const int pixels = pixelOffset_ + delta;
    const int offset = (pixels % lineHeight_ + lineHeight_) % lineHeight_;
    const int lines = (pixels - offset) / lineHeight_;
    const int previous = top_, part = topPart_;
    scroll_lines(lines);
    const bool blocked = lines < 0 && previous == top_ && part == topPart_;
    SCROLLINFO bar{sizeof(bar), SIF_RANGE | SIF_PAGE | SIF_POS};
    const bool atEnd = GetScrollInfo(hwnd_, SB_VERT, &bar) &&
        bar.nPos >= bar.nMax - std::max(0, static_cast<int>(bar.nPage) - 1) && (!wrap_ || rows() == 1);
    pixelOffset_ = blocked || atEnd || !rows() ? 0 : offset;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::scroll_lines(int delta) {
    if (!delta) return;
    if (wrap_) scroll_wrapped(delta);
    else move(SB_VERT, top_ + delta);
}

void Canvas::scroll(int bar, int action) {
    if (bar == SB_VERT && wrap_) {
        if (action == SB_LINEUP || action == SB_LINEDOWN) {
            scroll_wrapped(action == SB_LINEUP ? -1 : 1);
            return;
        }
        if (action == SB_PAGEUP || action == SB_PAGEDOWN) {
            scroll_wrapped(action == SB_PAGEUP ? -page() : page());
            return;
        }
    }
    SCROLLINFO si{sizeof(si), SIF_ALL};
    GetScrollInfo(hwnd_, bar, &si);
    const int step = bar == SB_VERT ? 1 : ui_.px(32);
    int position = si.nPos;
    switch (action) {
    case SB_LINEUP: position -= step; break;
    case SB_LINEDOWN: position += step; break;
    case SB_PAGEUP: position -= static_cast<int>(si.nPage); break;
    case SB_PAGEDOWN: position += static_cast<int>(si.nPage); break;
    case SB_THUMBPOSITION:
    case SB_THUMBTRACK: position = ui::scroll_track_position(hwnd_,bar,si); break;
    case SB_TOP: position = 0; break;
    case SB_BOTTOM: position = si.nMax; break;
    default: return;
    }
    move(bar, position);
}

int Canvas::mouse_row(LPARAM point) const {
    const auto visual = (GET_Y_LPARAM(point) + pixelOffset_) / std::max(1, lineHeight_);
    if (wrap_ && !hitRows_.empty())
        return hitRows_[std::clamp(visual, 0, static_cast<int>(hitRows_.size()) - 1)];
    return std::clamp(top_ + visual, 0, std::max(0, rows() - 1));
}

void Canvas::key(WPARAM key) {
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (!rows()) return;
    if (control && (key == 'C' || key == VK_INSERT)) { copy(); return; }
    if (control && key == 'A') {
        SendMessageW(hwnd_, EM_SETSEL, 0, -1);
        return;
    }
    if (preview_ && (key == VK_RETURN || key == VK_SPACE)) {
        toggle_fold(preview_index(selected_ >= 0 ? selected_ : top_));
        return;
    }
    if (key == VK_LEFT || key == VK_RIGHT) {
        scroll(SB_HORZ, key == VK_LEFT ? SB_LINELEFT : SB_LINERIGHT);
        return;
    }
    if (wrap_ && (key == VK_PRIOR || key == VK_NEXT)) {
        scroll_wrapped(key == VK_PRIOR ? -page() : page());
        return;
    }
    if (wrap_ && rows() == 1 && (key == VK_HOME || key == VK_END)) {
        scroll(SB_VERT, key == VK_HOME ? SB_TOP : SB_BOTTOM);
        return;
    }
    const int current = selected_ < 0 ? top_ : selected_;
    int next = current;
    switch (key) {
    case VK_UP: --next; break;
    case VK_DOWN: ++next; break;
    case VK_PRIOR: next -= page(); break;
    case VK_NEXT: next += page(); break;
    case VK_HOME: next = 0; break;
    case VK_END: next = rows() - 1; break;
    default: return;
    }
    selected_ = std::clamp(next, 0, rows() - 1);
    textAnchor_.reset();
    textEnd_.reset();
    if (!shift || anchor_ < 0) anchor_ = shift ? current : selected_;
    if (selected_ < top_) move(SB_VERT, selected_);
    else if (selected_ >= top_ + page()) move(SB_VERT, selected_ - page() + 1);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

std::wstring Canvas::selected_content(size_t maxUnits) const {
    const auto range = selection();
    return range && range->first.row == range->last.row ? selected_text(*range, maxUnits) : std::wstring{};
}

Canvas::SourceSelection Canvas::markdown_selection(bool paste) const {
    SourceSelection result;
    if (!doc_ || !preview_ || doc_->format != Format::markdown) return result;
    const auto& rows = doc_->preview.rows;
    auto range = selection();
    const bool caret = paste && !range && textEnd_.has_value();
    if (caret) range = TextRange{*textEnd_, *textEnd_};
    if (!range && selected_ < 0) return result;
    const size_t first = range ? range->first.row : preview_index(std::min(anchor_, selected_));
    const size_t last = range ? range->last.row : preview_index(std::max(anchor_, selected_));
    if (last >= rows.size() || first > last) return result;
    if (!range && !first && last + 1 == rows.size()) {
        result.last = doc_->text.size();
        return result;
    }
    const auto edge = [&](size_t index, bool end, std::wstring& extra) {
        const auto& row = rows[index];
        const auto line = std::min(row.line ? row.line - 1 : index, doc_->starts.size() - 1);
        const auto raw = doc_->line(line);
        if (!range) return doc_->starts[line] + (end ? raw.size() : 0);
        const auto& point = end ? range->last : range->first;
        const auto& opposite = end ? range->first : range->last;
        size_t offset = point.offset, width = 0, other = raw.npos;
        for (size_t i = 0; i < row.cells.size(); ++i) {
            if (i) ++width;
            if (i == point.cell) offset += width;
            if (paste && first == last && i == opposite.cell) other = width + opposite.offset;
            for (const auto& run : row.cells[i]) width += run.text.size();
        }
        const bool cell = row.tabular && first == last && point.cell == opposite.cell;
        auto boundary = markdown_edge(doc_->preview.markdownSpans, index, raw, offset, width, end, caret, other, cell);
        extra = std::move(boundary.extra);
        return doc_->starts[line] + boundary.column;
    };
    result.first = edge(first, false, result.prefix);
    result.last = caret ? result.first : edge(last, true, result.suffix);
    return result;
}

void Canvas::copy() const {
    const auto range = selection();
    if (!doc_ || (!range && selected_ < 0)) return;
    std::wstring value;
    if (preview_ && doc_->format == Format::markdown) {
        auto selected = markdown_selection(false);
        if (selected.last > selected.first) {
            selected.prefix.append(doc_->text, selected.first, selected.last - selected.first);
            selected.prefix += selected.suffix;
            copy_markdown(hwnd_, selected.prefix);
        }
        return;
    }
    if (range) value = selected_text(*range);
    else {
        const auto first = std::min(anchor_, selected_);
        const auto last = std::max(anchor_, selected_);
        for (int i = first; i <= last; ++i) {
            if (i != first) value += L"\r\n";
            if (!preview_) {
                value += doc_->line(i);
                continue;
            }
            const auto& row = doc_->preview.rows[preview_index(i)];
            if (row.rule) value += L"────────";
            for (size_t cell = 0; cell < row.cells.size(); ++cell) {
                if (cell) value += L'\t';
                for (const auto& run : row.cells[cell]) value += run.text;
            }
        }
    }
    (void)ui::copy_text(hwnd_, value);
}

LRESULT Canvas::message(UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_VSCROLL || message == WM_KEYDOWN || message == WM_LBUTTONDOWN ||
        message == WM_SHOWWINDOW || message == WM_NCDESTROY || message == WM_SIZE) cancel_scroll();
    switch (message) {
    case WM_NCDESTROY: {
        const HWND window = hwnd_;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        hwnd_ = nullptr;
        return DefWindowProcW(window, message, wp, lp);
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const auto dc = BeginPaint(hwnd_, &ps);
        RECT area{};
        GetClientRect(hwnd_, &area);
        HDC buffer{};
        const auto painting = BeginBufferedPaint(dc, &ps.rcPaint, BPBF_COMPATIBLEBITMAP, nullptr, &buffer);
        const auto saved = SaveDC(painting ? buffer : dc);
        try {
            paint(painting ? buffer : dc, area);
        } catch (...) {
            ui::fill(painting ? buffer : dc, ps.rcPaint, ui_.colors().surface);
        }
        RestoreDC(painting ? buffer : dc, saved);
        if (painting) EndBufferedPaint(painting, TRUE);
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_PRINTCLIENT: {
        RECT area{};
        GetClientRect(hwnd_, &area);
        const auto dc = reinterpret_cast<HDC>(wp);
        const int saved = SaveDC(dc);
        paint(dc, area);
        RestoreDC(dc, saved);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WheelScroll::frame:
        scroll_pixels(motion_.advance(wp));
        return 0;
    case WM_SIZE: update(); return 0;
    case WM_GETDLGCODE: return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_CONTEXTMENU: {
        if (!pasteMarkdown) return DefWindowProcW(hwnd_, message, wp, lp);
        POINT at{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (at.x == -1 && at.y == -1) {
            at = {gutter_, lineHeight_};
            ClientToScreen(hwnd_, &at);
        }
        const auto menu = CreatePopupMenu();
        if (!menu) return 0;
        AppendMenuW(menu, selection() || selected_ >= 0 ? MF_STRING : MF_GRAYED, 1, L"복사\tCtrl+C");
        AppendMenuW(menu, has_markdown() || IsClipboardFormatAvailable(CF_UNICODETEXT) ? MF_STRING : MF_GRAYED,
                    2, L"붙여넣기\tCtrl+V");
        AppendMenuW(menu, MF_STRING, 3, L"모두 선택\tCtrl+A");
        const auto selected = ui::track_popup_menu(ui_, menu, TPM_LEFTALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
                                                    at.x, at.y, hwnd_);
        DestroyMenu(menu);
        if (selected == 1) copy();
        else if (selected == 2) pasteMarkdown();
        else if (selected == 3) SendMessageW(hwnd_, EM_SETSEL, 0, -1);
        return 0;
    }
    case EM_SETSEL:
        if (!wp && lp == -1 && rows()) {
            clear_selection();
            anchor_ = 0;
            selected_ = rows() - 1;
        }
        return 0;
    case WM_COPY: copy(); return 0;
    case WM_PASTE:
        if (pasteMarkdown) pasteMarkdown();
        return 0;
    case WM_KEYDOWN:
        if (pasteMarkdown && ((wp == 'V' && GetKeyState(VK_CONTROL) < 0) ||
                              (wp == VK_INSERT && GetKeyState(VK_SHIFT) < 0))) pasteMarkdown();
        else key(wp);
        return 0;
    case WM_HSCROLL: scroll(SB_HORZ, LOWORD(wp)); return 0;
    case WM_VSCROLL: scroll(SB_VERT, LOWORD(wp)); return 0;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        const bool horizontal = message == WM_MOUSEHWHEEL || (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT);
        auto& accumulated = horizontal ? horizontalWheel_ : wheel_;
        accumulated += GET_WHEEL_DELTA_WPARAM(wp);
        const int steps = accumulated / WHEEL_DELTA;
        accumulated %= WHEEL_DELTA;
        UINT lines = 3;
        SystemParametersInfoW(horizontal ? SPI_GETWHEELSCROLLCHARS : SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        if (horizontal) move(SB_HORZ, left_ + (message == WM_MOUSEHWHEEL ? steps : -steps) *
                                         static_cast<int>(std::min(100u, lines)) * unit_);
        else {
            const int delta = -steps * (lines == WHEEL_PAGESCROLL ? page() : static_cast<int>(std::min(100u, lines)));
            if (smoothScroll_) scroll_pixels(motion_.start(hwnd_, delta * lineHeight_, pixelOffset_));
            else scroll_lines(delta);
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
        SetFocus(hwnd_);
        if (rows()) {
            const auto row = mouse_row(lp);
            const int x = GET_X_LPARAM(lp);
            if (preview_ && x >= gutter_ - ui_.px(16) && x < gutter_ &&
                doc_->preview.rows[preview_index(row)].foldEnd) {
                toggle_fold(preview_index(row));
                return 0;
            }
            if (x >= gutter_) {
                if (const auto point = text_hit(lp)) {
                    if (!(wp & MK_SHIFT) || !textAnchor_) textAnchor_ = point;
                    textEnd_ = point;
                    anchor_ = selected_ = -1;
                    draggingText_ = true;
                    SetCapture(hwnd_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    return 0;
                }
            }
            textAnchor_.reset();
            textEnd_.reset();
            selected_ = mouse_row(lp);
            if (!(wp & MK_SHIFT) || anchor_ < 0) anchor_ = selected_;
            SetCapture(hwnd_);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        draggingText_ = false;
        if (GetCapture() == hwnd_) ReleaseCapture();
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == hwnd_ && (wp & MK_LBUTTON)) {
            if (wrap_) {
                RECT client{};
                GetClientRect(hwnd_, &client);
                const int y = GET_Y_LPARAM(lp);
                if (y < 0 || y >= client.bottom) scroll_wrapped(y < 0 ? -1 : 1);
            }
            if (draggingText_) {
                if (const auto point = text_hit(lp); point && point != textEnd_) {
                    textEnd_ = point;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            const auto next = mouse_row(lp);
            if (next != selected_) {
                selected_ = next;
                if (next < top_) move(SB_VERT, next);
                else if (next >= top_ + page()) move(SB_VERT, next - page() + 1);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS: InvalidateRect(hwnd_, nullptr, FALSE); return 0;
    default: return DefWindowProcW(hwnd_, message, wp, lp);
    }
}

LRESULT CALLBACK Canvas::procedure(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<Canvas*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        self = static_cast<Canvas*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->hwnd_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    try {
        if (self) return self->message(message, wp, lp);
    } catch (...) {
        if (message == WM_PAINT) ValidateRect(window, nullptr);
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

} // namespace fw3::text
