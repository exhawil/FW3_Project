#include "pdf_view.hpp"
#include "pdf_ocr.hpp"
#include "Fw3DocumentUi.hpp"

#include <uxtheme.h>
#include <windowsx.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cwctype>
#include <optional>
#include <thread>

namespace fw3::text {
namespace {
constexpr wchar_t viewClass[] = L"FW3TextView.Pdf";
constexpr UINT_PTR renderTimer = 1;
constexpr UINT renderReady = WM_APP + 16;
constexpr UINT textReady = WM_APP + 17;
constexpr UINT layoutReady = WM_APP + 18;
constexpr int padding = 12;
constexpr int maxPagePixels = INT_MAX / 4;

RECT text_rect(PdfTextBox box, RECT sheet) noexcept {
    const auto width = sheet.right - sheet.left, height = sheet.bottom - sheet.top;
    const auto x = [&](int value) { return sheet.left + MulDiv(value, width, pdf_text_extent); };
    const auto y = [&](int value) { return sheet.top + MulDiv(value, height, pdf_text_extent); };
    const auto left = x(box.left), top = y(box.top);
    return {left, top, std::min(sheet.right, std::max(left + 1, x(box.right))),
                       std::min(sheet.bottom, std::max(top + 1, y(box.bottom)))};
}

struct TextLine {
    int begin, end;
    PdfTextBox box;
};
using CharacterRanges = std::vector<std::pair<int, int>>;

bool text_space(uint32_t code) {
    return code <= 0xffff && std::iswspace(static_cast<wint_t>(code));
}

PdfTextBox union_box(PdfTextBox a, PdfTextBox b) {
    return {std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
}

std::vector<TextLine> text_lines(const std::vector<PdfCharacter>& characters) {
    enum class Axis { unknown, horizontal, vertical };
    std::vector<TextLine> lines;
    PdfTextBox previous{};
    Axis axis = Axis::unknown;
    for (int i = 0; i < static_cast<int>(characters.size()); ++i) {
        const auto code = characters[i].unicode;
        const auto box = characters[i].box;
        if (code == '\r' || code == '\n') { previous = {}; axis = Axis::unknown; continue; }
        if (!box.visible() || !code || text_space(code)) continue;
        Axis connection = Axis::unknown;
        if (previous.visible()) {
            const auto height = std::min(previous.bottom - previous.top, box.bottom - box.top);
            const auto width = std::min(previous.right - previous.left, box.right - box.left);
            const auto maxHeight = std::max(previous.bottom - previous.top, box.bottom - box.top);
            const auto vertical = std::min(previous.bottom, box.bottom) - std::max(previous.top, box.top);
            const auto horizontal = std::min(previous.right, box.right) - std::max(previous.left, box.left);
            if (vertical * 2 >= height && maxHeight <= height * 3 && horizontal >= -height * 2)
                connection = Axis::horizontal;
            else if (horizontal * 2 >= width && vertical >= -width)
                connection = Axis::vertical;
        }
        if (connection != Axis::unknown && (axis == Axis::unknown || connection == axis)) {
            lines.back().end = i + 1;
            lines.back().box = union_box(lines.back().box, box);
            axis = connection;
        } else {
            lines.push_back({i, i + 1, box});
            axis = Axis::unknown;
        }
        previous = box;
    }
    return lines;
}

CharacterRanges visual_ranges(const std::vector<TextLine>& lines, int anchor, int end) {
    const auto line_at = [&](int index) {
        return std::lower_bound(lines.begin(), lines.end(), index,
            [](const TextLine& line, int i) { return line.end <= i; });
    };
    auto first = line_at(anchor), last = line_at(end);
    if (first == lines.end() || last == lines.end()) return {};
    if (first == last) return {{std::min(anchor, end), std::max(anchor, end) + 1}};
    const auto order = [](const TextLine& line) {
        return std::pair{line.box.top + line.box.bottom, line.box.left};
    };
    if (order(*last) < order(*first)) { std::swap(first, last); std::swap(anchor, end); }
    const auto firstY = order(*first).first, lastY = order(*last).first;
    std::vector<const TextLine*> middle;
    for (const auto& line : lines) {
        if (&line == &*first || &line == &*last) continue;
        const auto y = order(line).first;
        if (y <= firstY || y >= lastY) continue;
        const auto fraction = double(y - firstY) / (lastY - firstY);
        const auto left = std::lerp(double(first->box.left), double(last->box.left), fraction);
        const auto right = std::lerp(double(first->box.right), double(last->box.right), fraction);
        const auto overlap = std::min(right, double(line.box.right)) - std::max(left, double(line.box.left));
        if (overlap * 2 >= std::min(right - left, double(line.box.right - line.box.left))) middle.push_back(&line);
    }
    std::sort(middle.begin(), middle.end(), [&](const auto* a, const auto* b) { return order(*a) < order(*b); });
    CharacterRanges ranges{{anchor, first->end}};
    for (const auto* line : middle) ranges.emplace_back(line->begin, line->end);
    ranges.emplace_back(last->begin, end + 1);
    return ranges;
}
}

struct PdfView::Job {
    std::atomic_bool ready = false;
    std::optional<PdfBitmap> bitmap;
    PdfOptions options;
    uint32_t page{};
    bool preview{};
};

struct PdfView::TextJob {
    std::atomic_bool ready = false;
    std::atomic_bool canceled = false;
    std::array<std::vector<PdfCharacter>, 2> pages;
    std::array<std::vector<TextLine>, 2> lines;
    std::array<std::atomic<PdfOcrStatus>, 2> status{};
};
struct PdfView::LayoutJob {
    std::stop_source stop;
    std::atomic_bool ready = false;
    std::vector<PdfSize> sizes;
};

bool PdfView::create(HWND parent, HINSTANCE instance) {
    WNDCLASSW window{};
    window.hInstance = instance;
    window.lpszClassName = viewClass;
    window.lpfnWndProc = procedure;
    window.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&window) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    hwnd_ = CreateWindowExW(0, viewClass, L"PDF 문서", WS_CHILD | WS_TABSTOP | WS_HSCROLL | WS_VSCROLL,
                            0, 0, 0, 0, parent, nullptr, instance, this);
    if (hwnd_) appearance();
    return hwnd_ != nullptr;
}

void PdfView::appearance() {
    if (!hwnd_) return;
    (void)ui::style_scrollbars(ui_, hwnd_);
    update();
    schedule();
}

void PdfView::display(std::shared_ptr<const PdfDocument> document, size_t page, PdfFit fit, bool facing) {
    motion_.cancel();
    reset_text();
    if (layoutJob_) layoutJob_->stop.request_stop();
    layoutJob_.reset();
    sizes_.clear();
    rows_.clear();
    rowOptions_.reset();
    continuous_ = false;
    continuousTop_ = 0;
    back_.clear();
    forward_.clear();
    pendingLocation_.reset();
    clear_matches();
    marks_.clear();
    document_ = std::move(document);
    job_.reset();
    prefetch_.reset();
    if (hwnd_) KillTimer(hwnd_, renderTimer);
    bitmap_ = {};
    rendered_.reset();
    shownPage_.reset();
    cache_.clear();
    direction_ = 1;
    failed_ = false;
    left_ = top_ = verticalWheel_ = horizontalWheel_ = pageWheel_ = zoomWheel_ = 0;
    options_.fit = fit;
    options_.facing = facing;
    if (fit != PdfFit::manual) options_.zoom = 1;
    page_ = document_ ? static_cast<uint32_t>(std::clamp<size_t>(page, 1, pdf_pages(*document_)) - 1) : 0;
    if (facing) page_ -= page_ % 2;
    update();
    schedule(true);
}

void PdfView::change_page(size_t page) {
    if (!document_ || !page || page > pdf_pages(*document_)) return;
    if (facing() && page % 2 == 0) --page;
    pendingLocation_.reset();
    revealMatch_ = false;
    if (continuous_ready()) {
        const auto stride = facing() ? 2u : 1u;
        const auto& row = rows_[(page - 1) / stride];
        scroll_continuous(row.top - ui_.px(padding));
        return;
    }
    if (page == this->page()) return;
    reset_text();
    direction_ = page > this->page() ? 1 : -1;
    page_ = static_cast<uint32_t>(page - 1);
    rendered_.reset();
    failed_ = false;
    const auto* hit = cached(page_);
    if (!hit || !hit->bitmap) {
        const auto previous = std::find_if(cache_.begin(), cache_.end(),
            [&](const auto& entry) { return entry.page == page_ && entry.options.facing == facing() && entry.bitmap; });
        hit = previous == cache_.end() ? nullptr : &*previous;
    }
    if (hit) show_page(*hit);
    else PostMessageW(GetParent(hwnd_), pdf_view_changed, 0, 0);
    schedule(true);
}

PdfView::Location PdfView::location() const noexcept {
    const auto top = continuous_ready() ? continuousTop_ - rows_[page_ / (facing() ? 2 : 1)].top : top_;
    return {page_, left_, static_cast<int>(top)};
}

void PdfView::remember_location() {
    if (!document_) return;
    const auto current = location();
    if (back_.empty() || back_.back() != current) {
        if (back_.size() == 128) back_.erase(back_.begin());
        back_.push_back(current);
    }
    forward_.clear();
}

void PdfView::go_to(size_t page) {
    motion_.cancel();
    if (!document_ || !page || page > pdf_pages(*document_)) return;
    if (!facing() ? page != this->page() : (page - 1) / 2 != page_ / 2) remember_location();
    change_page(page);
}

void PdfView::restore_location(Location target) {
    change_page(size_t(target.page) + 1);
    if (continuous_ready()) {
        scroll_continuous(rows_[target.page / (facing() ? 2 : 1)].top + target.top);
        move(SB_HORZ, target.left);
    } else {
        pendingLocation_ = target;
        reveal_pending();
    }
}

void PdfView::navigate_history(bool forward) {
    auto& from = forward ? forward_ : back_;
    auto& to = forward ? back_ : forward_;
    const auto current = location();
    while (!from.empty() && from.back() == current) from.pop_back();
    if (from.empty()) return;
    const auto target = from.back();
    from.pop_back();
    to.push_back(current);
    restore_location(target);
}

size_t PdfView::last_page() const noexcept {
    return document_ ? std::min<size_t>(page() + facing(), pdf_pages(*document_)) : page();
}

bool PdfView::pending() const noexcept {
    if (continuous_ready()) return !cached(page_);
    return !failed_ && (!shownPage_ || *shownPage_ != page_);
}

const wchar_t* PdfView::text_notice() const noexcept {
    if (!textDrag_ || !textDrag_->moved || !document_) return nullptr;
    if (!pdf_copy_allowed(*document_)) return L"이 PDF는 텍스트 복사를 제한합니다";
    if (!textJob_) return nullptr;
    switch (textJob_->status[textDrag_->start.sheet].load(std::memory_order_relaxed)) {
    case PdfOcrStatus::recognizing: return L"이미지 텍스트를 인식하는 중…";
    case PdfOcrStatus::unavailable: return L"Windows OCR 언어가 설치되어 있지 않습니다";
    case PdfOcrStatus::empty: return L"이 페이지에서 인식된 글자가 없습니다";
    case PdfOcrStatus::failed: return L"이미지 텍스트 인식을 완료하지 못했습니다";
    default: return nullptr;
    }
}

void PdfView::step(int direction) {
    const size_t stride = facing() ? 2 : 1;
    if (direction < 0) change_page(page() > stride ? page() - stride : 1);
    else change_page(page() + stride);
}

void PdfView::set_facing(bool facing) {
    if (options_.facing == facing) return;
    reset_text();
    options_.facing = facing;
    if (continuous_ready()) {
        if (facing) page_ -= page_ % 2;
        rowOptions_.reset();
        update();
        schedule(true);
        return;
    }
    if (facing && page_ % 2) {
        change_page(page());
    } else {
        left_ = top_ = 0;
        failed_ = false;
        update();
        schedule(true);
    }
}

void PdfView::set_continuous(bool enabled) {
    motion_.cancel();
    if (!document_ || continuous_ == enabled) return;
    continuous_ = enabled;
    reset_text();
    if (!enabled) {
        rows_.clear();
        rowOptions_.reset();
        rendered_.reset();
        failed_ = false;
        left_ = top_ = 0;
        if (const auto* page = cached(page_); page && page->bitmap) show_page(*page);
    } else if (sizes_.empty() && !layoutJob_) {
        try {
            auto job = std::make_shared<LayoutJob>();
            std::thread([job, doc = document_, window = hwnd_] {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                try { job->sizes = read_pdf_layout(*doc, job->stop.get_token()); } catch (...) {}
                job->ready.store(true, std::memory_order_release);
                if (!job->stop.stop_requested()) PostMessageW(window, layoutReady, 0, 0);
            }).detach();
            layoutJob_ = std::move(job);
        } catch (...) { continuous_ = false; }
    }
    update();
    schedule(true);
}

void PdfView::finish_layout() {
    if (!layoutJob_ || !layoutJob_->ready.load(std::memory_order_acquire)) return;
    sizes_ = std::move(layoutJob_->sizes);
    layoutJob_.reset();
    if (sizes_.size() != pdf_pages(*document_)) { sizes_.clear(); continuous_ = false; }
    update();
    schedule(true);
}

void PdfView::set_fit(PdfFit fit, double zoom) {
    motion_.cancel();
    const auto previous = options_;
    options_.fit = fit;
    options_.zoom = std::clamp(zoom, 0.125, 5.0);
    if (options_ == previous) return;
    left_ = top_ = 0;
    failed_ = false;
    update();
    schedule();
}

void PdfView::zoom(int steps) {
    motion_.cancel();
    if (continuous_ready()) {
        const auto current = options_.fit == PdfFit::manual ? options_.zoom : percent() / 100.0;
        set_fit(PdfFit::manual, std::clamp(current * std::pow(1.2, steps), 0.125, 5.0));
        return;
    }
    const auto current = options_.fit == PdfFit::manual ? options_.zoom :
        bitmap_ ? pdf_scale(bitmap_->page, options_) * 96 / options_.dpi : 1;
    const auto zoom = std::clamp(current * std::pow(1.2, steps), 0.125, 5.0);
    RECT client{};
    GetClientRect(hwnd_, &client);
    const auto before = page_pixels();
    const auto center = [&](LONG page, LONG viewport, int offset) {
        if (page <= viewport || !page) return 0.5;
        return std::clamp((offset + viewport / 2.0 - ui_.px(padding)) / page, 0.0, 1.0);
    };
    const auto x = center(before.cx, client.right, left_);
    const auto y = center(before.cy, client.bottom, top_);
    set_fit(PdfFit::manual, zoom);
    const auto after = page_pixels();
    move(SB_HORZ, static_cast<int>(std::lround(x * after.cx - client.right / 2.0)) + ui_.px(padding));
    move(SB_VERT, static_cast<int>(std::lround(y * after.cy - client.bottom / 2.0)) + ui_.px(padding));
}

int PdfView::percent() const noexcept {
    if (continuous_ready() && options_.fit != PdfFit::manual) {
        const auto scale = double(rows_[page_ / (facing() ? 2 : 1)].height) /
            pdf_spread_size(sizes_[page_], facing() && page_ + 1 < sizes_.size() ? sizes_[page_ + 1] : PdfSize{}).height;
        return static_cast<int>(std::clamp(std::round(scale * 9600 / options_.dpi), 1.0, 10000.0));
    }
    if (options_.fit != PdfFit::manual && (!bitmap_ || shownPage_ != page_)) return 0;
    const auto zoom = options_.fit == PdfFit::manual ? options_.zoom :
        pdf_scale(bitmap_->page, options_) * 96 / options_.dpi;
    return static_cast<int>(std::clamp(std::round(zoom * 100), 1.0, 10000.0));
}

SIZE PdfView::page_pixels() const noexcept {
    if (!bitmap_) return {};
    const auto scale = pdf_scale(bitmap_->page, shownPage_ == page_ ? options_ : shownOptions_);
    const auto dimension = [scale](double dip) -> LONG {
        return static_cast<LONG>(std::clamp(std::round(dip * scale), 1.0, double(maxPagePixels)));
    };
    return {dimension(bitmap_->page.width), dimension(bitmap_->page.height)};
}

RECT PdfView::bitmap_bounds(RECT client) const noexcept {
    const auto page = page_pixels();
    const auto inset = ui_.px(padding);
    const auto x = std::max<LONG>(inset, (client.right - page.cx) / 2) - left_;
    const auto y = std::max<LONG>(inset, (client.bottom - page.cy) / 2) - top_;
    return {x, y, x + page.cx, y + page.cy};
}

RECT PdfView::sheet_bounds(unsigned sheet, RECT bounds) const noexcept {
    return sheet_bounds(*selection_bitmap(), sheet, bounds);
}

RECT PdfView::sheet_bounds(const PdfBitmap& bitmap, unsigned sheet, RECT bounds) noexcept {
    const auto& part = bitmap.sheets[sheet];
    const auto width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    const auto x = [&](int value) { return bounds.left + MulDiv(value, width, bitmap.width); };
    return {x(part.x), bounds.top, x(part.x + part.width),
            bounds.top + MulDiv(part.height, height, bitmap.height)};
}

const PdfBitmap* PdfView::selection_bitmap() const noexcept {
    if (continuous_ready()) {
        const auto* entry = visible_page(selectionPage_);
        return entry && entry->bitmap ? entry->bitmap.get() : nullptr;
    }
    return bitmap_.get();
}

RECT PdfView::selection_bitmap_bounds(RECT client) const noexcept {
    return continuous_ready() ? continuous_bounds(selectionPage_, client) : bitmap_bounds(client);
}

std::optional<uint32_t> PdfView::link_at(POINT point) const noexcept {
    RECT client{};
    GetClientRect(hwnd_, &client);
    const auto page = continuous_ready() ? page_at(continuousTop_ + point.y) : page_;
    const auto* visible = continuous_ready() ? visible_page(page) : nullptr;
    const auto* bitmap = continuous_ready() ? (visible ? visible->bitmap.get() : nullptr) :
        (shownPage_ == page_ ? bitmap_.get() : nullptr);
    if (!bitmap) return {};
    const auto bounds = continuous_ready() ? continuous_bounds(page, client) : bitmap_bounds(client);
    for (unsigned side = 0; side < bitmap->links.size(); ++side) {
        const auto sheet = sheet_bounds(*bitmap, side, bounds);
        for (const auto& link : bitmap->links[side]) {
            const auto rect = text_rect(link.box, sheet);
            if (PtInRect(&rect, point)) return link.page;
        }
    }
    return {};
}

std::optional<PdfView::TextPoint> PdfView::text_point(POINT point, bool clamp) const noexcept {
    const auto* bitmap = selection_bitmap();
    if (!bitmap || (!continuous_ready() &&
        (shownPage_ != page_ || (bitmap->sheets[1].width != 0) != (last_page() != page())))) return {};
    RECT client{};
    GetClientRect(hwnd_, &client);
    const auto bounds = selection_bitmap_bounds(client);
    auto sheet = sheet_bounds(0, bounds);
    unsigned side = 0;
    if (bitmap->sheets[1].width) {
        const auto right = sheet_bounds(1, bounds);
        if (point.x >= (sheet.right + right.left) / 2) { sheet = right; side = 1; }
    }
    if (IsRectEmpty(&sheet) || (!clamp && !PtInRect(&sheet, point))) return {};
    return TextPoint{side, MulDiv(std::clamp(point.x, sheet.left, sheet.right) - sheet.left,
                                  pdf_text_extent, sheet.right - sheet.left),
                           MulDiv(std::clamp(point.y, sheet.top, sheet.bottom) - sheet.top,
                                  pdf_text_extent, sheet.bottom - sheet.top)};
}

void PdfView::start_selection(POINT point) {
    const auto page = continuous_ready() ? page_at(continuousTop_ + point.y) : page_;
    if (selectionPage_ != page) reset_text();
    else clear_selection();
    selectionPage_ = page;
    const auto start = text_point(point, false);
    if (!start) return;
    textDrag_ = TextDrag{*start, *start, point, {}, false};
    SetCapture(hwnd_);
}

void PdfView::load_selection_text(unsigned firstSheet) {
    const auto* bitmap = selection_bitmap();
    if (!bitmap || !document_ || !pdf_copy_allowed(*document_)) return;
    auto job = std::make_shared<TextJob>();
    const auto count = bitmap->sheets[1].width ? 2u : 1u;
    std::thread([job, doc = document_, first = selectionPage_, firstSheet, count, window = hwnd_] {
        for (unsigned position = 0; position < count && !job->canceled.load(std::memory_order_relaxed); ++position) {
            const unsigned side = (position + firstSheet) % count;
            try {
                auto& text = job->pages[side];
                text = read_pdf_text(*doc, first + side);
                if (!job->canceled.load(std::memory_order_relaxed) && std::none_of(text.begin(), text.end(),
                    [](const auto& ch) { return ch.unicode && ch.box.visible(); })) {
                    job->status[side].store(PdfOcrStatus::recognizing, std::memory_order_relaxed);
                    PostMessageW(window, textReady, 0, 0);
                    job->status[side].store(recognize_pdf_page(*doc, first + side, text), std::memory_order_relaxed);
                }
                if (!job->canceled.load(std::memory_order_relaxed)) job->lines[side] = text_lines(text);
            } catch (...) {
                job->status[side].store(PdfOcrStatus::failed, std::memory_order_relaxed);
            }
        }
        job->ready.store(true, std::memory_order_release);
        if (!job->canceled.load(std::memory_order_relaxed)) PostMessageW(window, textReady, 0, 0);
    }).detach();
    textJob_ = std::move(job);
}

void PdfView::extend_selection(POINT point) {
    if (!textDrag_) return;
    const auto end = text_point(point, true);
    if (!end) return;
    auto& drag = *textDrag_;
    const bool wasMoved = drag.moved;
    drag.end = *end;
    drag.moved = drag.moved || std::abs(point.x - drag.origin.x) >= ui_.px(2) ||
                              std::abs(point.y - drag.origin.y) >= ui_.px(2);
    if (drag.moved && !wasMoved) {
        if (!textJob_) load_selection_text(drag.start.sheet);
        PostMessageW(GetParent(hwnd_), pdf_view_changed, 0, 0);
    }
    update_selection();
}

void PdfView::update_selection() {
    if (!textDrag_ || !textDrag_->moved || !textJob_ || !textJob_->ready.load(std::memory_order_acquire) ||
        !selection_bitmap()) return;
    RECT client{};
    GetClientRect(hwnd_, &client);
    const auto bounds = selection_bitmap_bounds(client);
    const auto nearest = [&](TextPoint point, double limit) {
        const auto sheet = sheet_bounds(point.sheet, bounds);
        const double sx = (sheet.right - sheet.left) / double(pdf_text_extent);
        const double sy = (sheet.bottom - sheet.top) / double(pdf_text_extent);
        const auto& chars = textJob_->pages[point.sheet];
        int found = -1;
        double best = limit * limit;
        double bestCenter = 0;
        for (int i = 0; i < static_cast<int>(chars.size()); ++i) {
            const auto& [code, loose, tight] = chars[i];
            const auto box = tight.visible() ? tight : loose;
            if (!box.visible() || !code || text_space(code)) continue;
            const auto dx = std::max({0, box.left - point.x, point.x - box.right}) * sx;
            const auto dy = std::max({0, box.top - point.y, point.y - box.bottom}) * sy;
            const auto distance = dx * dx + dy * dy;
            if (distance > best) continue;
            const auto centerX = ((box.left + box.right) / 2.0 - point.x) * sx;
            const auto centerY = ((box.top + box.bottom) / 2.0 - point.y) * sy;
            const auto center = centerX * centerX + centerY * centerY;
            if (found < 0 || distance < best || center < bestCenter) { best = distance; bestCenter = center; found = i; }
        }
        return found;
    };
    auto& drag = *textDrag_;
    if (!drag.anchor) drag.anchor = nearest(drag.start, ui_.px(5));
    if (*drag.anchor < 0) return;
    const auto end = nearest(drag.end, double(maxPagePixels));
    if (end < 0) return;
    const auto first = std::min(std::pair{drag.start.sheet, *drag.anchor}, std::pair{drag.end.sheet, end});
    const auto last = std::max(std::pair{drag.start.sheet, *drag.anchor}, std::pair{drag.end.sheet, end});
    decltype(selectedText_) next{};
    if (first.first == last.first) next[first.first] = visual_ranges(textJob_->lines[first.first], first.second, last.second);
    else {
        next[first.first].emplace_back(first.second, static_cast<int>(textJob_->pages[first.first].size()));
        next[last.first].emplace_back(0, last.second + 1);
    }
    if (next == selectedText_) return;
    const auto old = selection_bounds();
    selectedText_ = std::move(next);
    for (unsigned side = 0; side < selectedText_.size(); ++side) {
        auto& rects = selectionBoxes_[side];
        rects.clear();
        for (const auto& [begin, finish] : selectedText_[side])
            for (auto i = begin; i < finish; ++i) append_pdf_text_box(rects, textJob_->pages[side][i].box);
    }
    const auto now = selection_bounds();
    RECT changed{};
    if (UnionRect(&changed, &old, &now)) InvalidateRect(hwnd_, &changed, FALSE);
}

RECT PdfView::selection_bounds() const noexcept {
    RECT result{};
    if (!selection_bitmap()) return result;
    RECT client{};
    GetClientRect(hwnd_, &client);
    const auto bounds = selection_bitmap_bounds(client);
    for (unsigned side = 0; side < selectionBoxes_.size(); ++side) {
        if (selectionBoxes_[side].empty()) continue;
        const auto sheet = sheet_bounds(side, bounds);
        for (const auto box : selectionBoxes_[side]) {
            const auto rect = text_rect(box, sheet);
            UnionRect(&result, &result, &rect);
        }
    }
    return result;
}

void PdfView::clear_selection() {
    const bool hadNotice = text_notice() != nullptr;
    const auto old = selection_bounds();
    if (textDrag_ && GetCapture() == hwnd_) ReleaseCapture();
    textDrag_.reset();
    for (auto& ranges : selectedText_) ranges.clear();
    for (auto& boxes : selectionBoxes_) boxes.clear();
    if (!IsRectEmpty(&old)) InvalidateRect(hwnd_, &old, FALSE);
    if (hadNotice) PostMessageW(GetParent(hwnd_), pdf_view_changed, 0, 0);
}

void PdfView::reset_text() {
    clear_selection();
    if (textJob_) textJob_->canceled.store(true, std::memory_order_relaxed);
    textJob_.reset();
}

void PdfView::copy_selection() const {
    if (!textJob_ || !textJob_->ready.load(std::memory_order_acquire)) return;
    std::wstring text;
    for (unsigned side = 0; side < selectedText_.size(); ++side) {
        for (const auto& [begin, end] : selectedText_[side]) {
            while (!text.empty() && std::iswspace(text.back())) text.pop_back();
            if (!text.empty()) text += L"\r\n";
            for (auto i = begin; i < end; ++i) {
                const auto& character = textJob_->pages[side][i];
                const auto code = character.unicode;
                if (!character.box.visible() && code != '\r' && code != '\n' && code != ' ' && code != '\t') continue;
                append_pdf_character(text, code);
            }
        }
    }
    if (!text.empty()) (void)ui::copy_text(hwnd_, text);
}

std::vector<PdfMark> PdfView::selection_marks(unsigned color) const {
    std::vector<PdfMark> marks;
    for (unsigned side = 0; side < selectionBoxes_.size(); ++side)
        for (const auto box : selectionBoxes_[side]) marks.push_back({selectionPage_ + side, color, box});
    return marks;
}

void PdfView::set_marks(std::vector<PdfMark> marks) {
    marks_ = std::move(marks);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void PdfView::append_matches(std::vector<PdfMatch> matches) {
    matches_.insert(matches_.end(), std::make_move_iterator(matches.begin()), std::make_move_iterator(matches.end()));
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void PdfView::clear_matches() {
    if (!matches_.empty()) InvalidateRect(hwnd_, nullptr, FALSE);
    matches_.clear();
    activeMatch_.reset();
    revealMatch_ = false;
}

void PdfView::reveal_match(size_t index, bool remember) {
    if (index >= matches_.size()) return;
    if (remember) remember_location();
    activeMatch_ = index;
    change_page(size_t(matches_[index].page) + 1);
    revealMatch_ = true;
    reveal_pending();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void PdfView::reveal_pending() {
    if (pendingLocation_ && shownPage_ == page_) {
        const auto target = *pendingLocation_;
        pendingLocation_.reset();
        move(SB_HORZ, target.left);
        move(SB_VERT, target.top);
    }
    if (!revealMatch_ || !activeMatch_) return;
    const auto& match = matches_[*activeMatch_];
    const auto page = facing() ? match.page - match.page % 2 : match.page;
    const auto side = match.page - page;
    const auto* entry = continuous_ready() ? cached(page) : nullptr;
    const auto* bitmap = continuous_ready() ? (entry ? entry->bitmap.get() : nullptr) :
        (shownPage_ == page ? bitmap_.get() : nullptr);
    if (!bitmap || !bitmap->sheets[side].width) return;
    RECT client{};
    GetClientRect(hwnd_, &client);
    const auto bounds = continuous_ready() ? continuous_bounds(page, client) : bitmap_bounds(client);
    const auto rect = text_rect(match.boxes.front(), sheet_bounds(*bitmap, side, bounds));
    revealMatch_ = false;
    if (rect.left < 0 || rect.right > client.right) move(SB_HORZ, left_ + rect.left - client.right / 4);
    if (rect.top < 0 || rect.bottom > client.bottom) {
        if (continuous_ready()) scroll_continuous(continuousTop_ + rect.top - client.bottom / 3);
        else move(SB_VERT, top_ + rect.top - client.bottom / 3);
    }
}

void PdfView::update() {
    if (!hwnd_ || updating_) return;
    updating_ = true;
    RECT client{};
    GetClientRect(hwnd_, &client);
    const auto inset = ui_.px(padding) * 2;
    options_.viewport = {double(std::max(1L, client.right - inset)), double(std::max(1L, client.bottom - inset))};
    options_.dpi = ui_.dpi();
    if (continuous_ && !sizes_.empty()) {
        update_continuous(client);
        updating_ = false;
        return;
    }
    if (shownPage_ == page_) shownOptions_ = options_;
    const auto page = page_pixels();
    const auto bar = [&](int id, int length, int visible, int current) {
        SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL, 0,
                        std::max(0, length - 1), static_cast<UINT>(std::max(1, visible)), current, 0};
        return SetScrollInfo(hwnd_, id, &info, TRUE);
    };
    left_ = bar(SB_HORZ, page.cx + inset, client.right, left_);
    top_ = bar(SB_VERT, page.cy + inset, client.bottom, top_);
    updating_ = false;
    InvalidateRect(hwnd_, nullptr, FALSE);
    PostMessageW(GetParent(hwnd_), pdf_view_changed, 0, 0);
}

uint32_t PdfView::page_at(int64_t offset) const noexcept {
    const auto row = std::upper_bound(rows_.begin(), rows_.end(), offset,
        [](int64_t y, const PageRow& entry) { return y < entry.top; });
    return static_cast<uint32_t>(std::max<ptrdiff_t>(0, row - rows_.begin() - 1)) * (facing() ? 2 : 1);
}

RECT PdfView::continuous_bounds(uint32_t page, RECT client) const noexcept {
    const auto& row = rows_[page / (facing() ? 2 : 1)];
    const auto x = std::max<LONG>(ui_.px(padding), (client.right - row.width) / 2) - left_;
    const auto y = static_cast<LONG>(std::clamp<int64_t>(row.top - continuousTop_, -maxPagePixels, maxPagePixels));
    return {x, y, x + row.width, y + row.height};
}

double PdfView::scroll_unit(RECT client) const noexcept {
    return std::max(1.0, double(scroll_limit(client) + client.bottom) / maxPagePixels);
}

int64_t PdfView::scroll_limit(RECT client) const noexcept {
    return std::max(continuousExtent_ - client.bottom, rows_.back().top - ui_.px(padding));
}

void PdfView::update_continuous(RECT client) {
    const auto stride = facing() ? 2u : 1u;
    if (!rowOptions_ || *rowOptions_ != options_ || rowOptions_->dpi != options_.dpi) {
        const bool keepOffset = rowOptions_ && rowOptions_->facing == options_.facing && !rows_.empty();
        const double fraction = keepOffset ? std::clamp(double(continuousTop_ - rows_[page_ / stride].top) /
                                                        rows_[page_ / stride].height, 0.0, 1.0) : 0.0;
        rows_.clear();
        rows_.reserve((sizes_.size() + stride - 1) / stride);
        int64_t start = ui_.px(padding);
        continuousWidth_ = 0;
        const auto dimension = [](double value) {
            return static_cast<LONG>(std::clamp(std::round(value), 1.0, double(maxPagePixels)));
        };
        for (size_t page = 0; page < sizes_.size(); page += stride) {
            const auto paper = pdf_spread_size(sizes_[page], stride == 2 && page + 1 < sizes_.size() ? sizes_[page + 1] : PdfSize{});
            const auto scale = pdf_scale(paper, options_);
            const auto width = dimension(paper.width * scale);
            const auto height = dimension(paper.height * scale);
            rows_.push_back({start, width, height});
            start += int64_t(height) + ui_.px(padding);
            continuousWidth_ = std::max(continuousWidth_, width);
        }
        continuousExtent_ = start;
        const auto& anchor = rows_[page_ / stride];
        continuousTop_ = anchor.top - ui_.px(padding) + static_cast<int64_t>(fraction * anchor.height);
        rowOptions_ = options_;
    }
    const auto unit = scroll_unit(client);
    continuousTop_ = std::clamp<int64_t>(continuousTop_, 0, scroll_limit(client));
    SCROLLINFO vertical{sizeof(SCROLLINFO), SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL, 0,
                        std::max(0, static_cast<int>(std::ceil((scroll_limit(client) + client.bottom) / unit)) - 1),
                        static_cast<UINT>(std::max(1.0, std::ceil(client.bottom / unit))),
                        static_cast<int>(std::lround(continuousTop_ / unit))};
    SetScrollInfo(hwnd_, SB_VERT, &vertical, TRUE);
    SCROLLINFO horizontal{sizeof(SCROLLINFO), SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL, 0,
                          continuousWidth_ + ui_.px(padding) * 2 - 1, static_cast<UINT>(std::max(1L, client.right)), left_};
    left_ = SetScrollInfo(hwnd_, SB_HORZ, &horizontal, TRUE);
    page_ = page_at(continuousTop_ + ui_.px(padding));
    failed_ = false;
    InvalidateRect(hwnd_, nullptr, FALSE);
    PostMessageW(GetParent(hwnd_), pdf_view_changed, 0, 0);
}

void PdfView::scroll_continuous(int64_t position) {
    RECT client{};
    GetClientRect(hwnd_, &client);
    const auto next = std::clamp<int64_t>(position, 0, scroll_limit(client));
    if (next == continuousTop_) return;
    direction_ = next > continuousTop_ ? 1 : -1;
    continuousTop_ = next;
    update_continuous(client);
    schedule(true);
}

const PdfView::CachedPage* PdfView::cached(uint32_t page, bool full) const {
    for (const auto& entry : cache_) {
        if (entry.page == page && entry.options == options_ && (!full || (!entry.preview && entry.bitmap)))
            return &entry;
    }
    return nullptr;
}

const PdfView::CachedPage* PdfView::visible_page(uint32_t page) const {
    if (const auto* exact = cached(page); exact && exact->bitmap) return exact;
    const auto previous = std::find_if(cache_.begin(), cache_.end(), [&](const auto& entry) {
        return entry.page == page && entry.options.facing == facing() && entry.bitmap;
    });
    return previous == cache_.end() ? nullptr : &*previous;
}

void PdfView::remember(CachedPage page) {
    if ((!page.bitmap || page.preview) && std::any_of(cache_.begin(), cache_.end(), [&](const auto& item) {
        return item.page == page.page && item.options == page.options && item.bitmap && !item.preview;
    })) return;
    std::erase_if(cache_, [&](const auto& item) { return item.page == page.page && item.options == page.options; });
    cache_.push_front(std::move(page));
    size_t bytes = 0;
    for (const auto& entry : cache_) if (entry.bitmap) bytes += entry.bitmap->pixels.size();
    constexpr size_t limit = 72 * 1024 * 1024;
    while (cache_.size() > (continuous_ready() ? 160u : 8u) ||
           (cache_.size() > (continuous_ready() ? 4u : 1u) && bytes > limit)) {
        if (cache_.back().bitmap) bytes -= cache_.back().bitmap->pixels.size();
        cache_.pop_back();
    }
}

void PdfView::show_page(const CachedPage& page) {
    if (shownPage_ != page.page) left_ = top_ = 0;
    bitmap_ = page.bitmap;
    shownPage_ = page.page;
    shownOptions_ = options_;
    rendered_ = !page.preview && page.options == options_ ? std::optional(options_) : std::nullopt;
    failed_ = false;
    update();
    reveal_pending();
}

void PdfView::schedule(bool immediate) {
    if (!document_ || !hwnd_) return;
    if (immediate) render();
    else SetTimer(hwnd_, renderTimer, 16, nullptr);
}

void PdfView::finish_render(std::shared_ptr<Job>& slot) {
    if (!slot || !slot->ready.load(std::memory_order_acquire)) return;
    auto done = std::move(slot);
    auto result = done->bitmap ? std::make_shared<PdfBitmap>(std::move(*done->bitmap)) : nullptr;
    bool preview = done->preview;
    if (preview && result) {
        const auto scale = pdf_scale(result->page, done->options);
        preview = result->width + 1.0 < result->page.width * scale ||
                  result->height + 1.0 < result->page.height * scale;
    }
    const CachedPage entry{std::move(result), done->options, done->page, preview};
    if (continuous_ready()) {
        if (entry.options == options_) {
            const auto* previous = cached(entry.page);
            if (!entry.bitmap && previous && previous->bitmap && !entry.preview)
                remember({previous->bitmap, entry.options, entry.page, false});
            else remember(entry);
            InvalidateRect(hwnd_, nullptr, FALSE);
            reveal_pending();
        }
        return;
    }
    if (entry.bitmap || done->preview) remember(entry);
    if (entry.page != page_ || entry.options.facing != facing()) return;
    if (entry.bitmap && (shownPage_ != page_ ||
        (entry.options == options_ && (!entry.preview || !rendered_ || *rendered_ != options_)))) show_page(entry);
    else if (!entry.bitmap && !done->preview && entry.options == options_) {
        failed_ = true;
        update();
    }
}

void PdfView::start_render(uint32_t page, bool preview, std::shared_ptr<Job>& slot) {
    try {
        auto job = std::make_shared<Job>();
        job->page = page;
        job->options = options_;
        job->preview = preview;
        std::thread([job, doc = document_, window = hwnd_] {
            if (job->preview) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            try { job->bitmap = render_pdf(*doc, job->page, job->options, job->preview); } catch (...) {}
            job->ready.store(true, std::memory_order_release);
            PostMessageW(window, renderReady, 0, 0);
        }).detach();
        slot = std::move(job);
        SetTimer(hwnd_, renderTimer, 16, nullptr);
    } catch (...) {
        if (preview || continuous_ready()) remember({nullptr, options_, page, preview});
        else { failed_ = true; update(); }
    }
}

void PdfView::render() {
    if (!document_) { KillTimer(hwnd_, renderTimer); return; }
    finish_render(job_);
    finish_render(prefetch_);
    if (continuous_ready()) {
        render_continuous();
        if (!job_ && !prefetch_) KillTimer(hwnd_, renderTimer);
        return;
    }
    if ((!rendered_ || *rendered_ != options_) && !failed_) {
        if (const auto* hit = cached(page_, true)) show_page(*hit);
    }
    if (!failed_ && (!rendered_ || *rendered_ != options_)) {
        const bool matchingPrefetch = prefetch_ && prefetch_->page == page_ && prefetch_->options == options_;
        if (!job_ && !matchingPrefetch) start_render(page_, false, job_);
    } else if (!job_ && !prefetch_) {
        for (const auto step : {direction_, -direction_}) {
            const auto candidate = int64_t(page_) + step * (facing() ? 2 : 1);
            if (candidate >= 0 && candidate < pdf_pages(*document_) && !cached(static_cast<uint32_t>(candidate))) {
                start_render(static_cast<uint32_t>(candidate), true, prefetch_);
                break;
            }
        }
    }
    if (!job_ && !prefetch_) KillTimer(hwnd_, renderTimer);
}

void PdfView::render_continuous() {
    if (job_ || prefetch_) return;
    RECT client{};
    GetClientRect(hwnd_, &client);
    const auto stride = facing() ? 2u : 1u;
    auto first = page_at(continuousTop_);
    const auto end = std::min(rows_.size(), size_t(page_at(continuousTop_ + client.bottom) / stride) + 1);
    if (first / stride + 1 < end && rows_[first / stride].top + rows_[first / stride].height <= continuousTop_)
        first += stride;
    const auto needs_render = [&](uint32_t page) {
        const auto* entry = cached(page);
        return !entry || (entry->preview && entry->bitmap);
    };
    if (page_ / stride < end && needs_render(page_)) {
        start_render(page_, false, job_);
        return;
    }
    for (size_t row = first / stride; row < end; ++row) {
        const auto page = static_cast<uint32_t>(row * stride);
        if (needs_render(page)) {
            start_render(page, false, job_);
            return;
        }
    }
    const auto adjacent = direction_ > 0 ? int64_t(end) : int64_t(first / stride) - 1;
    if (adjacent >= 0 && adjacent < static_cast<int64_t>(rows_.size())) {
        const auto page = static_cast<uint32_t>(adjacent * stride);
        if (!cached(page)) start_render(page, true, prefetch_);
    }
}

void PdfView::paint(HDC dc, RECT area) {
    const auto& color = ui_.colors();
    ui::fill(dc, area, color.canvas);
    RECT clip{};
    if (GetClipBox(dc, &clip) == ERROR) return;
    if (continuous_ready()) {
        const auto stride = facing() ? 2u : 1u;
        auto page = page_at(continuousTop_ + clip.top);
        for (; page / stride < rows_.size(); page += stride) {
            const auto bounds = continuous_bounds(page, area);
            if (bounds.top >= clip.bottom) break;
            const auto* entry = visible_page(page);
            if (entry && entry->bitmap) paint_bitmap(dc, *entry->bitmap, page, bounds, clip);
            else {
                RECT visible{};
                if (IntersectRect(&visible, &bounds, &clip)) ui::fill(dc, visible, RGB(255, 255, 255));
            }
        }
        return;
    }
    if (!bitmap_) {
        ui_.text(dc, area, failed_ ? L"PDF 페이지를 표시할 수 없습니다." : L"PDF 페이지를 읽는 중…",
                 ui::Type::body, color.muted, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
        return;
    }
    paint_bitmap(dc, *bitmap_, shownPage_.value_or(page_), bitmap_bounds(area), clip);
}

void PdfView::paint_bitmap(HDC dc, const PdfBitmap& bitmap, uint32_t pageIndex, RECT bounds, RECT clip) {
    const auto& color = ui_.colors();
    const auto x = bounds.left, y = bounds.top;
    const SIZE page{bounds.right - x, bounds.bottom - y};
    RECT intersection{};
    if (!IntersectRect(&intersection, &bounds, &clip)) return;
    const auto destX = [&](int value) { return x + MulDiv(value, page.cx, bitmap.width); };
    const auto destY = [&](int value) { return y + MulDiv(value, page.cy, bitmap.height); };
    BITMAPINFO info{};
    auto& header = info.bmiHeader;
    header.biSize = sizeof(header);
    header.biWidth = static_cast<LONG>(bitmap.width);
    header.biHeight = -static_cast<LONG>(bitmap.height);
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    if (page.cx != static_cast<LONG>(bitmap.width) || page.cy != static_cast<LONG>(bitmap.height))
        SetStretchBltMode(dc, HALFTONE);
    // Keep the same image transform for full paints, scrolling, and selection updates.
    // The DC clip limits output to the visible or invalidated region.
    StretchDIBits(dc, x, y, page.cx, page.cy, 0, 0, bitmap.width, bitmap.height,
                  bitmap.pixels.data(), &info, DIB_RGB_COLORS, SRCCOPY);
    if (bitmap.sheets[1].width) {
        const auto& left = bitmap.sheets[0];
        const auto& right = bitmap.sheets[1];
        ui::fill(dc, {destX(left.width), y, destX(right.x), y + page.cy}, color.canvas);
        for (const auto& sheet : bitmap.sheets) {
            const auto l = destX(sheet.x), r = destX(sheet.x + sheet.width);
            const auto b = destY(sheet.height);
            ui::fill(dc, {l, b, r, y + page.cy}, color.canvas);
        }
        for (const auto& sheet : bitmap.sheets)
            ui::frame(dc, {destX(sheet.x) - 1, y - 1, destX(sheet.x + sheet.width) + 1,
                          destY(sheet.height) + 1}, color.line, 1);
    } else {
        ui::frame(dc, {x - 1, y - 1, x + page.cx + 1, y + page.cy + 1}, color.line, 1);
    }
    paint_overlays(dc, bitmap, pageIndex, bounds, clip);
}

void PdfView::paint_overlays(HDC dc, const PdfBitmap& bitmap, uint32_t page, RECT bounds, RECT clip) const {
    const auto last = page + (bitmap.sheets[1].width != 0);
    const auto mark = std::lower_bound(marks_.begin(), marks_.end(), page,
        [](const PdfMark& entry, uint32_t first) { return entry.page < first; });
    const auto match = std::lower_bound(matches_.begin(), matches_.end(), page,
        [](const PdfMatch& entry, uint32_t first) { return entry.page < first; });
    const bool selection = selectionPage_ == page && (!selectionBoxes_[0].empty() || !selectionBoxes_[1].empty());
    if ((!selection) && (mark == marks_.end() || mark->page > last) &&
                        (match == matches_.end() || match->page > last)) return;
    const auto source = CreateCompatibleDC(dc);
    if (!source) return;
    const auto pixel = CreateCompatibleBitmap(dc, 1, 1);
    if (pixel) {
        const auto old = SelectObject(source, pixel);
        COLORREF previous = CLR_INVALID;
        const auto draw = [&](unsigned side, PdfTextBox box, COLORREF color, BYTE opacity) {
            const auto rect = text_rect(box, sheet_bounds(bitmap, side, bounds));
            RECT visible{};
            if (!IntersectRect(&visible, &rect, &clip)) return;
            if (color != previous) { SetPixelV(source, 0, 0, color); previous = color; }
            const BLENDFUNCTION blend{AC_SRC_OVER, 0, opacity, 0};
            AlphaBlend(dc, visible.left, visible.top, visible.right - visible.left, visible.bottom - visible.top,
                       source, 0, 0, 1, 1, blend);
        };
        for (auto it = mark; it != marks_.end() && it->page <= last; ++it)
            draw(it->page - page, it->box, ui::annotation_color(it->color), 112);
        for (auto it = match; it != matches_.end() && it->page <= last; ++it) {
            const bool active = activeMatch_ && size_t(it - matches_.begin()) == *activeMatch_;
            for (const auto box : it->boxes)
                draw(it->page - page, box, active ? RGB(255, 133, 25) : RGB(255, 213, 53), active ? 156 : 103);
        }
        if (selection)
            for (unsigned side = 0; side < selectionBoxes_.size(); ++side)
                for (const auto box : selectionBoxes_[side]) draw(side, box, ui_.colors().accent, 92);
        SelectObject(source, old);
        DeleteObject(pixel);
    }
    DeleteDC(source);
}

void PdfView::move(int bar, int position) {
    if (bar == SB_VERT && continuous_ready()) {
        RECT client{};
        GetClientRect(hwnd_, &client);
        scroll_continuous(std::llround(position * scroll_unit(client)));
        return;
    }
    SCROLLINFO info{sizeof(info), SIF_POS, 0, 0, 0, position};
    auto& offset = bar == SB_HORZ ? left_ : top_;
    const auto previous = offset;
    offset = SetScrollInfo(hwnd_, bar, &info, TRUE);
    if (offset != previous) InvalidateRect(hwnd_, nullptr, FALSE);
}

void PdfView::scroll(int bar, unsigned action) {
    SCROLLINFO info{sizeof(info), SIF_ALL};
    if (!GetScrollInfo(hwnd_, bar, &info)) return;
    switch (action) {
    case SB_LINEUP: move(bar, info.nPos - ui_.px(36)); break;
    case SB_LINEDOWN: move(bar, info.nPos + ui_.px(36)); break;
    case SB_PAGEUP: move(bar, info.nPos - static_cast<int>(info.nPage)); break;
    case SB_PAGEDOWN: move(bar, info.nPos + static_cast<int>(info.nPage)); break;
    case SB_THUMBTRACK: move(bar, ui::scroll_track_position(hwnd_,bar,info)); break;
    case SB_TOP: move(bar, 0); break;
    case SB_BOTTOM: move(bar, info.nMax); break;
    }
}

void PdfView::scroll_pixels(int delta) {
    if (!delta) return;
    if (continuous_ready()) scroll_continuous(continuousTop_ + delta);
    else move(SB_VERT, top_ + delta);
}

void PdfView::wheel(int delta, bool horizontal, bool control) {
    const auto accumulate = [](int amount, int& remainder) {
        const auto total = amount + remainder;
        remainder = total % WHEEL_DELTA;
        return total / WHEEL_DELTA;
    };
    if (control) {
        if (const auto steps = accumulate(delta, zoomWheel_)) zoom(steps);
        return;
    }
    const auto distance = delta * ui_.px(72);
    if (horizontal) {
        if (const auto pixels = accumulate(distance, horizontalWheel_)) move(SB_HORZ, left_ + pixels);
        return;
    }
    if (!continuous_ready()) {
        if (!bitmap_ || shownPage_ != page_) return;
        RECT client{};
        GetClientRect(hwnd_, &client);
        if (page_pixels().cy + ui_.px(padding) * 2 <= client.bottom) {
            if (const auto steps = accumulate(delta, pageWheel_)) step(steps > 0 ? -1 : 1);
            return;
        }
    }
    const int pixels = -accumulate(distance, verticalWheel_);
    scroll_pixels(smoothScroll_ ? motion_.start(hwnd_, pixels) : pixels);
}

LRESULT PdfView::message(UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_VSCROLL || message == WM_KEYDOWN || message == WM_LBUTTONDOWN ||
        message == WM_SHOWWINDOW || message == WM_SIZE) motion_.cancel();
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const auto dc = BeginPaint(hwnd_, &ps);
        RECT area{};
        GetClientRect(hwnd_, &area);
        HDC buffer{};
        const auto painting = BeginBufferedPaint(dc, &ps.rcPaint, BPBF_COMPATIBLEBITMAP, nullptr, &buffer);
        const auto target = painting ? buffer : dc;
        IntersectClipRect(target, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right, ps.rcPaint.bottom);
        paint(target, area);
        if (painting) EndBufferedPaint(painting, TRUE);
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: update(); schedule(); return 0;
    case WM_TIMER:
        if (wp == renderTimer) render();
        return 0;
    case WheelScroll::frame:
        scroll_pixels(motion_.advance(wp));
        return 0;
    case renderReady: render(); return 0;
    case textReady:
        update_selection();
        PostMessageW(GetParent(hwnd_), pdf_view_changed, 0, 0);
        return 0;
    case layoutReady: finish_layout(); return 0;
    case WM_HSCROLL: scroll(SB_HORZ, LOWORD(wp)); return 0;
    case WM_VSCROLL: scroll(SB_VERT, LOWORD(wp)); return 0;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        wheel(GET_WHEEL_DELTA_WPARAM(wp), message == WM_MOUSEHWHEEL, (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) != 0);
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd_);
        start_selection({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        return 0;
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP:
        if (textDrag_ && GetCapture() == hwnd_) {
            const POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            extend_selection(point);
            if (message == WM_LBUTTONUP) {
                const auto link = !textDrag_->moved ? link_at(point) : std::optional<uint32_t>{};
                ReleaseCapture();
                if (link) go_to(size_t(*link) + 1);
            }
        }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT point{};
            GetCursorPos(&point);
            ScreenToClient(hwnd_, &point);
            if (link_at(point)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            if (const auto text = text_point(point, false);
                text && document_ && pdf_copy_allowed(*document_) &&
                        (!textJob_ || !textJob_->ready.load(std::memory_order_acquire) ||
                         !textJob_->pages[text->sheet].empty())) {
                SetCursor(LoadCursorW(nullptr, IDC_IBEAM));
                return TRUE;
            }
        }
        break;
    case WM_CONTEXTMENU:
        if (!selectionBoxes_[0].empty() || !selectionBoxes_[1].empty()) {
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (point.x == -1 && point.y == -1) {
                const auto rect = selection_bounds();
                point = {rect.left, rect.bottom};
                ClientToScreen(hwnd_, &point);
            }
            if (const auto menu = CreatePopupMenu()) {
                AppendMenuW(menu, MF_STRING, 1, L"복사\tCtrl+C");
                const auto command = ui::track_popup_menu(ui_, menu, TPM_LEFTALIGN, point.x, point.y, hwnd_);
                DestroyMenu(menu);
                if (command == 1) copy_selection();
            }
        }
        return 0;
    case WM_COPY: copy_selection(); return 0;
    case WM_GETDLGCODE: return DLGC_WANTARROWS;
    case WM_KEYDOWN:
        switch (wp) {
        case 'C': if (GetKeyState(VK_CONTROL) < 0) { copy_selection(); return 0; } break;
        case VK_ESCAPE: clear_selection(); return 0;
        case VK_LEFT: step(-1); return 0;
        case VK_RIGHT: step(1); return 0;
        case VK_UP: scroll(SB_VERT, SB_LINEUP); return 0;
        case VK_DOWN: scroll(SB_VERT, SB_LINEDOWN); return 0;
        }
        break;
    case WM_NCDESTROY:
        motion_.cancel();
        reset_text();
        if (layoutJob_) layoutJob_->stop.request_stop();
        KillTimer(hwnd_, renderTimer);
        job_.reset();
        prefetch_.reset();
        break;
    }
    return DefWindowProcW(hwnd_, message, wp, lp);
}

LRESULT CALLBACK PdfView::procedure(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<PdfView*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        self = static_cast<PdfView*>(reinterpret_cast<const CREATESTRUCTW*>(lp)->lpCreateParams);
        self->hwnd_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, message, wp, lp);
    try { return self->message(message, wp, lp); }
    catch (...) {
        if (message == WM_PAINT) ValidateRect(window, nullptr);
        if (message == WM_TIMER) {
            KillTimer(window, renderTimer);
            self->failed_ = true;
            self->update();
        }
        return 0;
    }
}
} // namespace fw3::text
