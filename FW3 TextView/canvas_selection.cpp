#include "canvas.hpp"
#include "Fw3DocumentUi.hpp"

#include <windowsx.h>
#include <algorithm>
#include <cstdlib>

namespace fw3::text {

std::optional<TextRange> Canvas::selection() const {
    if (!textAnchor_ || !textEnd_ || *textAnchor_ == *textEnd_) return {};
    return TextRange{std::min(*textAnchor_, *textEnd_), std::max(*textAnchor_, *textEnd_)};
}

void Canvas::clear_selection() {
    textAnchor_.reset();
    textEnd_.reset();
    anchor_ = selected_ = -1;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::set_marks(std::span<const Mark> marks) {
    marks_ = marks;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::set_find(const FindIndex* index, std::optional<FindMatch> active, uint32_t pendingLength) {
    if (find_ == index && activeMatch_ == active && pendingLength_ == pendingLength) return;
    // Promoting the only hit to a complete index changes the status, but
    // leaves exactly the same highlight on the canvas.
    const bool sameHighlight = pendingLength_ && index && index->count() == 1 &&
                               activeMatch_ == active && pendingLength_ == index->term_size();
    pendingLength_ = pendingLength;
    find_ = index;
    activeMatch_ = active;
    if (!sameHighlight) InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::annotate_fragment(HDC dc, const Fragment& part, const wchar_t* glyphs, int baseline,
                               int height, int right, COLORREF foreground) {
    fragments_.push_back(part);
    auto limit = part.point;
    limit.offset += static_cast<uint32_t>(part.text.size());
    const auto line = part.point;
    const auto pixels = [&](uint32_t offset) -> int {
        const auto count = offset - part.point.offset;
        if (!count) return part.x;
        if (offset == limit.offset || !glyphs) return part.x + part.width;
        SIZE width{};
        GetTextExtentPoint32W(dc, glyphs, static_cast<int>(count), &width);
        return part.x + width.cx;
    };
    const auto intersect = [&](const TextRange& range) {
        if (range.last <= line || range.first >= limit) return RECT{};
        const auto start = std::max(range.first, line);
        const auto end = std::min(range.last, limit);
        return RECT{std::max(gutter_, pixels(start.offset)), baseline,
                    std::min(right, pixels(end.offset)), baseline + height};
    };
    const auto& c = ui_.colors();
    for (const auto& mark : marks_) {
        if (mark.preview != static_cast<uint32_t>(preview_)) continue;
        const auto box = intersect(mark.range);
        if (IsRectEmpty(&box)) continue;
        const auto ink = ui::annotation_color(mark.color);
        const auto mix = [](int a, int b) { return (a * 58 + b * 42) / 100; };
        const auto bg = RGB(mix(GetRValue(c.surface), GetRValue(ink)), mix(GetGValue(c.surface), GetGValue(ink)),
                            mix(GetBValue(c.surface), GetBValue(ink)));
        ui::fill(dc, box, ui_.high_contrast() ? c.accent : bg);
    }
    RECT current{};
    if (pendingLength_ && activeMatch_) {
        const auto [row, cell, offset] = *activeMatch_;
        current = intersect({{row, cell, offset}, {row, cell, offset + pendingLength_}});
    } else if (find_ && find_->preview() == preview_) {
        const auto mix = [](int a, int b) { return (a * 72 + b * 28) / 100; };
        const auto faint = RGB(mix(GetRValue(c.surface), GetRValue(c.accent)),
                               mix(GetGValue(c.surface), GetGValue(c.accent)),
                               mix(GetBValue(c.surface), GetBValue(c.accent)));
        find_->visit(*doc_, line.row, line.cell, line.offset, limit.offset, [&](FindMatch hit) {
            const TextPoint start{hit.row, hit.cell, hit.offset};
            const TextPoint end{hit.row, hit.cell, hit.offset + static_cast<uint32_t>(find_->term_size())};
            const auto box = intersect({start, end});
            if (IsRectEmpty(&box)) return;
            if (activeMatch_ == hit) current = box;
            else ui::fill(dc, box, ui_.high_contrast() ? c.pressed : faint);
        });
    }
    SetTextColor(dc, foreground);
    if (glyphs) TextOutW(dc, part.x, baseline, glyphs, static_cast<int>(part.text.size()));
    const auto drawAccent = [&](const RECT& box, COLORREF fill) {
        if (!IsRectEmpty(&box)) {
            ui::fill(dc, box, fill);
            if (glyphs) {
                const auto bright = 299 * GetRValue(fill) + 587 * GetGValue(fill) + 114 * GetBValue(fill) > 145000;
                SetTextColor(dc, fill == c.accent ? c.onAccent : (bright ? RGB(0,0,0) : RGB(255,255,255)));
                ExtTextOutW(dc, part.x, baseline, ETO_CLIPPED, &box, glyphs,
                            static_cast<UINT>(part.text.size()), nullptr);
                SetTextColor(dc, foreground);
            }
        }
    };
    drawAccent(current, highlight_ == CLR_INVALID || ui_.high_contrast() ? c.accent : highlight_);
    if (const auto selected = selection()) drawAccent(intersect(*selected), c.accent);
}

size_t Canvas::first_row() const noexcept {
    return preview_ ? preview_index(top_) : static_cast<size_t>(top_);
}

void Canvas::reveal_match(FindMatch hit) {
    if (preview_) go_to_preview_row(hit.row);
    else move(SB_VERT, static_cast<int>(hit.row));

    const auto dc = GetDC(hwnd_);
    if (!dc) return;
    struct Release {
        HWND hwnd;
        HDC dc;
        int state;
        ~Release() { RestoreDC(dc, state); ReleaseDC(hwnd, dc); }
    } release{hwnd_, dc, SaveDC(dc)};
    const auto visible = preview_ && !visibleRows_.empty()
        ? static_cast<int>(std::lower_bound(visibleRows_.begin(), visibleRows_.end(), hit.row) - visibleRows_.begin())
        : static_cast<int>(hit.row);
    int x = ui_.px(12);
    if (preview_) {
        const auto& row = doc_->preview.rows[hit.row];
        x += static_cast<int>(row.indent) * ui_.px(12);
        if (doc_->preview.table || row.tabular) {
            for (size_t i = 0; i < hit.cell; ++i) x += cell_width(i);
            x += ui_.px(6);
        }
    }
    if (wrap_) {
        const auto& lines = wrapped_row(dc, visible).cells[hit.cell].lines;
        for (size_t i = 0; i < lines.size(); ++i) {
            const auto& pieces = lines[i].pieces;
            if (pieces.empty() || hit.offset >= pieces.back().offset + pieces.back().text.size()) continue;
            if (rows() == 1) move(SB_VERT, static_cast<int>(i));
            else if (top_ == visible) topPart_ = static_cast<int>(i);
            break;
        }
    } else if (preview_) {
        const auto& row = doc_->preview.rows[hit.row];
        std::vector<Run> prefix;
        size_t remaining = hit.offset;
        for (const auto& run : row.cells[hit.cell]) {
            if (!remaining) break;
            const auto length = std::min(remaining, run.text.size());
            prefix.push_back({run.text.substr(0, length), run.ink});
            remaining -= length;
        }
        const auto width = content_width(dc, prefix, row.tableHeader ? bold : normal, INT_MAX / 4);
        x += (doc_->preview.table || row.tabular) ? std::min(width, cell_width(hit.cell) - ui_.px(12)) : width;
    } else {
        const auto prefix = doc_->line(hit.row).substr(0, hit.offset);
        const auto width = static_cast<int64_t>(prefix.size()) * monoWidth_;
        x += static_cast<int>(std::min<int64_t>(INT_MAX / 4, width));
        if (prefix.find(L'\t') != prefix.npos) {
            size_t columns = 0;
            for (const auto ch : prefix) columns += ch == L'\t' ? 4 - columns % 4 : 1;
            x = ui_.px(12) + static_cast<int>(std::min<int64_t>(INT_MAX / 4, static_cast<int64_t>(columns) * monoWidth_));
        }
    }
    RECT area{};
    GetClientRect(hwnd_, &area);
    if (x < left_ || x + ui_.px(24) > left_ + area.right - gutter_)
        move(SB_HORZ, std::max(0, x - ui_.px(12)));
    InvalidateRect(hwnd_, nullptr, FALSE);
}

std::optional<TextPoint> Canvas::text_hit(LPARAM where) const {
    if (fragments_.empty()) return {};
    const int x = GET_X_LPARAM(where), y = GET_Y_LPARAM(where);
    const Fragment* nearest = nullptr;
    int vertical = INT_MAX, horizontal = INT_MAX;
    for (const auto& part : fragments_) {
        const auto dy = std::max({0, part.y - y, y - part.y - lineHeight_ + 1});
        const auto dx = std::max({0, part.x - x, x - std::min(part.right, part.x + part.width)});
        if (dy < vertical || (dy == vertical && dx < horizontal)) {
            nearest = &part;
            vertical = dy;
            horizontal = dx;
        }
    }
    if (!nearest) return {};
    auto point = nearest->point;
    const auto within = std::min(x, nearest->right) - nearest->x;
    if (within <= 0) return point;
    if (within >= nearest->width) {
        point.offset += static_cast<uint32_t>(nearest->text.size());
        return point;
    }
    if (nearest->text.size() == 1) {
        if (within * 2 > nearest->width) ++point.offset;
        return point;
    }

    const auto dc = GetDC(hwnd_);
    if (!dc) return point;
    const auto old = SelectObject(dc, nearest->font);
    const auto text = nearest->text;
    std::array<int, 1024> widths{};
    int fit{};
    SIZE total{};
    const auto measured = GetTextExtentExPointW(dc, text.data(), static_cast<int>(text.size()),
                                                INT_MAX, &fit, widths.data(), &total);
    SelectObject(dc, old);
    ReleaseDC(hwnd_, dc);
    if (!measured) return point;
    const auto next = std::lower_bound(widths.begin(), widths.begin() + text.size(), within);
    size_t boundary = static_cast<size_t>(next - widths.begin());
    if (boundary < text.size()) {
        const auto left = boundary ? widths[boundary - 1] : 0;
        if (within - left > *next - within) ++boundary;
        if (boundary && boundary < text.size() && IS_LOW_SURROGATE(text[boundary]) &&
            IS_HIGH_SURROGATE(text[boundary - 1])) ++boundary;
    }
    point.offset += static_cast<uint32_t>(boundary);
    return point;
}

std::wstring Canvas::selected_text(const TextRange& range, size_t maxUnits) const {
    std::wstring value;
    bool hasRow = false;
    for (size_t row = range.first.row; row <= range.last.row; ++row) {
        if (preview_ && !visibleRows_.empty() && !std::binary_search(visibleRows_.begin(), visibleRows_.end(), row)) continue;
        if (hasRow) {
            if (maxUnits - value.size() < 2) return {};
            value += L"\r\n";
        }
        hasRow = true;
        const auto slice = [&](std::wstring_view text, size_t cell, size_t offset) {
            const auto from = row == range.first.row && cell == range.first.cell ?
                std::clamp<size_t>(range.first.offset, offset, offset + text.size()) - offset : 0;
            const auto to = row == range.last.row && cell == range.last.cell ?
                std::clamp<size_t>(range.last.offset, offset, offset + text.size()) - offset : text.size();
            if (to > from) {
                if (to - from > maxUnits - value.size()) return false;
                value.append(text.substr(from, to - from));
            }
            return true;
        };
        if (!preview_) {
            if (row < doc_->starts.size() && !slice(doc_->line(row), 0, 0)) return {};
            continue;
        }
        if (row >= doc_->preview.rows.size()) break;
        const auto& cells = doc_->preview.rows[row].cells;
        const size_t first = row == range.first.row ? range.first.cell : 0;
        const size_t end = row == range.last.row ? std::min<size_t>(cells.size(), range.last.cell + 1ull) : cells.size();
        for (auto cell = first; cell < end; ++cell) {
            if (cell != first) {
                if (value.size() == maxUnits) return {};
                value += L'\t';
            }
            size_t offset = 0;
            for (const auto& run : cells[cell]) {
                if (!slice(run.text, cell, offset)) return {};
                offset += run.text.size();
            }
        }
    }
    return value;
}

size_t Canvas::preview_index(size_t row) const noexcept {
    return visibleRows_.empty() ? row : visibleRows_[row];
}

void Canvas::rebuild_visible_rows() {
    visibleRows_.clear();
    wrappedRows_.clear();
    hitRows_.clear();
    fragments_.clear();
    anchor_ = selected_ = -1;
    textAnchor_.reset();
    textEnd_.reset();
    topPart_ = 0;
    if (folded_.empty()) return;
    const auto& rows = doc_->preview.rows;
    for (size_t i = 0; i < rows.size();) {
        visibleRows_.push_back(i);
        i = folded_.contains(i) ? std::max(i + 1, rows[i].foldEnd) : i + 1;
    }
}

void Canvas::go_to_preview_row(size_t row) {
    if (!doc_ || !preview_ || row >= doc_->preview.rows.size()) return;
    if (!folded_.empty()) {
        for (auto it = folded_.begin(); it != folded_.end() && *it < row;) {
            if (doc_->preview.rows[*it].foldEnd > row) it = folded_.erase(it);
            else ++it;
        }
        rebuild_visible_rows();
    }
    top_ = visibleRows_.empty() ? static_cast<int>(row) :
        static_cast<int>(std::lower_bound(visibleRows_.begin(), visibleRows_.end(), row) - visibleRows_.begin());
    topPart_ = 0;
    update();
}

void Canvas::toggle_fold(size_t row) {
    if (!preview_ || !doc_ || row >= doc_->preview.rows.size() || !doc_->preview.rows[row].foldEnd) return;
    const auto current = preview_index(top_);
    if (!folded_.erase(row)) folded_.insert(row);
    rebuild_visible_rows();
    top_ = visibleRows_.empty() ? static_cast<int>(current) :
        static_cast<int>(std::upper_bound(visibleRows_.begin(), visibleRows_.end(), current) - visibleRows_.begin()) - 1;
    update();
}

} // namespace fw3::text
