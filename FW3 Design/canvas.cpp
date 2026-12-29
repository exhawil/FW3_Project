#include "canvas.hpp"
#include "history.hpp"
#include "vector_text.hpp"
#include "connectors.hpp"
#include "shape_image.hpp"
#include "neon.hpp"
#include "pdf_page.hpp"

#include <algorithm>
#include <cmath>
#include <list>
#include <unordered_map>
#include <objidl.h>
#include <gdiplus.h>

namespace fw3::design {

struct CanvasResources::Paths {
    std::unique_ptr<Gdiplus::GraphicsPath> outline, interior;
};

struct CanvasResources::Cache {
    HDC dc{};
    std::array<std::optional<Paths>, static_cast<std::size_t>(ui::ToolIcon::count)> entries;
    struct CachedImage {
        std::weak_ptr<const ShapeImage> key;
        std::shared_ptr<ImagePixels> pixels;
        std::unique_ptr<Gdiplus::Bitmap> bitmap;
    };
    std::list<CachedImage> images;
    std::size_t imageBytes{};
    ~Cache() { if (dc) DeleteDC(dc); }
};

struct CanvasResources::RoutingCache {
    struct Input {
        std::size_t index;
        std::shared_ptr<const Connector> connector;
        std::array<Point, 2> ends;
        std::array<std::optional<Bounds>, 2> targetBounds;
        double width;
        int radius;
        bool visible;
        bool operator==(const Input&) const = default;
    };
    std::vector<Input> inputs;
    std::shared_ptr<const std::vector<ConnectorDrawing>> drawings;
};

CanvasResources::CanvasResources() = default;
CanvasResources::~CanvasResources() = default;

NeonCache& CanvasResources::neon_cache() {
    if (!neon_) neon_ = std::make_unique<NeonCache>();
    return *neon_;
}

void CanvasResources::use_document_snapshot(const std::shared_ptr<const Document>& snapshot) {
    if (snapshot_.lock() == snapshot) return;
    snapshot_ = snapshot;
    snapshotDrawings_.reset();
}

std::shared_ptr<const std::vector<ConnectorDrawing>> CanvasResources::connector_drawings(const Document& doc) {
    const auto snapshot = snapshot_.lock();
    const bool immutable = snapshot.get() == &doc;
    if (immutable && snapshotDrawings_) return *snapshotDrawings_;
    if (std::ranges::none_of(doc.shapes, [](const Shape& shape) { return bool(shape.connector); })) {
        routing_.reset();
        if (immutable) snapshotDrawings_.emplace();
        return {};
    }
    if (!routing_) routing_ = std::make_unique<RoutingCache>();
    auto& cache = *routing_;
    const ConnectorTargets targets(doc);
    bool unchanged = cache.drawings && cache.drawings->size() == doc.shapes.size();
    std::size_t count{};
    for (std::size_t i = 0; i < doc.shapes.size(); ++i) {
        const auto& shape = doc.shapes[i];
        if (!shape.connector) continue;
        RoutingCache::Input input{i, shape.connector, connector_endpoints(shape, targets), {},
            shape.stroke_dip(), shape.radius, shape.visible_stroke()};
        for (std::size_t end = 0; end < input.targetBounds.size(); ++end)
            if (const auto target = targets.find(shape.connector->links[end])) input.targetBounds[end] = bounds(*target);
        if (count == cache.inputs.size()) {
            cache.inputs.push_back(std::move(input));
            unchanged = false;
        } else if (cache.inputs[count] != input) {
            cache.inputs[count] = std::move(input);
            unchanged = false;
        }
        ++count;
    }
    if (unchanged && count == cache.inputs.size()) {
        if (immutable) snapshotDrawings_ = cache.drawings;
        return cache.drawings;
    }
    cache.inputs.resize(count);
    cache.drawings.reset();
    auto drawings = std::make_shared<const std::vector<ConnectorDrawing>>(route_connectors(doc, targets));
    constexpr std::size_t budget = 8 * 1024 * 1024;
    auto bytes = drawings->capacity() * sizeof(ConnectorDrawing);
    for (const auto& drawing : *drawings) {
        bytes += drawing.route.points.capacity() * sizeof(Point);
        bytes += drawing.jumps.capacity() * sizeof(std::vector<LineJump>);
        for (const auto& jumps : drawing.jumps) bytes += jumps.capacity() * sizeof(LineJump);
        if (bytes > budget) break;
    }
    if (bytes <= budget) {
        cache.drawings = drawings;
        if (immutable) snapshotDrawings_ = drawings;
    }
    return drawings;
}

const CanvasResources::Paths& CanvasResources::get(ui::ToolIcon icon) {
    if (!cache_) cache_ = std::make_unique<Cache>();
    if (!cache_->dc) cache_->dc = CreateCompatibleDC(nullptr);
    auto& paths = cache_->entries[static_cast<std::size_t>(icon)];
    if (paths) return *paths;
    const auto build = [&](bool interior) -> std::unique_ptr<Gdiplus::GraphicsPath> {
        using namespace Gdiplus;
        if (!cache_->dc || !ui::trace_tool_icon_path(cache_->dc, icon, interior)) return {};
        const int count = GetPath(cache_->dc, nullptr, nullptr, 0);
        if (count < 2) return {};
        std::vector<POINT> nativePoints(count);
        std::vector<BYTE> types(count);
        if (GetPath(cache_->dc, nativePoints.data(), types.data(), count) != count) return {};
        std::vector<Gdiplus::Point> points;
        points.reserve(count);
        for (std::size_t i = 0; i < nativePoints.size(); ++i) {
            points.emplace_back(nativePoints[i].x, nativePoints[i].y);
            const BYTE type = types[i];
            switch (type & ~PT_CLOSEFIGURE) {
            case PT_MOVETO: types[i] = PathPointTypeStart; break;
            case PT_LINETO: types[i] = PathPointTypeLine; break;
            case PT_BEZIERTO: types[i] = PathPointTypeBezier; break;
            default: return {};
            }
            if (type & PT_CLOSEFIGURE) types[i] |= PathPointTypeCloseSubpath;
        }
        auto path = std::make_unique<GraphicsPath>(points.data(), types.data(), count);
        if (path->GetLastStatus() != Ok) return {};
        return path;
    };
    return paths.emplace(Paths{build(false), build(true)});
}

Gdiplus::Bitmap* CanvasResources::image(const std::shared_ptr<const ShapeImage>& asset) {
    if (!cache_) cache_ = std::make_unique<Cache>();
    auto& images = cache_->images;
    for (auto it = images.begin(); it != images.end();) {
        const auto key = it->key.lock();
        if (key == asset) {
            images.splice(images.begin(), images, it);
            return it->bitmap.get();
        }
        if (key) ++it;
        else {
            cache_->imageBytes -= it->pixels->bgra.size();
            it = images.erase(it);
        }
    }
    auto pixels = asset->pixels();
    constexpr std::size_t budget = 96 * 1024 * 1024;
    while (!images.empty() && (cache_->imageBytes + pixels->bgra.size() > budget || images.size() >= 16)) {
        cache_->imageBytes -= images.back().pixels->bgra.size();
        images.pop_back();
    }
    auto& entry = images.emplace_front(Cache::CachedImage{asset, std::move(pixels), {}});
    cache_->imageBytes += entry.pixels->bgra.size();
    if (entry.pixels->bgra.empty()) return nullptr;
    entry.bitmap = std::make_unique<Gdiplus::Bitmap>(static_cast<INT>(entry.pixels->width),
        static_cast<INT>(entry.pixels->height), static_cast<INT>(entry.pixels->width * 4),
        PixelFormat32bppPARGB, entry.pixels->bgra.data());
    if (entry.bitmap->GetLastStatus() != Gdiplus::Ok) entry.bitmap.reset();
    return entry.bitmap.get();
}

std::uint32_t CanvasResources::neon_color(const Shape& shape, std::uint32_t defaultFill) {
    const auto fill = (has_fill(shape.kind) ? shape.fillColor : shape.strokeColor).value_or(defaultFill);
    if (shape.image) {
        if (auto* bitmap = image(shape.image)) {
            Gdiplus::Color sample;
            if (bitmap->GetPixel(bitmap->GetWidth() / 2, bitmap->GetHeight() / 2, &sample) == Gdiplus::Ok &&
                sample.GetA() >= 128)
                return automatic_neon_color(sample.GetValue());
        }
    }
    return automatic_neon_color(fill);
}

namespace {
using namespace Gdiplus;

PointF native(Point p) { return {static_cast<REAL>(p.x), static_cast<REAL>(p.y)}; }
PointF interpolate(PointF a, PointF b, REAL fraction) {
    return {a.X + (b.X - a.X) * fraction, a.Y + (b.Y - a.Y) * fraction};
}

void shape_path(GraphicsPath& path, const Shape& shape) {
    if (shape.kind == Kind::compound) {
        std::vector<PointF> points;
        for (const auto& contour : *shape.contours) {
            points.clear();
            points.reserve(contour.size());
            for (const auto p : contour) points.push_back(native(contour_point(shape, p)));
            path.AddPolygon(points.data(), static_cast<INT>(points.size()));
        }
        return;
    }
    if (shape.kind == Kind::line) {
        path.AddLine(native(shape.points[0]), native(shape.points[1]));
        return;
    }
    if (shape.kind == Kind::ellipse || shape.kind == Kind::icon) {
        const auto b = frame_bounds(shape);
        const RectF frame(static_cast<REAL>(b.left), static_cast<REAL>(b.top),
                          static_cast<REAL>(b.right - b.left), static_cast<REAL>(b.bottom - b.top));
        if (shape.kind == Kind::ellipse) path.AddEllipse(frame);
        else path.AddRectangle(frame);
        if (shape.frameDegrees) {
            Matrix rotation;
            rotation.RotateAt(static_cast<REAL>(shape.frameDegrees),
                              native({(b.left + b.right) / 2, (b.top + b.bottom) / 2}));
            path.Transform(&rotation);
        }
        return;
    }
    const int count = point_count(shape.kind);
    std::array<PointF, 4> vertices{}, before{}, after{};
    for (int i = 0; i < count; ++i) vertices[i] = native(shape.points[i]);
    if (!shape.radius) {
        path.AddPolygon(vertices.data(), count);
        return;
    }
    for (int i = 0; i < count; ++i) {
        const auto p = vertices[i];
        const auto a = vertices[(i + count - 1) % count], b = vertices[(i + 1) % count];
        const auto lenA = std::hypot(a.X - p.X, a.Y - p.Y), lenB = std::hypot(b.X - p.X, b.Y - p.Y);
        before[i] = after[i] = p;
        if (lenA > 0 && lenB > 0) {
            const auto span = std::min({static_cast<REAL>(shape.radius), lenA / 2, lenB / 2});
            before[i] = interpolate(p, a, span / lenA);
            after[i] = interpolate(p, b, span / lenB);
        }
    }
    for (int i = 0; i < count; ++i) {
        const auto p = vertices[i], a = before[i], b = after[i];
        path.AddBezier(a, interpolate(a, p, 2.f / 3), interpolate(b, p, 2.f / 3), b);
        path.AddLine(b, before[(i + 1) % count]);
    }
    path.CloseFigure();
}

Point along(Point p, Point unit, double distance) {
    return {p.x + unit.x * distance, p.y + unit.y * distance};
}

double segment_length(Point a, Point b) { return std::abs(b.x - a.x) + std::abs(b.y - a.y); }

Point direction(Point a, Point b) {
    const auto length = segment_length(a, b);
    return length ? Point{(b.x - a.x) / length, (b.y - a.y) / length} : Point{};
}

double head_length(Arrowhead head, double width, double segment, bool singleSegment) {
    return head == Arrowhead::none ? 0 : std::min(8 + 2.3 * width, segment * (singleSegment ? .45 : .85));
}

void append_arrowhead(GraphicsPath& outline, GraphicsPath& filled, Point tip, Point inward, Arrowhead head, double length) {
    if (length < 1) return;
    const Point normal{-inward.y, inward.x};
    const auto at = [&](double x, double y) { return native(along(along(tip, inward, x * length), normal, y * length)); };
    const auto point = at(0, 0), upper = at(1, -.36), lower = at(1, .36);
    PointF polygon[]{point, upper, lower, point};
    switch (head) {
    case Arrowhead::none: break;
    case Arrowhead::triangle: filled.AddPolygon(polygon, 3); break;
    case Arrowhead::open: {
        const PointF edges[]{upper, point, lower};
        outline.StartFigure();
        outline.AddLines(edges, 3);
        break;
    }
    case Arrowhead::stealth:
        polygon[2] = at(.65, 0);
        polygon[3] = lower;
        filled.AddPolygon(polygon, 4);
        break;
    case Arrowhead::diamond:
        polygon[1] = at(.5, -.36);
        polygon[2] = at(1, 0);
        polygon[3] = at(.5, .36);
        filled.AddPolygon(polygon, 4);
        break;
    case Arrowhead::oval: {
        const auto middle = at(.5, 0);
        const auto x = static_cast<REAL>(length * (inward.x ? 1 : .72));
        const auto y = static_cast<REAL>(length * (inward.y ? 1 : .72));
        filled.AddEllipse(middle.X - x / 2, middle.Y - y / 2, x, y);
        break;
    }
    }
}

void connector_path(GraphicsPath& path, const Shape& shape, const ConnectorDrawing& drawing, bool trimHeads) {
    constexpr double arc = .5522847498;
    const auto& route = drawing.route;
    const auto& points = route.points;
    const auto heads = shape.connector->heads;
    for (std::size_t i = 1; i < points.size(); ++i) {
        const auto a = points[i - 1], b = points[i];
        const auto axis = direction(a, b);
        const auto length = segment_length(a, b);
        if (!length) continue;
        const auto at = [&](double distance) { return along(a, axis, distance); };
        double first = rounded_corner(route, i - 1, shape.radius);
        double last = length - rounded_corner(route, i, shape.radius);
        if (trimHeads && i == 1 && heads[0] != Arrowhead::open)
            first = head_length(heads[0], shape.stroke_dip(), length, points.size() == 2) * .8;
        if (trimHeads && i + 1 == points.size() && heads[1] != Arrowhead::open)
            last = length - head_length(heads[1], shape.stroke_dip(), length, points.size() == 2) * .8;
        double from = first;
        for (const auto jump : drawing.jumps[i - 1]) {
            if (!jump.over) {
                const auto before = std::max(first, jump.distance - jump.radius);
                const auto after = std::min(last, jump.distance + jump.radius);
                if (after <= from) continue;
                if (before > from) path.AddLine(native(at(from)), native(at(before)));
                path.StartFigure();
                from = after;
                continue;
            }
            const auto radius = std::min({jump.radius, jump.distance - from, last - jump.distance});
            if (radius < 1) continue;
            const auto before = jump.distance - radius, after = jump.distance + radius;
            if (before > from) path.AddLine(native(at(from)), native(at(before)));
            const Point bulge = axis.x ? Point{0, -1} : Point{1, 0};
            const auto peak = along(at(jump.distance), bulge, radius);
            path.AddBezier(native(at(before)), native(along(at(before), bulge, arc * radius)),
                native(along(peak, axis, -arc * radius)), native(peak));
            path.AddBezier(native(peak), native(along(peak, axis, arc * radius)),
                native(along(at(after), bulge, arc * radius)), native(at(after)));
            from = after;
        }
        if (from < last) path.AddLine(native(at(from)), native(at(last)));
        if (i + 1 < points.size()) {
            const auto radius = rounded_corner(route, i, shape.radius);
            if (radius <= 0) continue;
            const auto next = direction(b, points[i + 1]);
            const auto before = at(length - radius), after = along(b, next, radius);
            path.AddBezier(native(before), native(along(before, axis, radius * arc)),
                           native(along(after, next, -radius * arc)), native(after));
        }
    }
}

void connector_ink_paths(GraphicsPath& path, GraphicsPath& filledHeads, const Shape& shape,
                         const ConnectorDrawing& drawing) {
    connector_path(path, shape, drawing, true);
    const auto width = shape.stroke_dip();
    const auto& points = drawing.route.points;
    const auto& heads = shape.connector->heads;
    for (int end = 0; end < 2; ++end) {
        const auto tip = end ? points.back() : points.front();
        const auto other = end ? points[points.size() - 2] : points[1];
        append_arrowhead(path, filledHeads, tip, direction(tip, other), heads[end],
            head_length(heads[end], width, segment_length(tip, other), points.size() == 2));
    }
}

Color color(COLORREF value) { return Color(GetRValue(value), GetGValue(value), GetBValue(value)); }

COLORREF board_background(const Document& doc, const ui::Context& ui) {
    const auto base = ui.colors().canvas;
    if (!doc.artboardColor) return base;
    const Color chosen(*doc.artboardColor);
    const unsigned a = chosen.GetA();
    const auto blend = [a](unsigned fg, unsigned bg) { return (fg * a + bg * (255 - a) + 127) / 255; };
    return RGB(blend(chosen.GetR(), GetRValue(base)), blend(chosen.GetG(), GetGValue(base)),
               blend(chosen.GetB(), GetBValue(base)));
}

Color background_at(const Document& doc, Point p, const ui::Context& ui) {
    if (doc.artboard && doc.artboardColor) {
        const auto b = *doc.artboard;
        if (p.x >= b.left && p.x <= b.right && p.y >= b.top && p.y <= b.bottom)
            return color(board_background(doc, ui));
    }
    return color(ui.colors().canvas);
}
Color guide_color(COLORREF value, GuideVisibility visibility) {
    const auto opacity = static_cast<BYTE>(MulDiv(100 - static_cast<int>(visibility.transparency), 255, 100));
    return Color(opacity, GetRValue(value), GetGValue(value), GetBValue(value));
}

Color contrasting_ink(double red, double green, double blue) {
    const auto linear = [](double channel) {
        const double s = channel / 255;
        return s <= .04045 ? s / 12.92 : std::pow((s + .055) / 1.055, 2.4);
    };
    const double luminance = .2126 * linear(red) + .7152 * linear(green) + .0722 * linear(blue);
    return luminance > .179 ? Color(0xff000000) : Color(0xffffffff);
}

bool covers_background(const Shape& shape) {
    return shape.transparency < 100 && shape.fillTransparency < 100 && has_fill(shape.kind) &&
           (!shape.fillColor || (*shape.fillColor >> 24) != 0);
}

Color ink_over(std::span<const Shape* const> layers, Point at, Color top, Color defaultInk,
               Color canvasColor, Color fallback) {
    // Accumulate fill from front to back until the backdrop is opaque.
    double red{}, green{}, blue{}, remaining = 1;
    const auto composite = [&](Color layer, int transparency = 0) {
        const double coverage = remaining * (layer.GetA() / 255.0) * (100 - transparency) / 100;
        red += coverage * layer.GetR();
        green += coverage * layer.GetG();
        blue += coverage * layer.GetB();
        remaining -= coverage;
    };
    composite(top);
    for (auto i = layers.rbegin(); i != layers.rend() && remaining > .001; ++i) {
        const auto& behind = **i;
        if (hit_shape(behind, at, 1, true))
            composite(behind.fillColor ? Color(*behind.fillColor) : defaultInk,
                      100 - MulDiv(100 - behind.transparency, 100 - behind.fillTransparency, 100));
    }
    if (remaining == 1) return fallback;
    composite(canvasColor);
    return contrasting_ink(red, green, blue);
}

Color icon_ink(std::span<const Shape* const> layers, const Bounds& b, Color defaultInk, Color canvasColor) {
    return ink_over(layers, {(b.left + b.right) / 2, (b.top + b.bottom) / 2},
                    Color(0u), defaultInk, canvasColor, defaultInk);
}

void paint_guides(Graphics& g, const Guides& guides, Bounds visible, Bounds viewport, const ui::Context& ui,
                  REAL unit, GuideVisibility visibility) {
    const bool dark = ui.theme() == ui::Theme::dark;
    Pen horizontal(guide_color(ui.high_contrast() ? ui.colors().text : dark ? RGB(105, 184, 249) : RGB(37, 104, 186),
                               visibility), unit);
    Pen vertical(guide_color(ui.high_contrast() ? ui.colors().text : dark ? RGB(251, 150, 153) : RGB(175, 62, 78),
                             visibility), unit);
    constexpr REAL dashes[]{6.f, 4.f};
    horizontal.SetDashPattern(dashes, ARRAYSIZE(dashes));
    vertical.SetDashPattern(dashes, ARRAYSIZE(dashes));
    const auto b = guides.reference;
    const auto dash_start = [unit](double anchor, double edge) {
        const double cycle = 10. * unit;
        return static_cast<REAL>(anchor + (std::floor((edge - anchor) / cycle) - 1) * cycle);
    };
    const auto draw_axis = [&](double start, double size, int gap, double min, double max, auto draw) {
        const double period = size + gap;
        if (period < 4 * unit) return;
        for (double offset : {0.0, size}) {
            if (offset && !gap) break;
            const double base = start + offset;
            for (double value = base + std::ceil((min - base) / period) * period; value <= max; value += period)
                draw(static_cast<REAL>(value));
        }
    };
    if (visibility.vertical)
        draw_axis(b.left, b.right - b.left, guides.verticalGap, visible.left - 2 * unit, visible.right + 2 * unit, [&](REAL x) {
            g.DrawLine(&vertical, x, dash_start(b.top, viewport.top), x, static_cast<REAL>(viewport.bottom));
        });
    if (visibility.horizontal)
        draw_axis(b.top, b.bottom - b.top, guides.horizontalGap, visible.top - 2 * unit, visible.bottom + 2 * unit, [&](REAL y) {
            g.DrawLine(&horizontal, dash_start(b.left, viewport.left), y, static_cast<REAL>(viewport.right), y);
        });
}

void paint_center_guides(Graphics& g, const Shape& shape, const ui::Context& ui, REAL unit, GuideVisibility visibility) {
    const auto b = bounds(shape);
    if (b.left == b.right || b.top == b.bottom) return;
    const auto state = g.Save();
    GraphicsPath path;
    shape_path(path, shape);
    if (shape.kind != Kind::line) g.SetClip(&path, CombineModeIntersect);
    const bool dark = ui.theme() == ui::Theme::dark;
    const auto lightBlue = ui.high_contrast() ? ui.colors().text : dark ? RGB(142, 195, 237) : RGB(106, 153, 195);
    const auto lightRed = ui.high_contrast() ? ui.colors().text : dark ? RGB(241, 166, 175) : RGB(198, 117, 131);
    Pen horizontal(guide_color(lightBlue, visibility), unit);
    Pen vertical(guide_color(lightRed, visibility), unit);
    horizontal.SetDashStyle(DashStyleDot);
    vertical.SetDashStyle(DashStyleDot);
    const auto x = static_cast<REAL>((b.left + b.right) / 2);
    const auto y = static_cast<REAL>((b.top + b.bottom) / 2);
    if (visibility.horizontal) g.DrawLine(&horizontal, static_cast<REAL>(b.left), y, static_cast<REAL>(b.right), y);
    if (visibility.vertical) g.DrawLine(&vertical, x, static_cast<REAL>(b.top), x, static_cast<REAL>(b.bottom));
    g.Restore(state);
}
} // namespace

bool hit_shape(const Shape& shape, Point point, double zoom, bool insideOnly) {
    if (shape.connector) return false;
    if (insideOnly && shape.kind == Kind::line) return false;
    const auto b = bounds(shape);
    const double slop = insideOnly ? 0 : 5 / zoom + shape.stroke_dip() / 2.0;
    if (point.x < b.left - slop || point.x > b.right + slop ||
        point.y < b.top - slop || point.y > b.bottom + slop)
        return false;
    GraphicsPath path;
    shape_path(path, shape);
    if (insideOnly) return path.IsVisible(native(point)) != FALSE;
    const Pen pen(Color(0, 0, 0), static_cast<REAL>(2 * slop));
    return path.IsVisible(native(point)) || path.IsOutlineVisible(native(point), &pen);
}

ConnectorHit hit_connector(const Shape& shape, const ConnectorDrawing& drawing, Point p, double zoom,
                           bool allowNearby) {
    const auto visible = shape.visible_stroke();
    if (!visible && !allowNearby) return ConnectorHit::none;
    const double width = shape.stroke_dip();
    const auto slop = allowNearby ? 6 / zoom : 0;
    const auto& heads = shape.connector->heads;
    const auto headReach = (heads[0] != Arrowhead::none || heads[1] != Arrowhead::none) ? .36 * (8 + 2.3 * width) : 0.;
    const auto reach = slop + width / 2 + std::max(headReach, drawing.jumpReach);
    const auto& points = drawing.route.points;
    const auto contains = [&](Point a, Point b) {
        return p.x >= std::min(a.x, b.x) - reach && p.x <= std::max(a.x, b.x) + reach &&
               p.y >= std::min(a.y, b.y) - reach && p.y <= std::max(a.y, b.y) + reach;
    };
    bool nearSegment = false;
    for (std::size_t i = 1; i < points.size() && !nearSegment; ++i) nearSegment = contains(points[i - 1], points[i]);
    if (!nearSegment && shape.radius) {
        for (std::size_t i = 1; i + 1 < points.size() && !nearSegment; ++i) {
            const auto bend = points[i];
            const auto radius = rounded_corner(drawing.route, i, shape.radius);
            nearSegment = contains(along(bend, direction(bend, points[i - 1]), radius),
                                   along(bend, direction(bend, points[i + 1]), radius));
        }
    }
    if (!nearSegment) return ConnectorHit::none;

    GraphicsPath path, filledHeads(FillModeWinding);
    connector_ink_paths(path, filledHeads, shape, drawing);
    const auto at = native(p);
    const auto hasHeads = filledHeads.GetPointCount() != 0;
    const auto hasStroke = path.GetPointCount() != 0;
    Pen pen(Color(255, 0, 0, 0), static_cast<REAL>(width));
    pen.SetLineJoin(LineJoinRound);
    const bool onInk = (hasHeads && filledHeads.IsVisible(at)) || (hasStroke && path.IsOutlineVisible(at, &pen));
    if (onInk) return visible ? ConnectorHit::stroke : ConnectorHit::nearby;
    if (!allowNearby) return ConnectorHit::none;
    if (!hasStroke && !hasHeads && std::hypot(p.x - points.front().x, p.y - points.front().y) <= slop)
        return ConnectorHit::nearby;
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    pen.SetWidth(static_cast<REAL>(width + 2 * slop));
    if (hasStroke && path.IsOutlineVisible(at, &pen)) return ConnectorHit::nearby;
    pen.SetWidth(static_cast<REAL>(2 * slop));
    return hasHeads && filledHeads.IsOutlineVisible(at, &pen) ? ConnectorHit::nearby : ConnectorHit::none;
}

// The screen, picker and PDF share a 16-unit repeating tile.
static bool pattern_tile(GraphicsPath& tile, PatternKind kind) {
    const auto line = [&](int x, int y, int u, int v) {
        tile.StartFigure();
        tile.AddLine(x,y,u,v);
    };
    switch (kind) {
    case PatternKind::slash: case PatternKind::backslash: case PatternKind::mesh:
        for (int offset : {-8,8}) {
            if (kind != PatternKind::backslash) line(-2,18+offset,18,-2+offset);
            if (kind != PatternKind::slash) line(-2,-2+offset,18,18+offset);
        }
        break;
    case PatternKind::dots: tile.AddEllipse(6,6,4,4); return true;
    case PatternKind::horizontal: line(-1,8,17,8); break;
    case PatternKind::vertical: line(8,-1,8,17); break;
    case PatternKind::grid: line(-1,8,17,8); line(8,-1,8,17); break;
    case PatternKind::checker:
        tile.AddRectangle(Rect(0,0,8,8)); tile.AddRectangle(Rect(8,8,8,8)); return true;
    case PatternKind::brick:
        line(-1,4,17,4); line(-1,12,17,12);
        line(4,4,4,12); line(12,-1,12,4); line(12,12,12,17); break;
    case PatternKind::zigzag:
        tile.AddLine(-2,10,4,4); tile.AddLine(4,4,12,12); tile.AddLine(12,12,18,6); break;
    case PatternKind::cross: line(4,8,12,8); line(8,4,8,12); break;
    case PatternKind::rings: tile.AddEllipse(3,3,10,10); break;
    }
    return false;
}

void paint_pattern(Graphics& g, const GraphicsPath& path, Bounds frame, const FillPattern& pattern, double scale) {
    const int pixels = std::clamp(static_cast<int>(std::ceil(pattern.spacing * scale)), 16, 512);
    Bitmap bitmap(pixels, pixels, PixelFormat32bppPARGB);
    {
        Graphics tile(&bitmap);
        tile.Clear(Color(0u));
        tile.SetSmoothingMode(SmoothingModeAntiAlias);
        tile.SetPixelOffsetMode(PixelOffsetModeHalf);
        tile.ScaleTransform(pixels/16.f, pixels/16.f);
        GraphicsPath motif;
        if (pattern_tile(motif, pattern.kind)) {
            SolidBrush brush(Color(pattern.color));
            tile.FillPath(&brush, &motif);
        } else {
            Pen pen(Color(pattern.color), 1.25f);
            tile.DrawPath(&pen, &motif);
        }
    }
    TextureBrush brush(&bitmap, WrapModeTile);
    brush.TranslateTransform(REAL(frame.left), REAL(frame.top));
    const REAL ratio = REAL(pattern.spacing)/pixels;
    brush.ScaleTransform(ratio,ratio);
    g.FillPath(&brush, &path);
}

COLORREF default_icon_color(const Document& doc, std::size_t index, const ui::Context& ui) {
    std::vector<const Shape*> layers;
    for (const auto& shape : std::span(doc.shapes).first(index))
        if (covers_background(shape)) layers.push_back(&shape);
    const auto b = bounds(doc.shapes[index]);
    const auto shade = background_at(doc, {(b.left + b.right) / 2, (b.top + b.bottom) / 2}, ui);
    const auto ink = icon_ink(layers, b, color(ui.colors().text), shade);
    return RGB(ink.GetR(), ink.GetG(), ink.GetB());
}

namespace {
void paint_annotations(Graphics& g, const ui::Context& ui, const Document& doc,
                       const std::vector<ConnectorDrawing>* connectors, const std::optional<RectF>& artboard,
                       Bounds viewport, Bounds visible, REAL scale, REAL unit, int selected, int hovered,
                       std::optional<Point> snapped, std::span<const int> additional, GuideVisibility visibility,
                       std::uint32_t multiSelectionArgb, bool editing) {
    const auto drawing_at = [&](int index) -> const ConnectorDrawing* {
        return doc.shapes[index].connector ? &(*connectors)[index] : nullptr;
    };

    if (editing && artboard) {
        Pen border(color(ui.colors().border), 1.f / scale);
        g.DrawRectangle(&border, *artboard);
    }

    const bool guidesOnScreen = !doc.artboard || (doc.artboard->left < visible.right && doc.artboard->right > visible.left &&
        doc.artboard->top < visible.bottom && doc.artboard->bottom > visible.top);
    if (guidesOnScreen && visibility.transparency < 100 &&
        (visibility.horizontal || visibility.vertical) && (doc.guides || hovered >= 0)) {
        const auto guideState = g.Save();
        if (artboard) g.SetClip(*artboard, CombineModeIntersect);
        g.SetSmoothingMode(SmoothingModeNone);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        const REAL guidePixel = 1.f / scale;
        if (doc.guides) paint_guides(g, *doc.guides, visible, viewport, ui, guidePixel, visibility);
        if (hovered >= 0 && !doc.shapes[hovered].connector)
            paint_center_guides(g, doc.shapes[hovered], ui, guidePixel, visibility);
        g.Restore(guideState);
    }

    if (selected < 0 && !snapped) return;
    Pen edge(color(ui.colors().focus), 1.5f * unit);
    bool outlinedGroup = false;
    if (selected >= 0 && !additional.empty()) {
        const auto group = doc.shapes[selected].component;
        if (group && std::ranges::all_of(additional, [&](int index) { return doc.shapes[index].component == group; })) {
            auto frame = drawing_at(selected) ? drawing_at(selected)->route.bounds() : bounds(doc.shapes[selected]);
            for (const int index : additional) {
                const auto part = drawing_at(index) ? drawing_at(index)->route.bounds() : bounds(doc.shapes[index]);
                frame.left = std::min(frame.left, part.left);
                frame.top = std::min(frame.top, part.top);
                frame.right = std::max(frame.right, part.right);
                frame.bottom = std::max(frame.bottom, part.bottom);
            }
            g.DrawRectangle(&edge, RectF(static_cast<REAL>(frame.left), static_cast<REAL>(frame.top),
                static_cast<REAL>(frame.right - frame.left), static_cast<REAL>(frame.bottom - frame.top)));
            const auto grips = group_grips(frame);
            SolidBrush fill(color(ui.colors().canvas));
            for (int i = 0; i < 8; ++i) {
                const auto p = native(grips[i]);
                const RectF rect(p.X - 3.5f * unit, p.Y - 3.5f * unit, 7.f * unit, 7.f * unit);
                g.FillRectangle(&fill, rect);
                g.DrawRectangle(&edge, rect);
            }
            outlinedGroup = true;
        }
    }
    if (!outlinedGroup && !additional.empty() && selected >= 0) {
        Pen backdrop(Color(20, 22, 28), 4.f * unit);
        Pen neon(Color(multiSelectionArgb), 2.f * unit);
        const auto outline = [&](int index) {
            GraphicsPath path;
            if (const auto drawing = drawing_at(index)) connector_path(path, doc.shapes[index], *drawing, false);
            else shape_path(path, doc.shapes[index]);
            g.DrawPath(&backdrop, &path);
            g.DrawPath(&neon, &path);
        };
        for (const auto index : additional) outline(index);
        outline(selected);
        edge.SetColor(Color(multiSelectionArgb));
    }
    if (!outlinedGroup && selected >= 0) {
        const auto& shape = doc.shapes[selected];
        if (additional.empty() && (shape.kind == Kind::icon || !shape.strokeColor || !shape.visible_stroke())) {
            GraphicsPath path;
            if (const auto drawing = drawing_at(selected)) connector_path(path, shape, *drawing, false);
            else shape_path(path, shape);
            g.DrawPath(&edge, &path);
        }
        SolidBrush handle(color(ui.colors().canvas));
        const auto diamond_at = [&](Point point) {
            const auto p = native(point);
            const auto radius = 4.f * unit;
            const PointF diamond[]{{p.X - radius, p.Y}, {p.X, p.Y - radius},
                                   {p.X + radius, p.Y}, {p.X, p.Y + radius}};
            g.FillPolygon(&handle, diamond, 4);
            g.DrawPolygon(&edge, diamond, 4);
        };
        if (additional.empty() && !shape.locked) {
            for (int i = 0; i < edge_grip_count(shape.kind); ++i)
                if (const auto grip = edge_grip(shape, i)) diamond_at(grip->middle);
        }
        for (int i = 0; i < anchor_count(shape.kind); ++i) {
            const auto drawing = drawing_at(selected);
            const auto p = native(drawing ? (i ? drawing->route.points.back() : drawing->route.points.front()) : anchor(shape, i));
            const RectF rect(p.X - 3.5f * unit, p.Y - 3.5f * unit, 7.f * unit, 7.f * unit);
            g.FillRectangle(&handle, rect);
            g.DrawRectangle(&edge, rect);
        }
        if (const auto drawing = drawing_at(selected); drawing && additional.empty()) {
            const auto& points = drawing->route.points;
            for (std::size_t i = 1; i + 1 < points.size(); ++i) {
                if (points[i] == points.front() || points[i] == points.back()) continue;
                diamond_at(points[i]);
            }
        }
    }
    if (snapped) {
        const auto p = native(*snapped);
        g.DrawEllipse(&edge, p.X - 7.f * unit, p.Y - 7.f * unit, 14.f * unit, 14.f * unit);
    }
}

std::unique_ptr<Brush> gradient_brush(const Gradient& gradient, Color start, Bounds b, double padding = 0) {
    Color end(gradient.endColor);
    if (gradient.direction == GradientDirection::rightToLeft || gradient.direction == GradientDirection::outsideIn)
        std::swap(start, end);
    const auto cx = static_cast<REAL>((b.left + b.right) / 2);
    const auto cy = static_cast<REAL>((b.top + b.bottom) / 2);
    const auto rx = static_cast<REAL>(std::max(.5, (b.right - b.left) / 2 + padding));
    const auto ry = static_cast<REAL>(std::max(.5, (b.bottom - b.top) / 2 + padding));
    if (gradient.direction == GradientDirection::leftToRight || gradient.direction == GradientDirection::rightToLeft) {
        auto brush = std::make_unique<LinearGradientBrush>(PointF(cx - rx, cy), PointF(cx + rx, cy), start, end);
        brush->SetWrapMode(WrapModeTileFlipX);
        return brush;
    }
    // Cover the corners too. The final color starts at the inscribed ellipse.
    GraphicsPath extent;
    extent.AddEllipse(cx - 1.5f * rx, cy - 1.5f * ry, 3 * rx, 3 * ry);
    auto brush = std::make_unique<PathGradientBrush>(&extent);
    brush->SetCenterPoint(PointF(cx, cy));
    Color colors[]{end, end, start};
    REAL positions[]{0.f, 1.f / 3, 1.f};
    brush->SetInterpolationColors(colors, positions, 3);
    return brush;
}

template<class Draw>
void paint_layer(Graphics& scene, Bounds b, double margin, REAL scale, int transparency, Draw draw) {
    // An image fill can itself be inside a tiled object layer.
    Matrix transform;
    scene.GetTransform(&transform);
    const auto state = scene.Save();
    scene.ResetTransform();
    RectF clip;
    scene.GetVisibleClipBounds(&clip);
    const auto x = [&](double v) { return std::clamp(v * scale + transform.OffsetX(), double(clip.X), double(clip.GetRight())); };
    const auto y = [&](double v) { return std::clamp(v * scale + transform.OffsetY(), double(clip.Y), double(clip.GetBottom())); };
    margin += 2 / scale;
    const int left = static_cast<int>(std::floor(x(b.left - margin)));
    const int top = static_cast<int>(std::floor(y(b.top - margin)));
    const int right = static_cast<int>(std::ceil(x(b.right + margin)));
    const int bottom = static_cast<int>(std::ceil(y(b.bottom + margin)));
    if (right <= left || bottom <= top) {
        scene.Restore(state);
        return;
    }
    ColorMatrix alpha{};
    for (int i = 0; i < 5; ++i) alpha.m[i][i] = 1;
    alpha.m[3][3] = (100 - transparency) / 100.f;
    ImageAttributes attributes;
    attributes.SetColorMatrix(&alpha);
    scene.SetInterpolationMode(InterpolationModeNearestNeighbor);
    scene.SetPixelOffsetMode(PixelOffsetModeHalf);
    constexpr int tile = 1024;
    for (int row = top; row < bottom; row += tile) {
        for (int col = left; col < right; col += tile) {
            const int w = std::min(tile, right - col), h = std::min(tile, bottom - row);
            Bitmap image(w, h, PixelFormat32bppPARGB);
            {
                Graphics layer(&image);
                layer.Clear(Color(0u));
                layer.SetPageUnit(UnitPixel);
                layer.SetSmoothingMode(SmoothingModeAntiAlias);
                layer.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
                layer.TranslateTransform(static_cast<REAL>(-col), static_cast<REAL>(-row));
                layer.MultiplyTransform(&transform);
                draw(layer);
            }
            scene.DrawImage(&image, Gdiplus::Rect(col, row, w, h), 0, 0, w, h, UnitPixel, &attributes);
        }
    }
    scene.Restore(state);
}

RectF object_frame(const Shape& shape, const Bounds& b, GraphicsPath& path, Matrix& orientation) {
    const REAL cx = static_cast<REAL>((b.left + b.right) / 2);
    const REAL cy = static_cast<REAL>((b.top + b.bottom) / 2);
    orientation.Translate(cx, cy);
    if (shape.rotationDegrees) orientation.Rotate(static_cast<REAL>(shape.rotationDegrees));
    if (shape.flipX || shape.flipY) orientation.Scale(shape.flipX ? -1.f : 1.f, shape.flipY ? -1.f : 1.f);
    const auto width = static_cast<REAL>(b.right - b.left), height = static_cast<REAL>(b.bottom - b.top);
    RectF local(-width / 2, -height / 2, width, height);
    if (shape.rotationDegrees || shape.flipX || shape.flipY) {
        std::unique_ptr<Matrix> inverse(orientation.Clone());
        // GetBounds(matrix) can transform the axis-aligned bounding box,
        // pushing corner-aligned text outside a rotated rectangle.
        std::unique_ptr<GraphicsPath> localPath(path.Clone());
        if (!inverse || inverse->Invert() != Ok || !localPath ||
            localPath->Transform(inverse.get()) != Ok || localPath->GetBounds(&local) != Ok) return RectF{};
    }
    return local;
}
RectF image_crop(const Shape& shape, const RectF& box, Bitmap& bitmap) {
    const auto width = static_cast<double>(bitmap.GetWidth()), height = static_cast<double>(bitmap.GetHeight());
    if (shape.stretchImage) return RectF(0, 0, static_cast<REAL>(width), static_cast<REAL>(height));
    const double reference = image_reference_length(shape, {box.X, box.Y, box.GetRight(), box.GetBottom()});
    const double ratio = std::max({box.Width / width, box.Height / height, reference / std::max(width, height)});
    const auto cropWidth = static_cast<REAL>(box.Width / ratio), cropHeight = static_cast<REAL>(box.Height / ratio);
    return RectF(static_cast<REAL>((width - cropWidth) / 2), static_cast<REAL>((height - cropHeight) / 2),
                 cropWidth, cropHeight);
}
struct TextLayout {
    Matrix orientation;
    RectF box;
    StringFormat format;
    std::wstring normalized;
    std::wstring_view text;
    Color ink;

    bool prepare(Graphics& g, const Shape& shape, const Bounds& b, GraphicsPath& path,
                 const Document& doc, const ui::Context& ui, CanvasResources& resources,
                 std::span<const Shape* const> layers, std::optional<Font>& textFont) {
        const auto defaultInk = color(ui.colors().text);
        const auto local = object_frame(shape, b, path, orientation);
        if (local.Width <= 0 || local.Height <= 0) return false;
        const auto size = static_cast<REAL>(shape.textSize);
        if (!textFont || textFont->GetSize() != size)
            textFont.emplace(L"Segoe UI", size, FontStyleRegular, UnitPixel);
        Color fill = shape.fillColor ? Color(*shape.fillColor) : defaultInk;

        format.SetFormatFlags(shape.wrapText ? StringFormatFlagsLineLimit : StringFormatFlagsNoWrap);
        format.SetTrimming(StringTrimmingEllipsisCharacter);
        constexpr StringAlignment align[]{StringAlignmentNear, StringAlignmentCenter, StringAlignmentFar};
        const int column = textColumn(shape.textPlacement), row = textRow(shape.textPlacement);
        format.SetAlignment(align[column]);
        format.SetLineAlignment(align[row]);
        const REAL padding = std::min(12.f, local.Width / 8);
        const REAL yPad = row == 1 ? 0.f : std::clamp(local.Height - textFont->GetHeight(&g), 0.f, 12.f);
        box = RectF(local.X + padding, local.Y + (row == 0 ? yPad : 0),
                        local.Width - 2 * padding, local.Height - yPad);
        const auto sampleAt = [size](REAL span, int index) {
            return span / 2 + (index - 1) * std::max(0.f, (span - size) / 2);
        };
        PointF inkSample{box.X + sampleAt(box.Width, column), box.Y + sampleAt(box.Height, row)};
        if (shape.image) {
            if (auto* bitmap = resources.image(shape.image)) {
                const auto crop = image_crop(shape, local, *bitmap);
                Color sample;
                const auto x = static_cast<UINT>(crop.X + crop.Width * (inkSample.X - local.X) / local.Width);
                const auto y = static_cast<UINT>(crop.Y + crop.Height * (inkSample.Y - local.Y) / local.Height);
                if (bitmap->GetPixel(x, y, &sample) == Ok && sample.GetA() >= 128) fill = sample;
            }
        }
        orientation.TransformPoints(&inkSample, 1);
        const Point sample{inkSample.X, inkSample.Y};
        ink = ink_over(layers, sample, fill, defaultInk, background_at(doc, sample, ui), defaultInk);
        if (shape.wrapText && box.Height < textFont->GetHeight(&g))
            format.SetFormatFlags(StringFormatFlagsNoWrap);

        text = shape.text;
        if (text.find(L'\r') != std::wstring_view::npos) {
            normalized = with_line_breaks(text, L"\n");
            text = normalized;
        }
        return true;
    }

    bool outline(Font& font, GraphicsPath& glyphs) {
        FontFamily family;
        return font.GetFamily(&family) == Ok &&
            glyphs.AddString(text.data(), static_cast<INT>(text.size()), &family, FontStyleRegular,
                             font.GetSize(), box, &format) == Ok && glyphs.Transform(&orientation) == Ok;
    }
};

void paint_scene(Graphics& scene, RECT area, RECT clip, const ui::Context& ui, const Document& doc,
                  CanvasResources& resources, int selected, int hovered, Point offset, double zoom, std::optional<Point> snapped,
                  std::span<const int> additional, GuideVisibility visibility,
                  std::uint32_t multiSelectionArgb, bool editing, bool annotations, std::span<const int> only = {},
                  bool printing = false, PdfPage* pdf = nullptr) {
    const auto scale = static_cast<REAL>(ui.dpi() * zoom / ui::baseDpi);
    scene.SetPageUnit(UnitPixel);
    scene.SetSmoothingMode(printing ? SmoothingModeNone : SmoothingModeAntiAlias);
    const auto unit = static_cast<REAL>(1 / zoom);
    scene.ScaleTransform(scale, scale);
    scene.TranslateTransform(static_cast<REAL>(offset.x), static_cast<REAL>(offset.y));
    std::optional<RectF> artboard;
    if (doc.artboard) {
        const auto b = *doc.artboard;
        artboard.emplace(static_cast<REAL>(b.left), static_cast<REAL>(b.top),
                         static_cast<REAL>(b.right - b.left), static_cast<REAL>(b.bottom - b.top));
        if (!editing && only.empty() && !printing) scene.SetClip(*artboard);
    }
    const Bounds visible{clip.left / scale - offset.x, clip.top / scale - offset.y,
                         clip.right / scale - offset.x, clip.bottom / scale - offset.y};
    const Bounds viewport{-offset.x, -offset.y, area.right / scale - offset.x, area.bottom / scale - offset.y};
    const auto defaultInk = color(ui.colors().text);
    SolidBrush ink(defaultInk);
    Pen stroke(defaultInk, 2.f);
    const auto defaultJoin = stroke.GetLineJoin();
    // Only retain geometry within this paint. Normalized paths can be reused
    // at different positions and sizes without retaining stale document data.
    std::unordered_map<const Contours*,std::unique_ptr<GraphicsPath>> shared;
    auto scene_path=[&](GraphicsPath& path,const Shape& s) {
        if (!s.contours || s.contours.use_count()==1 || !editing || pdf || printing) {
            shape_path(path,s);
            return;
        }
        auto& model=shared[s.contours.get()];
        if (!model) {
            model=std::make_unique<GraphicsPath>();
            std::vector<PointF> points;
            for (const auto& contour:*s.contours) {
                points.clear();
                points.reserve(contour.size());
                for (auto p:contour) points.push_back(native(p));
                model->AddPolygon(points.data(),static_cast<INT>(points.size()));
            }
        }
        const auto a=s.points[0], b=s.points[1];
        Matrix mat(static_cast<REAL>(b.x-a.x),0,0,static_cast<REAL>(b.y-a.y),
                   static_cast<REAL>(a.x),static_cast<REAL>(a.y));
        path.AddPath(model.get(),FALSE);
        path.Transform(&mat);
    };
    std::optional<Font> textFont;
    std::vector<const Shape*> layers;
    const auto paint_image = [&](Graphics& g, const Shape& shape, const Bounds& b, GraphicsPath& path) {
        Matrix orientation;
        const auto box = object_frame(shape, b, path, orientation);
        if (box.Width <= 0 || box.Height <= 0) return;
        auto* bitmap = resources.image(shape.image);
        if (!bitmap) return;
        const auto crop = image_crop(shape, box, *bitmap);
        const auto state = g.Save();
        g.SetClip(&path, CombineModeIntersect);
        g.MultiplyTransform(&orientation);
        g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
        ImageAttributes edges;
        edges.SetWrapMode(WrapModeTileFlipXY);
        g.DrawImage(bitmap, box, crop.X, crop.Y, crop.Width, crop.Height, UnitPixel, &edges);
        g.Restore(state);
    };
    const auto paint_text = [&](Graphics& g, const Shape& shape, const Bounds& b, GraphicsPath& path) {
        if (shape.text.empty() || (editing && zoom * shape.textSize < 1)) return;
        TextLayout layout;
        if (!layout.prepare(g, shape, b, path, doc, ui, resources, layers, textFont)) return;
        if (pdf) {
            GraphicsPath glyphs(FillModeWinding);
            if (!layout.outline(*textFont, glyphs)) { pdf->invalidate(); return; }
            pdf->push();
            pdf->clip(path);
            pdf->paint(glyphs, layout.ink);
            pdf->pop();
        } else {
            const auto state = g.Save();
            g.SetClip(&path, CombineModeIntersect);
            g.MultiplyTransform(&layout.orientation);
            ink.SetColor(layout.ink);
            g.DrawString(layout.text.data(), static_cast<INT>(layout.text.size()), &*textFont, layout.box, &layout.format, &ink);
            g.Restore(state);
        }
    };

    std::optional<Pen> iconStroke;
    const auto attenuate = [](Color color, int transparency) {
        return Color(static_cast<BYTE>(MulDiv(color.GetA(), 100 - transparency, 100)),
                     color.GetR(), color.GetG(), color.GetB());
    };
    const auto neon_ink = [&](const Shape& shape) {
        const auto& effect = *shape.neon;
        return effect.color ? Color(*effect.color) :
            attenuate(Color(resources.neon_color(shape, defaultInk.GetValue())), effect.autoTransparency);
    };
    // GDI+ clamps a subpixel pen to one device pixel. Preserve its coverage
    // without changing the document, filled arrowheads or vector output.
    const auto raster_stroke = [&](Pen& pen, Color pigment, std::optional<Gradient> ramp,
                                   Bounds frame, double padding, double width, StrokeStyle style, double localScale = 1.) {
        const auto dashUnit = std::max(1., width);
        const auto pixels = width * scale;
        if (pixels < 1 && !printing) {
            const auto fade = [pixels](Color c) {
                return Color(static_cast<BYTE>(std::lround(c.GetA() * pixels)), c.GetR(), c.GetG(), c.GetB());
            };
            pigment = fade(pigment);
            if (ramp) ramp->endColor = fade(Color(ramp->endColor)).GetValue();
            width = 1. / scale;
        }
        if (ramp) {
            const auto brush = gradient_brush(*ramp, pigment, frame, padding);
            if (brush) pen.SetBrush(brush.get());
            else pen.SetColor(pigment);
        } else pen.SetColor(pigment);
        pen.SetWidth(static_cast<REAL>(width / localScale));
        // GDI+ measures dashes in pen widths. Keep their DIP lengths stable even
        // when a subpixel stroke is widened and faded for the display.
        const auto pattern = stroke_pattern(style);
        if (pattern.empty()) pen.SetDashStyle(DashStyleSolid);
        else {
            REAL lengths[6]{};
            for (size_t i = 0; i < pattern.size(); ++i)
                lengths[i] = static_cast<REAL>(pattern[i] * dashUnit / width);
            pen.SetDashPattern(lengths, static_cast<INT>(pattern.size()));
        }
    };
    const auto draw_shape = [&](Graphics& g, const Shape& shape) {
        const auto b = bounds(shape);
        const auto join = shape.strokeWidth ? LineJoinRound : defaultJoin;
        const auto outline = shape.kind == Kind::line ? shape.stroke_dip() : visible_outline_width(shape);
        const auto bleed = 1 + (shape.neon ? shape.neon->radius +
            outline / 2 * (join == LineJoinMiter || join == LineJoinMiterClipped ? stroke.GetMiterLimit() : 1.)
            : shape.stroke_dip() / 2.0);
        if (b.right < visible.left - bleed || b.left > visible.right + bleed ||
            b.bottom < visible.top - bleed || b.top > visible.bottom + bleed) return;
        if (shape.kind == Kind::icon) {
            const auto frame = frame_bounds(shape);
            const auto size = std::min(frame.right - frame.left, frame.bottom - frame.top);
            if (size * scale < 1) return;
            const auto pigment = shape.strokeColor ? Color(*shape.strokeColor) :
                attenuate(icon_ink(layers, b, defaultInk, background_at(doc, {(b.left + b.right) / 2, (b.top + b.bottom) / 2}, ui)),
                          shape.strokeTransparency);
            if (!shape.visible_stroke()) return;
            const auto& paths = resources.get(shape.icon);
            const auto state = g.Save();
            g.TranslateTransform(static_cast<REAL>((b.left + b.right) / 2),
                                 static_cast<REAL>((b.top + b.bottom) / 2));
            if (shape.rotationDegrees) g.RotateTransform(static_cast<REAL>(shape.rotationDegrees));
            if (shape.flipX || shape.flipY) g.ScaleTransform(shape.flipX ? -1.f : 1.f, shape.flipY ? -1.f : 1.f);
            g.TranslateTransform(static_cast<REAL>(-size / 2), static_cast<REAL>(-size / 2));
            const auto factor = static_cast<REAL>(size / ui::toolIconPathSize);
            g.ScaleTransform(factor, factor);
            const auto gradient = shape.strokeGradient ? gradient_brush(*shape.strokeGradient, pigment,
                {0, 0, ui::toolIconPathSize, ui::toolIconPathSize}) : nullptr;
            ink.SetColor(pigment);
            Brush* iconBrush = gradient ? gradient.get() : &ink;
            if (pdf) {
                Matrix m;
                g.GetTransform(&m);
                m.Translate(REAL(offset.x * -1), REAL(offset.y * -1), MatrixOrderAppend);
                const auto iconPart = [&](const auto& part, double width) {
                    if (!part) return;
                    std::unique_ptr<GraphicsPath> transformed(part->Clone());
                    if (!transformed || transformed->Transform(&m) != Ok) pdf->invalidate();
                    else pdf->paint(*transformed, pigment, width, shape.strokeGradient, b, true, shape.strokeStyle);
                };
                iconPart(paths.interior, 0);
                iconPart(paths.outline, shape.strokeWidth ? shape.stroke_dip() : size / ui::metrics::commandIcon);
                g.Restore(state);
                return;
            }
            if (paths.interior) {
                g.FillPath(iconBrush, paths.interior.get());
            }
            if (paths.outline) {
                if (!iconStroke) {
                    iconStroke.emplace(pigment, static_cast<REAL>(ui::toolIconPathSize) / ui::metrics::commandIcon);
                    iconStroke->SetLineCap(LineCapRound, LineCapRound, DashCapRound);
                    iconStroke->SetLineJoin(LineJoinRound);
                }
                raster_stroke(*iconStroke, pigment, shape.strokeGradient,
                    {0,0,ui::toolIconPathSize,ui::toolIconPathSize}, 0,
                    shape.strokeWidth ? shape.stroke_dip() : size / ui::metrics::commandIcon, shape.strokeStyle, factor);
                g.DrawPath(&*iconStroke, paths.outline.get());
            }
            g.Restore(state);
            return;
        }
        GraphicsPath path;
        scene_path(path, shape);
        if (const auto& effect = shape.neon) {
            const Color hue = neon_ink(shape);
            const auto glow = [&](Graphics& target, double sampling) {
                paint_neon_glow(target, path, b, viewport, visible, sampling, join, outline, hue, *effect,
                                has_fill(shape.kind), nullptr, editing ? &resources.neon_cache() : nullptr);
            };
            if (pdf) pdf->raster({b.left-bleed,b.top-bleed,b.right+bleed,b.bottom+bleed}, glow);
            else glow(g, scale);
        }
        if (shape.kind != Kind::line && shape.fillTransparency < 100) {
            const auto fill = shape.fillColor ? Color(*shape.fillColor) : defaultInk;
            ink.SetColor(fill);
            const auto gradient = shape.fillGradient ? gradient_brush(*shape.fillGradient, fill, b) : nullptr;
            const auto draw_fill = [&](Graphics& target) {
                target.FillPath(gradient ? gradient.get() : &ink, &path);
                if (shape.image) paint_image(target, shape, b, path);
                if (shape.pattern) paint_pattern(target, path, b, *shape.pattern, scale);
            };
            if (pdf) {
                if (shape.fillTransparency) pdf->begin_group();
                pdf->paint(path, fill, 0, shape.fillGradient, b);
                if (shape.image) pdf->raster(b, [&](Graphics& target, double) { paint_image(target, shape, b, path); });
                if (shape.pattern) {
                    GraphicsPath tile;
                    const bool filled = pattern_tile(tile, shape.pattern->kind);
                    pdf->pattern(path, b, *shape.pattern, tile, filled);
                }
                if (shape.fillTransparency) pdf->end_group(shape.fillTransparency);
            } else if (shape.fillTransparency) paint_layer(g, b, 0, scale, shape.fillTransparency, draw_fill);
            else draw_fill(g);
        }
        if (shape.visible_stroke() && (shape.kind == Kind::line || shape.strokeColor || shape.strokeWidth)) {
            const auto pigment = shape.strokeColor ? Color(*shape.strokeColor) : attenuate(defaultInk, shape.strokeTransparency);
            const auto pad = shape.stroke_dip() / 2;
            if (pdf) {
                pdf->paint(path, pigment, shape.stroke_dip(), shape.strokeGradient,
                           {b.left-pad,b.top-pad,b.right+pad,b.bottom+pad}, join == LineJoinRound, shape.strokeStyle);
            } else {
                raster_stroke(stroke, pigment, shape.strokeGradient, b, pad, shape.stroke_dip(), shape.strokeStyle);
                stroke.SetLineJoin(join);
                g.DrawPath(&stroke, &path);
            }
        }
        if (shape.kind != Kind::line) paint_text(g, shape, b, path);
    };
    const auto connectorDrawings = resources.connector_drawings(doc);
    const auto drawing_at = [&](int index) -> const ConnectorDrawing* {
        return doc.shapes[index].connector ? &(*connectorDrawings)[index] : nullptr;
    };
    const auto draw_object = [&](Graphics& g, const Shape& shape, const ConnectorDrawing* drawing) {
        if (drawing) {
            const auto b = drawing->route.bounds();
            const auto width = shape.stroke_dip();
            const auto reach = std::max(9 + width * 2.3, drawing->jumpReach + width / 2.);
            const auto margin = reach + (shape.neon ? shape.neon->radius : 0);
            if (b.right < visible.left - margin || b.left > visible.right + margin ||
                b.bottom < visible.top - margin || b.top > visible.bottom + margin) return;
            const auto pigment = shape.strokeColor ? Color(*shape.strokeColor) : attenuate(defaultInk, shape.strokeTransparency);
            if (!width || (!shape.visible_stroke() && !shape.neon)) return;
            GraphicsPath path;
            GraphicsPath filledHeads(FillModeWinding);
            connector_ink_paths(path, filledHeads, shape, *drawing);
            if (const auto& effect = shape.neon) {
                auto extent = b;
                for (const auto part : {&path, &filledHeads}) {
                    RectF p;
                    if (part->GetPointCount() && part->GetBounds(&p) == Ok)
                        extent = {std::min(extent.left, double(p.X)), std::min(extent.top, double(p.Y)),
                                  std::max(extent.right, double(p.GetRight())), std::max(extent.bottom, double(p.GetBottom()))};
                }
                const Color hue = neon_ink(shape);
                const auto glow = [&](Graphics& target, double sampling) {
                    paint_neon_glow(target, path, extent, viewport, visible, sampling, LineJoinRound, width, hue, *effect,
                                    false, &filledHeads, editing ? &resources.neon_cache() : nullptr);
                };
                if (pdf) pdf->raster({b.left-margin,b.top-margin,b.right+margin,b.bottom+margin}, glow);
                else glow(g, scale);
            }
            if (pdf) {
                const Bounds box{b.left-reach,b.top-reach,b.right+reach,b.bottom+reach};
                pdf->paint(path, pigment, width, shape.strokeGradient, box, true, shape.strokeStyle);
                pdf->paint(filledHeads, pigment, 0, shape.strokeGradient, box);
                return;
            }
            raster_stroke(stroke, pigment, shape.strokeGradient, b, reach, width, shape.strokeStyle);
            stroke.SetLineJoin(LineJoinRound);
            g.DrawPath(&stroke, &path);
            if (filledHeads.GetPointCount()) {
                const auto gradient = shape.strokeGradient ? gradient_brush(*shape.strokeGradient, pigment, b, reach) : nullptr;
                ink.SetColor(pigment);
                g.FillPath(gradient ? gradient.get() : &ink, &filledHeads);
            }
        } else draw_shape(g, shape);
    };
    for (int i = 0; i < static_cast<int>(doc.shapes.size()); ++i) {
        const auto& shape = doc.shapes[i];
        if (!only.empty() && !std::ranges::binary_search(only, i)) {
            if (covers_background(shape)) layers.push_back(&shape);
            continue;
        }
        const auto drawing = drawing_at(i);
        if (pdf && shape.transparency > 0 && shape.transparency < 100) {
            pdf->begin_group();
            draw_object(scene, shape, drawing);
            pdf->end_group(shape.transparency);
        } else if (!shape.transparency) {
            draw_object(scene, shape, drawing);
        } else if (shape.transparency < 100) {
            // Composite once so text, image, stroke and fill share the same opacity.
            const auto b = drawing ? drawing->route.bounds() : bounds(shape);
            const auto width = shape.stroke_dip();
            const auto margin = (shape.neon ? shape.neon->radius : 0) +
                (drawing ? std::max(9 + width * 2.3, drawing->jumpReach + width / 2.) :
                 shape.kind == Kind::icon ? std::max<double>(width, b.right - b.left) : width * 5.);
            paint_layer(scene, b, margin, scale, shape.transparency,
                        [&](Graphics& layer) { draw_object(layer, shape, drawing); });
        }
        if (covers_background(shape)) layers.push_back(&shape);
    }
    if (editing) {
        Pen hint(color(ui.high_contrast() ? ui.colors().text : ui.colors().muted), 1.f / scale);
        hint.SetDashStyle(DashStyleDash);
        for (int i = 0; i < static_cast<int>(doc.shapes.size()); ++i) {
            if (!only.empty() && !std::ranges::binary_search(only, i)) continue;
            const auto& shape = doc.shapes[i];
            if (shape.transparency < 100) {
                if (has_fill(shape.kind) && shape.fillTransparency < 100 && (shape.image || !shape.fillColor || (*shape.fillColor >> 24) ||
                    (shape.pattern && (shape.pattern->color >> 24)) || (shape.fillGradient && (shape.fillGradient->endColor >> 24)))) continue;
                if (shape.visible_stroke() && (!has_fill(shape.kind) || shape.strokeColor || shape.strokeWidth)) continue;
            }
            GraphicsPath path;
            if (const auto drawing = drawing_at(i)) connector_path(path, shape, *drawing, false);
            else shape_path(path, shape);
            scene.DrawPath(&hint, &path);
        }
    }
    if (annotations)
        paint_annotations(scene, ui, doc, connectorDrawings.get(), artboard, viewport, visible, scale, unit,
                          selected, hovered, snapped, additional, visibility, multiSelectionArgb, editing);
}

} // namespace

std::wstring outline_selection(Document& doc, std::vector<int>& indices, const ui::Context& ui,
                               CanvasResources& resources, BatchUndo& before) {
    using namespace Gdiplus;
    std::ranges::sort(indices);
    if (indices.empty() || indices.front() < 0 || static_cast<size_t>(indices.back()) >= doc.shapes.size() ||
        std::adjacent_find(indices.begin(), indices.end()) != indices.end()) return L"문구가 있는 도형을 선택하세요.";
    auto members = expand_groups(doc, indices);
    std::vector<int> targets;
    for (int i : members) {
        const auto& s = doc.shapes[i];
        if (s.locked) return L"잠금을 해제한 뒤 문구를 변환하세요.";
        if (has_fill(s.kind) && s.text.find_first_not_of(L" \t\r\n") != std::wstring::npos) targets.push_back(i);
    }
    if (targets.empty()) return L"표시 문구가 있는 도형을 선택하세요.";
    if (doc.shapes.size()+targets.size()>maxShapes) return L"변환 후 도형 수가 한도를 초과합니다.";

    // Prepare all outlines before touching the source or its selection.
    Bitmap sample(1,1);
    Graphics graphics(&sample);
    graphics.SetPageUnit(UnitPixel);
    std::optional<Font> font;
    std::vector<const Shape*> layers;
    std::vector<Shape> lettering;
    int scan = 0;
    for (int i : targets) {
        for (;scan<i;++scan) if (covers_background(doc.shapes[scan])) layers.push_back(&doc.shapes[scan]);
        const auto& s = doc.shapes[i];
        GraphicsPath path, glyphs(FillModeWinding);
        shape_path(path, s);
        TextLayout layout;
        std::optional<Shape> outline;
        if (layout.prepare(graphics,s,bounds(s),path,doc,ui,resources,layers,font) &&
            layout.outline(*font,glyphs)) outline = glyph_shape(glyphs);
        if (outline) outline = clip_lettering(*outline,s);
        if (!outline) return std::to_wstring(i+1) + L"번 도형의 문구가 보이지 않거나 너무 복잡합니다. 도형을 키우거나 문구를 나눠 주세요.";
        outline->fillColor = layout.ink.GetValue();
        outline->strokeWidth = 0;
        outline->transparency = s.transparency;
        outline->component = s.component ? s.component : std::make_shared<const Component>(Component::custom);
        if (s.text.size()<=maxLabelLength) outline->label = s.text;
        lettering.push_back(std::move(*outline));
    }
    // Insert directly above each original so foreground objects still occlude it.
    std::vector<Shape> stack;
    stack.reserve(doc.shapes.size()+targets.size());
    std::vector<int> selection;
    selection.reserve(members.size()+targets.size());
    before.insert.reserve(targets.size());
    before.erase.reserve(2*targets.size());
    size_t next = 0, selected = 0;
    for (int i=0; i<static_cast<int>(doc.shapes.size()); ++i) {
        const auto index = static_cast<int>(stack.size());
        if (selected<members.size() && members[selected]==i) {
            selection.push_back(index);
            ++selected;
        }
        if (next==targets.size() || targets[next]!=i) {
            stack.push_back(std::move(doc.shapes[i]));
            continue;
        }
        before.insert.emplace_back(i,std::move(doc.shapes[i]));
        before.erase.push_back(index);
        before.erase.push_back(index+1);
        auto& base = stack.emplace_back(before.insert.back().second);
        base.text.clear();
        base.wrapText = false;
        base.component = lettering[next].component;
        stack.push_back(std::move(lettering[next++]));
        selection.push_back(index+1);
    }
    doc.shapes.swap(stack);
    indices.swap(selection);
    return {};
}

void paint_pdf_page(PdfPage& pdf, const ui::Context& ui, const Document& doc, CanvasResources& resources, Bounds frame) {
    Bitmap metrics(1, 1, PixelFormat32bppPARGB);
    Graphics scene(&metrics);
    const RECT area{0,0,LONG(std::ceil(frame.right-frame.left)),LONG(std::ceil(frame.bottom-frame.top))};
    if (doc.artboardColor || ui.theme() == ui::Theme::dark) {
        GraphicsPath background;
        background.AddRectangle(RectF(REAL(frame.left), REAL(frame.top), REAL(frame.right-frame.left), REAL(frame.bottom-frame.top)));
        pdf.paint(background, color(board_background(doc, ui)));
    }
    paint_scene(scene, area, area, ui, doc, resources, -1, -1, {-frame.left,-frame.top}, 1., {}, {}, {false,false},
                defaultMultiSelectionArgb, false, false, {}, true, &pdf);
}

bool paint_print_page(HDC dc, const ui::Context& ui, const Document& doc, CanvasResources& resources,
                      Bounds frame, bool fitObjects) {
    const int w = GetDeviceCaps(dc, HORZRES), h = GetDeviceCaps(dc, VERTRES);
    const int dx = GetDeviceCaps(dc, LOGPIXELSX), dy = GetDeviceCaps(dc, LOGPIXELSY);
    if (w <= 0 || h <= 0 || dx <= 0 || dy <= 0) return false;
    const double width = frame.right - frame.left, height = frame.bottom - frame.top;
    const auto zoom = std::min(w / width, h * double(dx) / dy / height);
    const RECT area{0, 0, w, std::lround(h * double(dx) / dy)};
    const Point offset{(area.right / zoom - width) / 2 - frame.left,
                       (area.bottom / zoom - height) / 2 - frame.top};
    Graphics scene(dc);
    scene.SetPageUnit(UnitPixel);
    scene.ScaleTransform(1.f, static_cast<REAL>(dy) / dx);
    const RectF page(static_cast<REAL>((frame.left + offset.x) * zoom),
                     static_cast<REAL>((frame.top + offset.y) * zoom),
                     static_cast<REAL>(width * zoom), static_cast<REAL>(height * zoom));
    if (!fitObjects) scene.SetClip(page);
    SolidBrush background(color(board_background(doc, ui)));
    scene.FillRectangle(&background, page);
    paint_scene(scene, area, area, ui, doc, resources, -1, -1, offset, zoom, {}, {}, {false, false},
                defaultMultiSelectionArgb, false, false, {}, true);
    return scene.GetLastStatus() == Ok;
}

void paint_canvas_background(HDC dc, RECT clip, const ui::Context& ui, const Document& doc,
                             Point offset, double zoom, bool editing) {
    const auto& palette=ui.colors();
    // Keep the pasteboard distinct without tinting the artboard or exported pixels.
    const auto surround=ui.high_contrast()?palette.surface:palette.subtle;
    ui::fill(dc,clip,editing && doc.artboard?surround:palette.canvas);
    if (doc.artboard && (editing || doc.artboardColor)) {
        const auto scale = static_cast<REAL>(ui.dpi() * zoom / ui::baseDpi);
        const auto& b = *doc.artboard;
        const RECT frame{std::lround((b.left + offset.x) * scale), std::lround((b.top + offset.y) * scale),
                         std::lround((b.right + offset.x) * scale), std::lround((b.bottom + offset.y) * scale)};
        RECT visible{};
        if (IntersectRect(&visible, &clip, &frame)) ui::fill(dc, visible, board_background(doc, ui));
    }
}

template<class Visit>
static void visit_lock_indicators(const ui::Context& ui, const Document& doc, CanvasResources& resources,
                                  Point offset, double zoom, Visit visit) {
    const double scale = ui.dpi() * zoom / ui::baseDpi;
    const int icon = ui.px(ui::metrics::commandIcon);
    const int pad = ui.px(ui::space::xs);
    const int side = icon + 2 * pad;
    const auto x = [&](double dip) { return std::lround((dip + offset.x) * scale); };
    const auto y = [&](double dip) { return std::lround((dip + offset.y) * scale); };
    std::shared_ptr<const std::vector<ConnectorDrawing>> connectors;
    for (std::size_t i = 0; i < doc.shapes.size(); ++i) {
        const auto& shape = doc.shapes[i];
        if (!shape.locked) continue;
        POINT origin{};
        if (shape.connector || shape.kind == Kind::line) {
            std::span<const Point> points(shape.points.data(), 2);
            if (shape.connector) {
                if (!connectors) connectors = resources.connector_drawings(doc);
                points = (*connectors)[i].route.points;
            }
            if (points.size() < 2) continue;
            std::size_t longest = 1;
            double distance = -1;
            for (std::size_t j = 1; j < points.size(); ++j) {
                const double dx = points[j].x - points[j - 1].x, dy = points[j].y - points[j - 1].y;
                if (const auto squared = dx * dx + dy * dy; squared > distance) {
                    distance = squared;
                    longest = j;
                }
            }
            const auto a = points[longest - 1], b = points[longest];
            origin = {x((a.x + b.x) / 2) - side / 2, y((a.y + b.y) / 2) - side / 2};
        } else {
            const auto b = bounds(shape);
            origin = {x(b.right) - side, y(b.top)};
        }
        const RECT badge{origin.x, origin.y, origin.x + side, origin.y + side};
        visit(static_cast<int>(i), badge, pad);
    }
}

int hit_lock_indicator(POINT point, const ui::Context& ui, const Document& doc,
                       CanvasResources& resources, Point offset, double zoom) {
    int hit = -1;
    // Later badges cover earlier ones, including when their objects don't overlap.
    visit_lock_indicators(ui, doc, resources, offset, zoom, [&](int index, const RECT& badge, int) {
        if (PtInRect(&badge, point)) hit = index;
    });
    return hit;
}

void paint_lock_indicators(HDC dc, RECT clip, const ui::Context& ui, const Document& doc,
                           CanvasResources& resources, Point offset, double zoom) {
    visit_lock_indicators(ui, doc, resources, offset, zoom, [&](int, const RECT& badge, int pad) {
        RECT visible{};
        if (!IntersectRect(&visible, &clip, &badge)) return;
        ui::fill(dc, visible, ui.colors().surface);
        ui::frame(dc, badge, ui.colors().border, 1);
        ui::draw_tool_icon(dc, ui, ui::ToolIcon::lock, {badge.left + pad, badge.top + pad}, ui.colors().text);
    });
}

void paint_canvas(HDC dc, RECT area, RECT clip, const ui::Context& ui, const Document& doc,
                  CanvasResources& resources, int selected, int hovered, Point offset, double zoom,
                  std::optional<Point> snapped, std::span<const int> additional, GuideVisibility visibility,
                  std::uint32_t multiSelectionArgb, bool editing, bool annotations, std::span<const int> only) {
    paint_canvas_background(dc, clip, ui, doc, offset, zoom, editing);
    if (doc.shapes.empty() && !doc.guides && !doc.artboard) {
        RECT label = area;
        label.top += ui.px(30);
        label.bottom = label.top + ui.px(28);
        ui.text(dc, label, L"툴바에서 도형을 추가하세요", ui::Type::body, ui.colors().muted,
                DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        return;
    }
    Graphics graphics(dc);
    graphics.SetClip(Gdiplus::Rect(clip.left, clip.top, clip.right - clip.left, clip.bottom - clip.top));
    paint_scene(graphics, area, clip, ui, doc, resources, selected, hovered, offset, zoom, snapped, additional,
                visibility, multiSelectionArgb, editing, annotations, only);
}

void paint_canvas_annotations(HDC dc, RECT area, RECT clip, const ui::Context& ui, const Document& doc,
                              CanvasResources& resources, int selected, int hovered, Point offset, double zoom,
                              std::optional<Point> snapped, std::span<const int> additional,
                              GuideVisibility visibility, std::uint32_t multiSelectionArgb) {
    if (!doc.guides && !doc.artboard && selected < 0 && hovered < 0 && !snapped) return;
    const auto scale = static_cast<REAL>(ui.dpi() * zoom / ui::baseDpi);
    Graphics g(dc);
    g.SetPageUnit(UnitPixel);
    g.SetClip(Rect(clip.left, clip.top, clip.right - clip.left, clip.bottom - clip.top));
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.ScaleTransform(scale, scale);
    g.TranslateTransform(static_cast<REAL>(offset.x), static_cast<REAL>(offset.y));
    std::optional<RectF> artboard;
    if (doc.artboard) {
        const auto b = *doc.artboard;
        artboard.emplace(static_cast<REAL>(b.left), static_cast<REAL>(b.top),
                         static_cast<REAL>(b.right - b.left), static_cast<REAL>(b.bottom - b.top));
    }
    const Bounds viewport{-offset.x, -offset.y, area.right / scale - offset.x, area.bottom / scale - offset.y};
    const Bounds visible{clip.left / scale - offset.x, clip.top / scale - offset.y,
                         clip.right / scale - offset.x, clip.bottom / scale - offset.y};
    const bool hasSelectedConnector = selected >= 0 && (doc.shapes[selected].connector ||
        std::ranges::any_of(additional, [&](int index) { return bool(doc.shapes[index].connector); }));
    const auto connectors = hasSelectedConnector ? resources.connector_drawings(doc) : nullptr;
    paint_annotations(g, ui, doc, connectors.get(), artboard, viewport, visible, scale, static_cast<REAL>(1 / zoom),
                      selected, hovered, snapped, additional, visibility, multiSelectionArgb, true);
}

bool paint_transparent_preview(Bitmap& bitmap, RECT area, const ui::Context& ui, const Document& doc,
                               CanvasResources& resources, Point offset, double zoom, std::span<const int> only, bool editing) {
    Graphics graphics(&bitmap);
    if (graphics.GetLastStatus() != Ok || graphics.Clear(Color(0, 0, 0, 0)) != Ok) return false;
    graphics.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    paint_scene(graphics, area, area, ui, doc, resources, -1, -1, offset, zoom, {}, {}, {false, false},
                defaultMultiSelectionArgb, editing, false, only);
    return graphics.GetLastStatus() == Ok;
}
} // namespace fw3::design
