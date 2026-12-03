#include "subtitles.hpp"
#include "embedded_subtitles.hpp"

#include <ass/ass.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <utility>

namespace fw3::media {
namespace {

ASS_Library* create_library() {
    auto* library = ass_library_init();
    if (library) {
        ass_set_extract_fonts(library, 1);
        ass_set_message_cb(library, [](int, const char*, va_list, void*) {}, nullptr);
    }
    return library;
}

ASS_Renderer* create_renderer(ASS_Library* library) {
    auto* renderer = ass_renderer_init(library);
    if (renderer) ass_set_fonts(renderer, nullptr, "Segoe UI", ASS_FONTPROVIDER_AUTODETECT, nullptr, 0);
    return renderer;
}

UINT cue_delay(std::int64_t target, double milliseconds, double rate) noexcept {
    return static_cast<UINT>(std::clamp(std::ceil((static_cast<double>(target) - milliseconds) / rate),
        static_cast<double>(USER_TIMER_MINIMUM), static_cast<double>(USER_TIMER_MAXIMUM)));
}

void blend_image(DWORD* pixels, int pitch, const RECT& bounds, const ASS_Image& image) {
    const LONG left = std::max<LONG>(bounds.left, image.dst_x);
    const LONG top = std::max<LONG>(bounds.top, image.dst_y);
    const LONG right = std::min<LONG>(bounds.right, image.dst_x + image.w);
    const LONG bottom = std::min<LONG>(bounds.bottom, image.dst_y + image.h);
    const unsigned opacity = 255 - (image.color & 255);
    const unsigned blue = (image.color >> 8) & 255;
    const unsigned green = (image.color >> 16) & 255;
    const unsigned red = image.color >> 24;
    for (LONG y = top; y < bottom; ++y) {
        auto* out = pixels + static_cast<size_t>(y - bounds.top) * pitch;
        const auto* glyph = image.bitmap + static_cast<size_t>(y - image.dst_y) * image.stride;
        for (LONG x = left; x < right; ++x) {
            const unsigned alpha = (glyph[x - image.dst_x] * opacity + 127) / 255;
            if (!alpha) continue;
            auto& pixel = out[x - bounds.left];
            const auto inv = 255 - alpha;
            const auto mix = [&](unsigned original, unsigned color) {
                return (original * inv + color * alpha + 127) / 255;
            };
            pixel = (mix(pixel >> 24, 255) << 24) | (mix((pixel >> 16) & 255, red) << 16) |
                    (mix((pixel >> 8) & 255, green) << 8) | mix(pixel & 255, blue);
        }
    }
}

}

Subtitles::PreparedTrack::~PreparedTrack() {
    if (track_) ass_free_track(track_);
    if (library_) ass_library_done(library_);
}

Subtitles::~Subtitles() {
    clear();
    if (overlay_ && IsWindow(overlay_)) DestroyWindow(overlay_);
    if (oldBitmap_) SelectObject(bitmapDc_, oldBitmap_);
    if (bitmap_) DeleteObject(bitmap_);
    if (bitmapDc_) DeleteDC(bitmapDc_);
    if (renderer_) ass_renderer_done(renderer_);
    if (library_) ass_library_done(library_);
}

bool Subtitles::initialize() {
    if (renderer_) return true;
    if (!library_) library_ = create_library();
    if (!library_) return false;
    renderer_ = create_renderer(library_);
    return renderer_ != nullptr;
}

std::unique_ptr<Subtitles::PreparedTrack> Subtitles::prepare_ass(std::string& text, bool staticCues) {
    if (text.empty()) return {};
    auto prepared = std::unique_ptr<PreparedTrack>(new PreparedTrack);
    prepared->library_ = create_library();
    if (!prepared->library_) return {};
    prepared->track_ = ass_read_memory(prepared->library_, text.data(), text.size(), nullptr);
    if (!prepared->track_ || !prepared->track_->n_events) return {};
    prepared->spans_ = make_spans(*prepared->track_, staticCues ? &prepared->boundaries_ : nullptr);
    return prepared;
}

bool Subtitles::use_prepared(PreparedTrack& prepared) {
    if (!prepared.track_) return false;
    auto* renderer = create_renderer(prepared.library_);
    if (!renderer) return false;
    clear();
    if (renderer_) ass_renderer_done(renderer_);
    if (library_) ass_library_done(library_);
    renderer_ = renderer;
    library_ = std::exchange(prepared.library_, nullptr);
    track_ = std::exchange(prepared.track_, nullptr);
    cueSpans_ = std::move(prepared.spans_);
    cueBoundaries_ = std::move(prepared.boundaries_);
    embeddedFonts_ = false;
    videoWidth_ = videoHeight_ = 0;
    return true;
}

bool Subtitles::load_embedded(const EmbeddedTrack& source, const std::vector<SubtitleFont>& fonts) {
    if (!initialize()) return false;
    if (!embeddedFonts_ && !fonts.empty()) {
        for (const auto& font : fonts)
            ass_add_font(library_, font.name.c_str(), font.bytes.data(), static_cast<int>(font.bytes.size()));
        ass_set_fonts(renderer_, nullptr, "Segoe UI", ASS_FONTPROVIDER_AUTODETECT, nullptr, 0);
        embeddedFonts_ = true;
    }
    auto* next = ass_new_track(library_);
    if (!next) return false;
    ass_process_codec_private(next, source.header.data(), static_cast<int>(source.header.size()));
    clear();
    track_ = next;
    embeddedStaticCues_ = source.staticCues;
    for (const auto& cue : source.cues)
        ass_process_chunk(track_, cue.ass.data(), static_cast<int>(cue.ass.size()), cue.start, cue.duration);
    cueSpans_ = make_spans(*track_, embeddedStaticCues_ ? &cueBoundaries_ : nullptr);
    return true;
}

void Subtitles::append(const EmbeddedCue& cue) {
    if (!track_) return;
    const int previous = track_->n_events;
    ass_process_chunk(track_, cue.ass.data(), static_cast<int>(cue.ass.size()), cue.start, cue.duration);
    for (int index = previous; index < track_->n_events; ++index) {
        const auto& event = track_->events[index];
        const auto span = cue_span(event.Start, event.Duration);
        if (span.start >= span.end) continue;
        include_span(span);
        if (embeddedStaticCues_) {
            for (const auto time : {span.start, span.end}) {
                const auto boundary = std::lower_bound(cueBoundaries_.begin(), cueBoundaries_.end(), time);
                if (boundary == cueBoundaries_.end() || *boundary != time) cueBoundaries_.insert(boundary, time);
            }
        }
    }
}

Subtitles::CueSpan Subtitles::cue_span(std::int64_t start, std::int64_t duration) noexcept {
    if (duration <= 0) return {};
    constexpr auto limit = (std::numeric_limits<std::int64_t>::max)();
    const auto end = start > limit - duration ? limit : start + duration;
    return {std::max<std::int64_t>(0, start), end};
}

std::vector<Subtitles::CueSpan> Subtitles::make_spans(const ass_track& track, std::vector<std::int64_t>* boundaries) {
    std::vector<CueSpan> spans;
    spans.reserve(track.n_events);
    if (boundaries) boundaries->reserve(static_cast<size_t>(track.n_events) * 2);
    for (int index = 0; index < track.n_events; ++index) {
        const auto& event = track.events[index];
        const auto span = cue_span(event.Start, event.Duration);
        if (span.start >= span.end) continue;
        spans.push_back(span);
        if (boundaries) {
            boundaries->push_back(span.start);
            boundaries->push_back(span.end);
        }
    }
    if (boundaries) {
        std::sort(boundaries->begin(), boundaries->end());
        boundaries->erase(std::unique(boundaries->begin(), boundaries->end()), boundaries->end());
    }
    std::sort(spans.begin(), spans.end(), [](CueSpan a, CueSpan b) { return a.start < b.start; });
    size_t count = 0;
    for (const auto span : spans) {
        if (count && span.start <= spans[count - 1].end)
            spans[count - 1].end = std::max(spans[count - 1].end, span.end);
        else spans[count++] = span;
    }
    spans.resize(count);
    return spans;
}

void Subtitles::include_span(CueSpan span) {
    const auto first = std::lower_bound(cueSpans_.begin(), cueSpans_.end(), span.start,
        [](CueSpan existing, std::int64_t start) { return existing.end < start; });
    if (first == cueSpans_.end() || first->start > span.end) {
        cueSpans_.insert(first, span);
        return;
    }
    auto last = first + 1;
    span.start = std::min(first->start, span.start);
    span.end = std::max(first->end, span.end);
    while (last != cueSpans_.end() && last->start <= span.end) {
        span.end = std::max(span.end, last->end);
        ++last;
    }
    *first = span;
    cueSpans_.erase(first + 1, last);
}

void Subtitles::hide() const noexcept {
    if (overlay_ && (GetWindowLongPtrW(overlay_, GWL_STYLE) & WS_VISIBLE)) ShowWindow(overlay_, SW_HIDE);
}

void Subtitles::clear() noexcept {
    if (track_) ass_free_track(track_);
    track_ = nullptr;
    embeddedStaticCues_ = false;
    cueSpans_.clear();
    std::vector<std::int64_t>{}.swap(cueBoundaries_);
    hide();
}

void Subtitles::reset() noexcept {
    clear();
    if (!embeddedFonts_) return;
    ass_renderer_done(renderer_);
    renderer_ = nullptr;
    ass_clear_fonts(library_);
    embeddedFonts_ = false;
    videoWidth_ = videoHeight_ = 0;
}

bool Subtitles::prepare_bitmap(int width, int height) {
    if (width <= capacityWidth_ && height <= capacityHeight_) return true;
    const int newWidth = (width + 63) & ~63;
    const int newHeight = (height + 31) & ~31;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = newWidth;
    info.bmiHeader.biHeight = -newHeight;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bitmapPixels{};
    if (!bitmapDc_) bitmapDc_ = CreateCompatibleDC(nullptr);
    if (!bitmapDc_) return false;
    HBITMAP next = CreateDIBSection(bitmapDc_, &info, DIB_RGB_COLORS, &bitmapPixels, nullptr, 0);
    if (!next) return false;
    const auto previous = static_cast<HBITMAP>(SelectObject(bitmapDc_, next));
    if (!previous) {
        DeleteObject(next);
        return false;
    }
    if (bitmap_) DeleteObject(previous);
    else oldBitmap_ = previous;
    bitmap_ = next;
    pixels_ = static_cast<DWORD*>(bitmapPixels);
    capacityWidth_ = newWidth;
    capacityHeight_ = newHeight;
    return true;
}

UINT Subtitles::display(HWND parent, HWND video, double seconds, double playbackRate, bool force) {
    if (!track_ || !std::isfinite(seconds)) {
        hide();
        return 0;
    }
    const double milliseconds = std::clamp(seconds * 1000, -9.0e15, 9.0e15);
    const auto now = static_cast<std::int64_t>(std::floor(milliseconds));
    const auto span = std::upper_bound(cueSpans_.begin(), cueSpans_.end(), now,
        [](std::int64_t time, CueSpan candidate) { return time < candidate.end; });
    if (span == cueSpans_.end() || now < span->start) {
        hide();
        return span == cueSpans_.end() ? 0 : cue_delay(span->start, milliseconds, playbackRate);
    }
    constexpr UINT activeInterval = 33;
    UINT nextUpdate = activeInterval;
    if (!cueBoundaries_.empty()) {
        // Overlapping cues can change the screen inside a merged active span.
        const auto boundary = std::upper_bound(cueBoundaries_.begin(), cueBoundaries_.end(), now);
        nextUpdate = boundary == cueBoundaries_.end() ? 0 : cue_delay(*boundary, milliseconds, playbackRate);
    }
    RECT frame{};
    if (!IsWindowVisible(video) || !GetClientRect(video, &frame) || IsRectEmpty(&frame)) {
        hide();
        return 250;
    }
    if (frame.right != videoWidth_ || frame.bottom != videoHeight_) {
        videoWidth_ = frame.right;
        videoHeight_ = frame.bottom;
        ass_set_frame_size(renderer_, videoWidth_, videoHeight_);
        force = true;
    }
    int changed{};
    auto* images = ass_render_frame(renderer_, track_, now, &changed);
    if (!images) {
        hide();
        return nextUpdate;
    }
    if (!force && !changed && overlay_ && IsWindowVisible(overlay_)) return nextUpdate;

    RECT bounds{};
    for (auto* image = images; image; image = image->next) {
        if (!image->w || !image->h || (image->color & 255) == 255) continue;
        const RECT part{image->dst_x, image->dst_y, image->dst_x + image->w, image->dst_y + image->h};
        UnionRect(&bounds, &bounds, &part);
    }
    if (!IntersectRect(&bounds, &bounds, &frame)) {
        hide();
        return nextUpdate;
    }
    SIZE size{bounds.right - bounds.left, bounds.bottom - bounds.top};
    if (!prepare_bitmap(size.cx, size.cy)) return activeInterval;
    for (int y = 0; y < size.cy; ++y)
        std::fill_n(pixels_ + static_cast<size_t>(y) * capacityWidth_, size.cx, 0);
    for (auto* image = images; image; image = image->next)
        if (image->w && image->h && (image->color & 255) != 255) blend_image(pixels_, capacityWidth_, bounds, *image);

    if (!overlay_) {
        overlay_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE, L"STATIC", nullptr,
            WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 0, 0, parent, nullptr, nullptr, nullptr);
        if (!overlay_) return activeInterval;
    }
    POINT position{bounds.left, bounds.top}, source{};
    MapWindowPoints(video, parent, &position, 1);
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    if (!UpdateLayeredWindow(overlay_, nullptr, &position, &size, bitmapDc_, &source, 0, &blend, ULW_ALPHA))
        return activeInterval;
    if (!SetWindowPos(overlay_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW))
        return activeInterval;
    return nextUpdate;
}
}

