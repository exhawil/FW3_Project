#include "canvas.hpp"

#include <algorithm>
#include <cmath>
#include <objidl.h>
#include <gdiplus.h>

namespace fw3::design {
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
    if (shape.kind == Kind::ellipse) {
        const auto b = bounds(shape);
        path.AddEllipse(static_cast<REAL>(b.left), static_cast<REAL>(b.top),
                        static_cast<REAL>(b.right - b.left), static_cast<REAL>(b.bottom - b.top));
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

Color color(COLORREF value) { return Color(GetRValue(value), GetGValue(value), GetBValue(value)); }

void paint_guides(Graphics& g, const Guides& guides, Bounds visible, Bounds viewport, const ui::Context& ui,
                  REAL unit, GuideVisibility visibility) {
    const bool dark = ui.theme() == ui::Theme::dark;
    Pen horizontal(color(ui.high_contrast() ? ui.colors().text : dark ? RGB(105, 184, 249) : RGB(37, 104, 186)), unit);
    Pen vertical(color(ui.high_contrast() ? ui.colors().text : dark ? RGB(251, 150, 153) : RGB(175, 62, 78)), unit);
    constexpr REAL dashes[]{6.f, 4.f};
    horizontal.SetDashPattern(dashes, ARRAYSIZE(dashes));
    vertical.SetDashPattern(dashes, ARRAYSIZE(dashes));
    const auto b = guides.reference;
    const auto draw_axis = [&](double start, double size, int gap, double min, double max, auto draw) {
        const double period = size + gap;
        for (double offset : {0.0, size}) {
            if (offset && !gap) break;
            const double base = start + offset;
            for (double value = base + std::ceil((min - base) / period) * period; value <= max; value += period)
                draw(static_cast<REAL>(value));
        }
    };
    if (visibility.vertical)
        draw_axis(b.left, b.right - b.left, guides.verticalGap, visible.left - 2 * unit, visible.right + 2 * unit, [&](REAL x) {
            g.DrawLine(&vertical, x, static_cast<REAL>(viewport.top), x, static_cast<REAL>(viewport.bottom));
        });
    if (visibility.horizontal)
        draw_axis(b.top, b.bottom - b.top, guides.horizontalGap, visible.top - 2 * unit, visible.bottom + 2 * unit, [&](REAL y) {
            g.DrawLine(&horizontal, static_cast<REAL>(viewport.left), y, static_cast<REAL>(viewport.right), y);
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
    Pen horizontal(color(lightBlue), unit);
    Pen vertical(color(lightRed), unit);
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
    if (insideOnly && shape.kind == Kind::line) return false;
    const auto b = bounds(shape);
    const double slop = insideOnly ? 0 : 5 / zoom + 1;
    if (point.x < b.left - slop || point.x > b.right + slop ||
        point.y < b.top - slop || point.y > b.bottom + slop)
        return false;
    GraphicsPath path;
    shape_path(path, shape);
    if (insideOnly) return path.IsVisible(native(point)) != FALSE;
    const Pen pen(Color(0, 0, 0), static_cast<REAL>(2 * slop));
    return path.IsVisible(native(point)) || path.IsOutlineVisible(native(point), &pen);
}

void paint_canvas(HDC dc, RECT area, RECT clip, const ui::Context& ui, const Document& doc,
                  int selected, int hovered, Point offset, double zoom, std::optional<Point> snapped,
                  std::span<const int> additional, GuideVisibility visibility,
                  std::uint32_t multiSelectionArgb) {
    ui::fill(dc, clip, ui.colors().canvas);
    if (doc.shapes.empty() && !doc.guides) {
        RECT label = area;
        label.top += ui.px(30);
        label.bottom = label.top + ui.px(28);
        ui.text(dc, label, L"툴바에서 도형을 추가하세요", ui::Type::body, ui.colors().muted,
                DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        return;
    }

    Graphics g(dc);
    g.SetPageUnit(UnitPixel);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    const auto scale = static_cast<REAL>(ui.dpi() * zoom / ui::baseDpi);
    const auto unit = static_cast<REAL>(1 / zoom);
    g.ScaleTransform(scale, scale);
    g.TranslateTransform(static_cast<REAL>(offset.x), static_cast<REAL>(offset.y));
    const Bounds visible{clip.left / scale - offset.x, clip.top / scale - offset.y,
                         clip.right / scale - offset.x, clip.bottom / scale - offset.y};
    const Bounds viewport{-offset.x, -offset.y, area.right / scale - offset.x, area.bottom / scale - offset.y};
    const auto defaultInk = color(ui.colors().text);
    SolidBrush ink(defaultInk);
    Pen stroke(defaultInk, 2.f);

    const auto draw_shape = [&](const Shape& shape) {
        const auto b = bounds(shape);
        if (b.right < visible.left - 2 || b.left > visible.right + 2 ||
            b.bottom < visible.top - 2 || b.top > visible.bottom + 2) return;
        GraphicsPath path;
        shape_path(path, shape);
        if (shape.kind != Kind::line) {
            ink.SetColor(shape.fillColor ? Color(*shape.fillColor) : defaultInk);
            g.FillPath(&ink, &path);
        }
        if (shape.kind == Kind::line || shape.strokeColor) {
            stroke.SetColor(shape.strokeColor ? Color(*shape.strokeColor) : defaultInk);
            g.DrawPath(&stroke, &path);
        }
    };
    for (const auto& shape : doc.shapes) draw_shape(shape);

    if ((visibility.horizontal || visibility.vertical) && (doc.guides || hovered >= 0)) {
        const auto guideState = g.Save();
        g.SetSmoothingMode(SmoothingModeNone);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        const REAL guidePixel = 1.f / scale;
        if (doc.guides) paint_guides(g, *doc.guides, visible, viewport, ui, guidePixel, visibility);
        if (hovered >= 0) paint_center_guides(g, doc.shapes[hovered], ui, guidePixel, visibility);
        g.Restore(guideState);
    }

    Pen edge(color(ui.colors().focus), 1.5f * unit);
    if (!additional.empty() && selected >= 0) {
        Pen backdrop(Color(20, 22, 28), 4.f * unit);
        Pen neon(Color(multiSelectionArgb), 2.f * unit);
        const auto outline = [&](int index) {
            GraphicsPath path;
            shape_path(path, doc.shapes[index]);
            g.DrawPath(&backdrop, &path);
            g.DrawPath(&neon, &path);
        };
        for (const auto index : additional) outline(index);
        outline(selected);
        edge.SetColor(Color(multiSelectionArgb));
    }
    if (selected >= 0) {
        const auto& shape = doc.shapes[selected];
        if (additional.empty() && (!shape.strokeColor || (*shape.strokeColor >> 24) == 0)) {
            GraphicsPath path;
            shape_path(path, shape);
            g.DrawPath(&edge, &path);
        }
        SolidBrush handle(color(ui.colors().canvas));
        for (int i = 0; i < anchor_count(shape.kind); ++i) {
            const auto p = native(anchor(shape, i));
            const RectF rect(p.X - 3.5f * unit, p.Y - 3.5f * unit, 7.f * unit, 7.f * unit);
            g.FillRectangle(&handle, rect);
            g.DrawRectangle(&edge, rect);
        }
    }
    if (snapped) {
        const auto p = native(*snapped);
        g.DrawEllipse(&edge, p.X - 7.f * unit, p.Y - 7.f * unit, 14.f * unit, 14.f * unit);
    }
}
} // namespace fw3::design
