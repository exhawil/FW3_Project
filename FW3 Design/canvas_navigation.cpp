#include "canvas_navigation.hpp"

#include <d2d1.h>
#include <objidl.h>
#include <gdiplus.h>
#include <winrt/base.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <numeric>
#include <thread>
#include <utility>

namespace fw3::design {
namespace {
using RenderClock = std::chrono::steady_clock;
constexpr auto maxPixels = 16 * 1024 * 1024;
constexpr D2D1_PIXEL_FORMAT canvasFormat{DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE};

std::int64_t pixels(RECT area) {
    return std::int64_t(area.right - area.left) * (area.bottom - area.top);
}

std::int64_t intersection_pixels(RECT a, RECT b) {
    RECT overlap{};
    return IntersectRect(&overlap, &a, &b) ? pixels(overlap) : 0;
}

// Coordinates are relative to the viewport, including its out-of-view margins.
RECT padded_view(RECT area, Point travel) {
    const auto leading = [](double speed) -> LONG {
        return static_cast<LONG>(std::clamp(560. + std::abs(speed) * 100., 560., 1400.));
    };
    const auto margin = [&](double speed) {
        if (std::abs(speed) < .08) return std::pair<LONG, LONG>{320, 320};
        return speed > 0 ? std::pair<LONG, LONG>{leading(speed), 288}
                         : std::pair<LONG, LONG>{288, leading(speed)};
    };
    auto [left, right] = margin(travel.x);
    auto [top, bottom] = margin(travel.y);
    while (pixels({-left, -top, area.right + right, area.bottom + bottom}) > maxPixels) {
        left /= 2;
        right /= 2;
        top /= 2;
        bottom /= 2;
    }
    return {-left, -top, area.right + right, area.bottom + bottom};
}
struct Frame {
    HDC dc{};
    HBITMAP bitmap{};
    HGDIOBJ old{};
    void* pixels{};
    RECT area{};
    Point origin;
    double scale{};
    std::uint64_t revision{};

    ~Frame() {
        if (old) SelectObject(dc, old);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
    }
    bool create(RECT size) {
        const HDC screen = GetDC(nullptr);
        if (!screen) return false;
        dc = CreateCompatibleDC(screen);
        ReleaseDC(nullptr, screen);
        if (!dc) return false;
        area = size;
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), area.right, -area.bottom, 1, 32, BI_RGB};
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!bitmap) return false;
        const auto previous = SelectObject(dc, bitmap);
        if (!previous || previous == HGDI_ERROR) return false;
        old = previous;
        return true;
    }
};

struct DragLayer {
    Frame image;
    winrt::com_ptr<ID2D1Bitmap> texture;

    bool upload(ID2D1RenderTarget& target, D2D1_ALPHA_MODE alpha) {
        const auto format = D2D1::PixelFormat(canvasFormat.format, alpha);
        const auto size = D2D1::SizeU(image.area.right, image.area.bottom);
        return SUCCEEDED(target.CreateBitmap(size, image.pixels, size.width * 4u,
            D2D1::BitmapProperties(format, 96, 96), texture.put()));
    }
};

struct DragLayers {
    DragLayer back, moving, front;
    Point anchor, offset;
    double scale{};
    RECT viewport{};
    LONG left{}, top{};
    bool ready{}, hardware{};
};

struct RenderRequest {
    std::shared_ptr<const Document> doc;
    RECT area;
    Point origin;
    std::uint64_t revision;
    UINT dpi;
    ui::Theme theme;
    double zoom;
    std::shared_ptr<const Frame> seed;
    RenderClock::time_point notBefore{};

    double scale() const { return dpi * zoom / ui::baseDpi; }

    bool covers(Point at, RECT view) const {
        const double x = origin.x - at.x, y = origin.y - at.y;
        return x + view.left >= -1e-4 && y + view.top >= -1e-4 &&
               x + view.right <= area.right + 1e-4 && y + view.bottom <= area.bottom + 1e-4;
    }
};

struct FrameOverlap {
    RECT area{};
    LONG dx{}, dy{};
};

FrameOverlap reusable_pixels(const RenderRequest& request, const Frame* frame) {
    if (!frame || frame->revision != request.revision || frame->scale != request.scale()) return {};
    const auto x = request.origin.x - frame->origin.x, y = request.origin.y - frame->origin.y;
    const auto dx = std::lround(x), dy = std::lround(y);
    if (std::abs(x - dx) >= 1e-4 || std::abs(y - dy) >= 1e-4) return {};
    const RECT shifted{dx, dy, dx + frame->area.right, dy + frame->area.bottom};
    FrameOverlap overlap{{}, dx, dy};
    IntersectRect(&overlap.area, &request.area, &shifted);
    return overlap;
}

std::unique_ptr<Frame> render(const RenderRequest& request, const Document& doc,
                              const ui::Context& ui, CanvasResources& resources) {
    auto frame = std::make_unique<Frame>();
    if (!frame->create(request.area)) return {};
    frame->revision = request.revision;
    frame->origin = request.origin;
    const double scale = frame->scale = request.scale();
    const auto paint = [&](RECT clip) {
        if (IsRectEmpty(&clip)) return;
        paint_canvas(frame->dc, frame->area, clip, ui, doc, resources,
                     -1, -1, {frame->origin.x / scale, frame->origin.y / scale}, request.zoom,
                     {}, {}, {false, false}, defaultMultiSelectionArgb, true, false);
    };
    const auto [overlap, dx, dy] = reusable_pixels(request, request.seed.get());
    if (!IsRectEmpty(&overlap)) {
        const auto& seed = *request.seed;
        auto* destination = static_cast<std::uint32_t*>(frame->pixels);
        const auto* source = static_cast<const std::uint32_t*>(seed.pixels);
        const auto bytes = std::size_t(overlap.right - overlap.left) * sizeof(*destination);
        for (LONG row = overlap.top; row < overlap.bottom; ++row) {
            std::memcpy(destination + std::size_t(row) * frame->area.right + overlap.left,
                        source + std::size_t(row - dy) * seed.area.right + overlap.left - dx, bytes);
        }
    }
    if (IsRectEmpty(&overlap)) paint(frame->area);
    else {
        paint({0, 0, frame->area.right, overlap.top});
        paint({0, overlap.bottom, frame->area.right, frame->area.bottom});
        paint({0, overlap.top, overlap.left, overlap.bottom});
        paint({overlap.right, overlap.top, frame->area.right, overlap.bottom});
    }
    GdiFlush();
    return frame;
}

RECT destination(const Frame& image, Point origin, double scale) {
    const auto ratio = scale / image.scale;
    const auto x = origin.x - image.origin.x * ratio, y = origin.y - image.origin.y * ratio;
    const auto left = std::lround(x), top = std::lround(y);
    if (ratio == 1) return {left, top, left + image.area.right, top + image.area.bottom};
    return {left, top, std::lround(x + image.area.right * ratio), std::lround(y + image.area.bottom * ratio)};
}
}

struct CanvasNavigation::State {
    std::uint64_t revision{};
    std::shared_ptr<Frame> frame;
    std::shared_ptr<const Document> document;
    std::mutex mutex;
    std::condition_variable_any work;
    std::optional<RenderRequest> pending, running;
    std::shared_ptr<Frame> ready;
    std::optional<std::uint64_t> failed;
    HWND window{};
    winrt::com_ptr<ID2D1Factory> factory;
    winrt::com_ptr<ID2D1DCRenderTarget> gpu;
    winrt::com_ptr<ID2D1Bitmap> texture;
    std::unique_ptr<DragLayers> drag;
    bool triedHardware{};
    std::optional<Point> lastPanOrigin;
    RenderClock::time_point lastPanMove;
    Point panSpeed{};
    std::jthread worker;

    Point travel(Point origin, bool panning) {
        if (!panning) {
            lastPanOrigin.reset();
            panSpeed = {};
        } else if (!lastPanOrigin || *lastPanOrigin != origin) {
            const auto now = RenderClock::now();
            if (lastPanOrigin) {
                const auto ms = std::max(8., std::chrono::duration<double, std::milli>(now - lastPanMove).count());
                panSpeed = {(origin.x - lastPanOrigin->x) / ms, (origin.y - lastPanOrigin->y) / ms};
            }
            lastPanOrigin = origin;
            lastPanMove = now;
        }
        return panSpeed;
    }

    void run(std::stop_token stop) {
        const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            CanvasResources resources;
            ui::Context theme;
            std::weak_ptr<const Frame> lastRendered;
            std::optional<std::uint64_t> themeRevision;
            while (!stop.stop_requested()) {
                std::unique_lock lock(mutex);
                if (!work.wait(lock, stop, [&] { return pending.has_value(); })) break;
                while (pending && !stop.stop_requested() && pending->notBefore > RenderClock::now()) {
                    const auto deadline = pending->notBefore;
                    work.wait_until(lock, stop, deadline, [&] { return !pending || pending->notBefore != deadline; });
                }
                if (!pending || stop.stop_requested()) continue;
                auto request = std::move(*pending);
                pending.reset();
                running = request;
                lock.unlock();
                if (auto latest = lastRendered.lock(); latest && latest != request.seed &&
                    pixels(reusable_pixels(request, latest.get()).area) >
                    pixels(reusable_pixels(request, request.seed.get()).area)) {
                    request.seed = std::move(latest);
                }
                std::shared_ptr<Frame> result;
                const bool resourcesCurrent = themeRevision == request.revision && theme.dpi() == request.dpi &&
                    theme.theme() == request.theme;
                if (resourcesCurrent || theme.update_resources(request.dpi, request.theme)) {
                    if (!resourcesCurrent) theme.release_previous_fonts();
                    themeRevision = request.revision;
                    try {
                        resources.use_document_snapshot(request.doc);
                        result = render(request, *request.doc, theme, resources);
                    } catch (const std::bad_alloc&) {
                        // Let the window fall back to its regular painter.
                    }
                }
                lock.lock();
                running.reset();
                if (request.revision != revision || stop.stop_requested() ||
                    (pending && pending->scale() != request.scale())) continue;
                if (result) {
                    lastRendered = result;
                    ready = std::move(result);
                } else failed = request.revision;
                PostMessageW(window, CanvasNavigation::frameReady, 0, 0);
            }
        }
        if (SUCCEEDED(initialized)) CoUninitialize();
    }

    void prepare_hardware() {
        if (triedHardware) return;
        triedHardware = true;
        const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_HARDWARE, canvasFormat, 96, 96);
        if (SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.put())))
            factory->CreateDCRenderTarget(&properties, gpu.put());
    }

    void reset_hardware() {
        texture = nullptr;
        gpu = nullptr;
        factory = nullptr;
        triedHardware = false;
    }

    bool bind_texture(HDC dc, RECT clip) {
        prepare_hardware();
        if (!gpu || FAILED(gpu->BindDC(dc, &clip))) return false;
        if (!texture) {
            const auto size = D2D1::SizeU(frame->area.right, frame->area.bottom);
            const auto properties = D2D1::BitmapProperties(canvasFormat, 96, 96);
            if (FAILED(gpu->CreateBitmap(size, frame->pixels, frame->area.right * 4u, &properties, texture.put())))
                return false;
        }
        return true;
    }

    bool draw_hardware(HDC dc, RECT clip, RECT dest) {
        if (!bind_texture(dc, clip)) return false;
        gpu->BeginDraw();
        const auto mode = dest.right - dest.left == frame->area.right && dest.bottom - dest.top == frame->area.bottom
            ? D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR : D2D1_BITMAP_INTERPOLATION_MODE_LINEAR;
        gpu->DrawBitmap(texture.get(), D2D1::RectF(static_cast<float>(dest.left - clip.left),
            static_cast<float>(dest.top - clip.top), static_cast<float>(dest.right - clip.left),
            static_cast<float>(dest.bottom - clip.top)), 1.f, mode);
        const auto hr = gpu->EndDraw();
        if (hr == D2DERR_RECREATE_TARGET) reset_hardware();
        return SUCCEEDED(hr);
    }
};

CanvasNavigation::CanvasNavigation() = default;
CanvasNavigation::~CanvasNavigation() = default;

void CanvasNavigation::invalidate() {
    if (!state_) return;
    auto& s = *state_;
    s.drag.reset();
    const std::lock_guard lock(s.mutex);
    ++s.revision;
    s.pending.reset();
    s.ready.reset();
    s.failed.reset();
    s.frame.reset();
    s.document.reset();
    s.texture = nullptr;
    s.travel({}, false);
}

CanvasNavigation::PaintResult CanvasNavigation::paint_drag(HDC dc, RECT area, RECT clip, const ui::Context& ui,
    const Document& doc, CanvasResources& resources, Point offset, double zoom, std::span<const int> indices) {
    if (indices.empty() || pixels(area) > maxPixels || indices.back() - indices.front() + 1 != int(indices.size()))
        return PaintResult::fallback;
    if (!state_) state_ = std::make_unique<State>();
    auto& s = *state_;
    const double scale = zoom * ui.dpi() / ui::baseDpi;
    const auto anchor = doc.shapes[indices.front()].points[0];
    if (s.drag && (s.drag->scale != scale || s.drag->offset != offset || !EqualRect(&s.drag->viewport, &area)))
        s.drag.reset();
    if (!s.drag) {
        auto& layers = *(s.drag = std::make_unique<DragLayers>());
        layers.viewport = area;
        layers.offset = offset;
        layers.scale = scale;
        // A connected endpoint may reroute other lines anywhere in the scene.
        // Text and automatic icon colors can depend on what moves behind them.
        for (int i = indices.front(); i < int(doc.shapes.size()); ++i) {
            const auto& shape = doc.shapes[i];
            if (shape.kind == Kind::icon || !shape.text.empty() ||
                (i <= indices.back() && (shape.connectionTarget || shape.connector))) return PaintResult::fallback;
        }
        const auto b = selection_bounds(doc, indices);
        double bleed = 0;
        for (int i : indices) {
            const auto& shape = doc.shapes[i];
            bleed = std::max(bleed, shape.stroke_dip() * (shape.strokeWidth ? .5 : 5.) +
                (shape.neon ? shape.neon->radius : 0));
        }
        const int pad = 3 + static_cast<int>(std::ceil(bleed * scale));
        layers.left = std::lround(std::floor((b.left + offset.x) * scale)) - pad;
        layers.top = std::lround(std::floor((b.top + offset.y) * scale)) - pad;
        layers.anchor = anchor;
        const RECT tile{0, 0, LONG(std::ceil((b.right - b.left) * scale)) + 2 * pad + 1,
                              LONG(std::ceil((b.bottom - b.top) * scale)) + 2 * pad + 1};
        const bool above = indices.back() + 1 < int(doc.shapes.size());
        if (pixels(tile) > maxPixels || pixels(tile) + pixels(area) * (above ? 2 : 1) > 2 * maxPixels)
            return PaintResult::fallback;
        auto& back = layers.back.image;
        if (!back.create(area)) return PaintResult::fallback;
        if (indices.front()) {
            std::vector<int> below(indices.front());
            std::iota(below.begin(), below.end(), 0);
            paint_canvas(back.dc, area, area, ui, doc, resources, -1, -1, offset, zoom,
                         {}, {}, {false,false}, defaultMultiSelectionArgb, true, false, below);
        } else paint_canvas_background(back.dc, area, ui, doc, offset, zoom, true);
        const auto draw = [&](Frame& frame, RECT size, Point origin, std::span<const int> items) {
            if (!frame.create(size)) return false;
            Gdiplus::Bitmap image(size.right, size.bottom, size.right * 4, PixelFormat32bppPARGB,
                                  static_cast<BYTE*>(frame.pixels));
            return paint_transparent_preview(image, size, ui, doc, resources, origin, zoom, items, true);
        };
        if (!draw(layers.moving.image, tile, {offset.x - layers.left/scale, offset.y - layers.top/scale}, indices))
            return PaintResult::fallback;
        if (above) {
            std::vector<int> rest(doc.shapes.size() - indices.back() - 1);
            std::iota(rest.begin(), rest.end(), indices.back()+1);
            if (!draw(layers.front.image, area, offset, rest)) return PaintResult::fallback;
        }
        GdiFlush();
        s.prepare_hardware();
        layers.hardware = s.gpu && SUCCEEDED(s.gpu->BindDC(dc, &clip)) &&
            layers.back.upload(*s.gpu, D2D1_ALPHA_MODE_IGNORE) &&
            layers.moving.upload(*s.gpu, D2D1_ALPHA_MODE_PREMULTIPLIED) &&
            (!above || layers.front.upload(*s.gpu, D2D1_ALPHA_MODE_PREMULTIPLIED));
        layers.ready = true;
    }
    auto& layers = *s.drag;
    if (!layers.ready) return PaintResult::fallback;
    const auto x = layers.left + std::lround((anchor.x - layers.anchor.x)*scale);
    const auto y = layers.top + std::lround((anchor.y - layers.anchor.y)*scale);
    // Always overwrite the entire dirty region, including the previous position.
    if (layers.hardware && s.gpu && SUCCEEDED(s.gpu->BindDC(dc, &clip))) {
        const auto blit = [&](const DragLayer& layer, LONG left, LONG top) {
            const float u = float(left - clip.left), v = float(top - clip.top);
            s.gpu->DrawBitmap(layer.texture.get(), D2D1::RectF(u,v,u+layer.image.area.right,v+layer.image.area.bottom),
                              1.f, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        };
        s.gpu->BeginDraw();
        blit(layers.back,0,0);
        blit(layers.moving,x,y);
        if (layers.front.texture) blit(layers.front,0,0);
        const auto hr = s.gpu->EndDraw();
        if (SUCCEEDED(hr)) return PaintResult::painted;
        layers.hardware = false;
        if (hr == D2DERR_RECREATE_TARGET) s.reset_hardware();
    }
    const auto blend = [&](const Frame& frame, LONG left, LONG top) {
        RECT r{}, dest{left,top,left+frame.area.right,top+frame.area.bottom};
        if (!IntersectRect(&r, &dest, &clip)) return true;
        const auto w = r.right-r.left, h = r.bottom-r.top;
        return GdiAlphaBlend(dc,r.left,r.top,w,h,frame.dc,r.left-left,r.top-top,w,h,{AC_SRC_OVER,0,255,AC_SRC_ALPHA}) != FALSE;
    };
    if (!BitBlt(dc,clip.left,clip.top,clip.right-clip.left,clip.bottom-clip.top,
                layers.back.image.dc,clip.left,clip.top,SRCCOPY) ||
        !blend(layers.moving.image,x,y) || (layers.front.image.dc && !blend(layers.front.image,0,0)))
        return PaintResult::fallback;
    return PaintResult::painted;
}

CanvasNavigation::PaintResult CanvasNavigation::paint(HWND window, HDC dc, RECT area, RECT clip,
    const ui::Context& ui, const Document& doc, CanvasResources& resources, Point offset, double zoom, ViewChange change) {
    if (area.right <= 0 || area.bottom <= 0 || pixels(area) > maxPixels)
        return PaintResult::fallback;
    if (!state_) state_ = std::make_unique<State>();
    auto& s = *state_;
    const auto scale = ui.dpi() * zoom / ui::baseDpi;
    const Point origin{offset.x * scale, offset.y * scale};
    const bool panning = change == ViewChange::pan;
    const auto speed = s.travel(origin, panning);
    const auto padded = padded_view(area, speed);
    const RECT guard{padded.left / 2, padded.top / 2, area.right + (padded.right - area.right) / 2,
                     area.bottom + (padded.bottom - area.bottom) / 2};
    const auto coverage = [&](const Frame* frame, RECT wanted) {
        return frame ? intersection_pixels(wanted, destination(*frame, origin, scale)) : 0;
    };
    {
        const std::lock_guard lock(s.mutex);
        if (s.failed == s.revision) return PaintResult::fallback;
        if (s.ready) {
            const auto candidate = coverage(s.ready.get(), area), current = coverage(s.frame.get(), area);
            if (s.ready->scale == scale && candidate > 0 && (candidate > current ||
                (candidate == current && coverage(s.ready.get(), guard) >= coverage(s.frame.get(), guard)) ||
                (!s.frame || s.frame->scale != scale))) {
                s.frame = std::move(s.ready);
                s.texture = nullptr;
            }
            s.ready.reset();
        }
    }
    const auto visiblePixels = pixels(area);
    const bool deferred = change != ViewChange::immediate;
    if (!deferred && (!s.frame || s.frame->scale != scale || coverage(s.frame.get(), area) < visiblePixels)) {
        s.frame = render({{}, area, origin, s.revision, ui.dpi(), ui.theme(), zoom, {}}, doc, ui, resources);
        s.texture = nullptr;
        if (!s.frame) return PaintResult::fallback;
        // Warm the first zoom texture while building the initial stationary view.
        s.bind_texture(dc, clip);
    }
    const bool exactScale = s.frame && s.frame->scale == scale;
    const auto visibleCoverage = coverage(s.frame.get(), area);
    const bool needsView = deferred && (!exactScale || visibleCoverage < visiblePixels);
    const bool canWarm = change != ViewChange::settledPan && exactScale &&
        visibleCoverage == visiblePixels && coverage(s.frame.get(), guard) < pixels(guard);
    if (needsView || canWarm) {
        // Prefetch while the current viewport is still covered, prioritizing the leading edge.
        const bool usePadding = (change != ViewChange::zoom || !needsView) &&
            (canWarm || (panning && visibleCoverage > visiblePixels / 2));
        const RECT target = usePadding ? padded : area;
        const RECT needed = usePadding ? guard : area;
        const RECT expanded{0, 0, target.right - target.left, target.bottom - target.top};
        const Point renderOrigin{origin.x - target.left, origin.y - target.top};
        const std::lock_guard lock(s.mutex);
        const auto covers_view = [&](const auto& job) {
            return job && job->revision == s.revision && job->scale() == scale && job->covers(origin, needed);
        };
        if (covers_view(s.running)) {
            s.pending.reset();
        } else if (!covers_view(s.pending)) {
            if (!s.document) s.document = std::make_shared<const Document>(doc);
            s.pending = RenderRequest{s.document, expanded, renderOrigin, s.revision, ui.dpi(), ui.theme(), zoom, s.frame};
            if (change == ViewChange::zoom && s.frame && !exactScale)
                s.pending->notBefore = RenderClock::now() + std::chrono::milliseconds(24);
            else if (canWarm && !panning)
                s.pending->notBefore = RenderClock::now() + std::chrono::milliseconds(48);
            if (!s.worker.joinable()) {
                s.window = window;
                s.worker = std::jthread([state = &s](std::stop_token stop) { state->run(stop); });
            }
            s.work.notify_one();
        } else if (panning && s.pending->notBefore != RenderClock::time_point{}) {
            s.pending->notBefore = {};
            s.work.notify_one();
        }
    }

    // A pan must not reveal a region that has not been drawn yet.
    if ((panning || change == ViewChange::settledPan) && s.frame && visibleCoverage < visiblePixels)
        return PaintResult::keepPrevious;
    const auto dest = s.frame ? destination(*s.frame, origin, scale) : RECT{};
    RECT visible{};
    const bool overlap = IntersectRect(&visible, &clip, &dest);
    const bool complete = overlap && EqualRect(&visible, &clip);
    if (!complete) paint_canvas_background(dc, clip, ui, doc, offset, zoom, true);
    if (!overlap) return PaintResult::painted;
    BOOL drawn{};
    if (s.frame->scale == scale) {
        // These pixels are already in system memory and need no resampling.
        drawn = BitBlt(dc, visible.left, visible.top, visible.right - visible.left, visible.bottom - visible.top,
                       s.frame->dc, visible.left - dest.left, visible.top - dest.top, SRCCOPY);
    } else if (s.draw_hardware(dc, visible, dest)) {
        return PaintResult::painted;
    } else if (const int saved = SaveDC(dc)) {
        IntersectClipRect(dc, visible.left, visible.top, visible.right, visible.bottom);
        SetStretchBltMode(dc, COLORONCOLOR);
        drawn = StretchBlt(dc, dest.left, dest.top, dest.right - dest.left, dest.bottom - dest.top,
                           s.frame->dc, 0, 0, s.frame->area.right, s.frame->area.bottom, SRCCOPY);
        RestoreDC(dc, saved);
    }
    return drawn ? PaintResult::painted : PaintResult::fallback;
}
}
