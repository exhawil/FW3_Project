#include "canvas.hpp"

#include <algorithm>

namespace fw3::text {

void Canvas::wrap_span(HDC dc, WrappedCell& cell, std::wstring_view text, unsigned ink,
                       unsigned heading, int width, size_t offset) {
    SelectObject(dc, font(ink, heading));
    const int maxIndent = std::max(0, width - charWidth_ * 8);
    const auto soft_break = [&] { cell.lines.push_back({{}, 0, cell.leadingWidth}); };
    if (cell.lines.empty()) cell.lines.emplace_back();
    while (!text.empty()) {
        auto& line = cell.lines.back();
        if (text.front() == L'\n') {
            text.remove_prefix(1);
            ++offset;
            cell.leading = true;
            cell.leadingWidth = 0;
            cell.lines.emplace_back();
            continue;
        }
        if (text.front() == L'\t') {
            const int tab = charWidth_ * static_cast<int>(tabWidth_);
            const int advance = tab - (line.indent + line.width) % tab;
            if (line.width && line.indent + line.width + advance > width) soft_break();
            else {
                line.pieces.push_back({text.substr(0, 1), ink, offset++});
                line.width += advance;
                if (cell.leading) cell.leadingWidth = std::min(maxIndent, cell.leadingWidth + advance);
                text.remove_prefix(1);
            }
            continue;
        }
        auto count = std::min<size_t>(1024, text.size());
        const auto control = text.substr(0, count).find_first_of(L"\t\n");
        if (control != text.npos) count = control;
        if (count < text.size() && IS_HIGH_SURROGATE(text[count - 1]) && IS_LOW_SURROGATE(text[count])) --count;
        const auto part = text.substr(0, count);
        int fit{};
        SIZE measured{};
        GetTextExtentExPointW(dc, part.data(), static_cast<int>(count), std::max(0, width - line.indent - line.width),
                              &fit, nullptr, &measured);
        size_t take = static_cast<size_t>(std::clamp(fit, 0, static_cast<int>(count)));
        if (take && take < count && IS_HIGH_SURROGATE(part[take - 1])) --take;
        bool wrapAfter = take < count;
        if (wrapAfter) {
            const auto space = part.substr(0, take).find_last_of(L" ");
            if (space != part.npos) take = space + 1;
            else if (line.width) {
                soft_break();
                continue;
            } else if (!take) take = count > 1 && IS_HIGH_SURROGATE(part.front()) ? 2 : 1;
            GetTextExtentPoint32W(dc, part.data(), static_cast<int>(take), &measured);
        }
        if (cell.leading) {
            const auto firstText = part.substr(0, take).find_first_not_of(L' ');
            cell.leading = firstText == part.npos;
            if (cell.leading) cell.leadingWidth = std::min<int>(maxIndent, cell.leadingWidth + measured.cx);
            else if (firstText && cell.leadingWidth < maxIndent) {
                SIZE prefix{};
                GetTextExtentPoint32W(dc, part.data(), static_cast<int>(firstText), &prefix);
                cell.leadingWidth = std::min<int>(maxIndent, cell.leadingWidth + prefix.cx);
            }
        }
        line.pieces.push_back({part.substr(0, take), ink, offset});
        line.width += measured.cx;
        text.remove_prefix(take);
        offset += take;
        if (wrapAfter && !text.empty()) soft_break();
    }
}

const Canvas::WrappedRow& Canvas::wrapped_row(HDC dc, int index) {
    if (auto existing = wrappedRows_.find(index); existing != wrappedRows_.end()) return existing->second;
    if (wrappedRows_.size() >= static_cast<size_t>(std::max(96, 3 * page()))) wrappedRows_.clear();
    auto& layout = wrappedRows_.try_emplace(index).first->second;
    if (!preview_) {
        layout.cells.resize(1);
        const auto text = doc_->line(index);
        const auto width = std::max(1, wrapWidth_ - gutter_ - ui_.px(24));
        size_t offset = 0;
        const auto add = [&](std::wstring_view run, unsigned ink) {
            wrap_span(dc, layout.cells.front(), run, mono | ink, 0, width, run.data() - text.data());
        };
        for (const auto& range : syntax(doc_->format, doc_->extension, text)) {
            add(text.substr(offset, range.first - offset), normal);
            add(text.substr(range.first, range.length), range.ink);
            offset = range.first + range.length;
        }
        add(text.substr(offset), normal);
    } else {
        const auto& row = doc_->preview.rows[preview_index(index)];
        const auto table = doc_->preview.table || row.tabular;
        const auto indent = static_cast<int>(std::min(row.indent, 1024u)) * ui_.px(12);
        layout.cells.resize(row.cells.size());
        for (size_t i = 0; i < row.cells.size(); ++i) {
            const auto width = table ? cell_width(i) - ui_.px(12) : wrapWidth_ - gutter_ - ui_.px(24) - indent;
            size_t offset = 0;
            for (const auto& run : row.cells[i]) {
                wrap_span(dc, layout.cells[i], run.text, run.ink | (row.tableHeader ? bold : normal),
                          row.heading, std::max(1, width), offset);
                offset += run.text.size();
            }
        }
    }
    for (const auto& cell : layout.cells)
        layout.height = std::max(layout.height, static_cast<int>(cell.lines.size()));
    return layout;
}

void Canvas::draw_wrapped_row(HDC dc, RECT area, int index, int first, const WrappedRow& layout) {
    const auto logical = preview_ ? preview_index(index) : static_cast<size_t>(index);
    const Row* row = preview_ ? &doc_->preview.rows[logical] : nullptr;
    const auto& c = ui_.colors();
    const auto table = row && (doc_->preview.table || row->tabular);
    const auto indent = row ? static_cast<int>(std::min(row->indent, 1024u)) * ui_.px(12) : 0;
    const auto stroke = ui_.px(1);
    for (auto part = first; part < layout.height && area.top < area.bottom; ++part, area.top += lineHeight_) {
        const auto bottom = std::min(area.bottom, area.top + lineHeight_);
        const auto selection = draw_row_base(dc, {0, area.top, area.right, bottom}, index, part == 0);
        const auto saved = SaveDC(dc);
        IntersectClipRect(dc, gutter_, area.top, area.right, bottom);
        int x = gutter_ + ui_.px(12) + indent - left_;
        if (separators_ && !table && part + 1 == layout.height)
            ui::fill(dc, {gutter_, bottom - stroke, area.right, bottom}, c.line);
        if (row && row->rule)
            ui::fill(dc, {x, area.top + lineHeight_ / 2, area.right - ui_.px(12),
                         area.top + lineHeight_ / 2 + stroke}, c.line);
        for (size_t i = 0; i < layout.cells.size() && x < area.right; ++i) {
            const int right = table ? x + cell_width(i) : area.right;
            if (right > gutter_) {
                if (table) {
                    if (row->tableHeader && selection == CLR_INVALID) ui::fill(dc, {x, area.top, right, bottom}, c.subtle);
                    if (!i) ui::fill(dc, {x, area.top, x + stroke, bottom}, c.line);
                    if (!part && row->tableHeader) ui::fill(dc, {x, area.top, right, area.top + stroke}, c.line);
                    ui::fill(dc, {right - stroke, area.top, right, bottom}, c.line);
                    if (part + 1 == layout.height) ui::fill(dc, {x, bottom - stroke, right, bottom}, c.line);
                }
                if (static_cast<size_t>(part) < layout.cells[i].lines.size()) {
                    const auto& line = layout.cells[i].lines[part];
                    auto start = x + (table ? ui_.px(6) : 0);
                    if (row && i < row->alignments.size() && row->alignments[i] != Alignment::left) {
                        const auto spare = std::max(0, right - start - ui_.px(6) - line.indent - line.width);
                        start += row->alignments[i] == Alignment::center ? spare / 2 : spare;
                    }
                    const auto clip = SaveDC(dc);
                    const auto limit = std::min<int>(area.right, right - (table ? ui_.px(4) : 0));
                    IntersectClipRect(dc, x, area.top, limit, bottom);
                    const auto origin = start;
                    start += line.indent;
                    for (const auto& piece : line.pieces)
                        start = draw_run(dc, piece.text, piece.ink, row ? row->heading : 0,
                                         start, area.top, limit, selection, origin,
                                         TextPoint{static_cast<uint32_t>(logical), static_cast<uint32_t>(i),
                                                   static_cast<uint32_t>(piece.offset)});
                    RestoreDC(dc, clip);
                }
            }
            x = right;
        }
        RestoreDC(dc, saved);
        hitRows_.push_back(index);
    }
}

void Canvas::scroll_wrapped(int delta) {
    if (!rows() || !delta) return;
    SCROLLINFO bar{sizeof(bar), SIF_RANGE | SIF_PAGE};
    if (!GetScrollInfo(hwnd_, SB_VERT, &bar) || bar.nPage > static_cast<UINT>(bar.nMax)) return;
    const auto dc = GetDC(hwnd_);
    if (!dc) return;
    const auto saved = SaveDC(dc);
    auto row = top_;
    auto part = std::min(topPart_, wrapped_row(dc, row).height - 1);
    while (delta > 0) {
        const auto available = wrapped_row(dc, row).height - part - 1;
        if (delta <= available || row == rows() - 1) {
            part += std::min(delta, available);
            break;
        }
        delta -= available + 1;
        ++row;
        part = 0;
    }
    while (delta < 0) {
        if (-delta <= part || row == 0) {
            part -= std::min(-delta, part);
            break;
        }
        delta += part + 1;
        --row;
        part = wrapped_row(dc, row).height - 1;
    }
    RestoreDC(dc, saved);
    ReleaseDC(hwnd_, dc);
    if (rows() == 1) part = std::min(part, std::max(0, bar.nMax - static_cast<int>(bar.nPage) + 1));
    if (row == top_ && part == topPart_) return;
    top_ = row;
    topPart_ = part;
    SCROLLINFO si{sizeof(si), SIF_POS, 0, 0, 0, rows() == 1 ? part : row, 0};
    SetScrollInfo(hwnd_, SB_VERT, &si, TRUE);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

} // namespace fw3::text
