#include "design.hpp"
#include "connectors.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <d2d1.h>
#include <winrt/base.h>

namespace fw3::design {
namespace {
template <class Visitor>
void visit_vertices(const Shape& shape, Visitor visit) {
    if (shape.kind == Kind::compound) {
        for (const auto& contour : *shape.contours)
            for (const auto p : contour) visit(contour_point(shape, p));
    } else if (shape.kind == Kind::icon) {
        for (int i = iconFirstCorner; i < anchor_count(shape.kind); ++i) visit(anchor(shape, i));
    } else if (shape.kind != Kind::ellipse) {
        for (int i = 0; i < point_count(shape.kind); ++i) visit(shape.points[i]);
    }
}

bool touches(const Shape& a, const Shape& b) {
    const auto x = bounds(a), y = bounds(b);
    if (x.right + vertexTolerance < y.left || y.right + vertexTolerance < x.left ||
        x.bottom + vertexTolerance < y.top || y.bottom + vertexTolerance < x.top) return false;
    bool found = false;
    visit_vertices(a, [&](Point p) {
        if (found || p.x < y.left - vertexTolerance || p.x > y.right + vertexTolerance ||
            p.y < y.top - vertexTolerance || p.y > y.bottom + vertexTolerance) return;
        visit_vertices(b, [&](Point q) {
            if (std::abs(p.x - q.x) <= vertexTolerance && std::abs(p.y - q.y) <= vertexTolerance) found = true;
        });
    });
    return found;
}

bool connected(const Document& doc, std::span<const int> indices) {
    std::vector<bool> visited(indices.size());
    std::vector<std::size_t> connected{0};
    visited.front() = true;
    for (std::size_t i = 0; i < connected.size(); ++i) {
        const auto& from = doc.shapes[indices[connected[i]]];
        for (std::size_t other = 0; other < indices.size(); ++other) {
            if (!visited[other] && touches(from, doc.shapes[indices[other]])) {
                visited[other] = true;
                connected.push_back(other);
            }
        }
    }
    return connected.size() == indices.size();
}

using Geometry = winrt::com_ptr<ID2D1PathGeometry>;
constexpr float outlineTolerance = .05f;

D2D1_POINT_2F between(D2D1_POINT_2F a, D2D1_POINT_2F b, float f) {
    return {std::lerp(a.x, b.x, f), std::lerp(a.y, b.y, f)};
}

Geometry path_for(ID2D1Factory& factory, const Shape& shape, Point origin) {
    Geometry path;
    winrt::com_ptr<ID2D1GeometrySink> sink;
    if (FAILED(factory.CreatePathGeometry(path.put())) || FAILED(path->Open(sink.put()))) return {};
    const auto convert = [origin](Point p) { return D2D1::Point2F(static_cast<float>(p.x - origin.x),
                                                                 static_cast<float>(p.y - origin.y)); };
    sink->SetFillMode(D2D1_FILL_MODE_ALTERNATE);
    if (shape.kind == Kind::compound) {
        for (const auto& contour : *shape.contours) {
            sink->BeginFigure(convert(contour_point(shape, contour.front())), D2D1_FIGURE_BEGIN_FILLED);
            for (std::size_t i = 1; i < contour.size(); ++i)
                sink->AddLine(convert(contour_point(shape, contour[i])));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        }
    } else {
        const int count = point_count(shape.kind);
        std::array<D2D1_POINT_2F, 4> points{}, before{}, after{};
        for (int i = 0; i < count; ++i) points[i] = convert(shape.points[i]);
        for (int i = 0; i < count; ++i) {
            const auto p = points[i], a = points[(i + count - 1) % count], b = points[(i + 1) % count];
            const float da = std::hypot(a.x - p.x, a.y - p.y), db = std::hypot(b.x - p.x, b.y - p.y);
            before[i] = after[i] = p;
            if (shape.radius && da > 0 && db > 0) {
                const float r = std::min({static_cast<float>(shape.radius), da / 2, db / 2});
                before[i] = between(p, a, r / da);
                after[i] = between(p, b, r / db);
            }
        }
        sink->BeginFigure(before[0], D2D1_FIGURE_BEGIN_FILLED);
        for (int i = 0; i < count; ++i) {
            const auto p = points[i], a = before[i], b = after[i];
            if (a.x != b.x || a.y != b.y)
                sink->AddBezier(D2D1::BezierSegment(between(a, p, 2.f / 3), between(b, p, 2.f / 3), b));
            if (i + 1 < count) sink->AddLine(before[i + 1]);
        }
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    }
    if (FAILED(sink->Close())) return {};
    return path;
}

class ContourSink final : public ID2D1SimplifiedGeometrySink {
public:
    explicit ContourSink(Point origin) : origin_(origin) {}
    Contours contours;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override {
        *object = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(ID2D1SimplifiedGeometrySink)) return E_NOINTERFACE;
        *object = static_cast<ID2D1SimplifiedGeometrySink*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override { return --references_; }
    void STDMETHODCALLTYPE SetFillMode(D2D1_FILL_MODE) override {}
    void STDMETHODCALLTYPE SetSegmentFlags(D2D1_PATH_SEGMENT) override {}
    void STDMETHODCALLTYPE BeginFigure(D2D1_POINT_2F p, D2D1_FIGURE_BEGIN) override {
        if (FAILED(status_)) return;
        try {
            contours.emplace_back();
            add(p);
        } catch (const std::bad_alloc&) { status_ = E_OUTOFMEMORY; }
    }
    void STDMETHODCALLTYPE AddLines(const D2D1_POINT_2F* points, UINT count) override {
        if (FAILED(status_)) return;
        try {
            for (UINT i = 0; i < count && SUCCEEDED(status_); ++i) add(points[i]);
        } catch (const std::bad_alloc&) { status_ = E_OUTOFMEMORY; }
    }
    void STDMETHODCALLTYPE AddBeziers(const D2D1_BEZIER_SEGMENT*, UINT) override { status_ = E_UNEXPECTED; }
    void STDMETHODCALLTYPE EndFigure(D2D1_FIGURE_END) override {
        if (FAILED(status_)) return;
        auto& last = contours.back();
        if (last.size() > 1 && last.front() == last.back()) last.pop_back();
        if (last.size() < 3) contours.pop_back();
    }
    HRESULT STDMETHODCALLTYPE Close() override { return status_; }

private:
    void add(D2D1_POINT_2F p) {
        auto& contour = contours.back();
        const Point point{origin_.x + p.x, origin_.y + p.y};
        if (!contour.empty() && contour.back() == point) return;
        if (++count_ > maxContourPoints) status_ = E_OUTOFMEMORY;
        else contour.push_back(point);
    }
    Point origin_;
    std::size_t count_{};
    ULONG references_ = 1;
    HRESULT status_ = S_OK;
};

std::optional<Shape> unite(const Document& doc, std::span<const int> indices) {
    winrt::com_ptr<ID2D1Factory> factory;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.put()))) return {};
    const auto first = bounds(doc.shapes[indices.front()]);
    Point origin{first.left, first.top};
    for (const auto i : indices) {
        const auto b = bounds(doc.shapes[i]);
        origin.x = std::min(origin.x, b.left);
        origin.y = std::min(origin.y, b.top);
    }
    std::vector<Geometry> paths;
    paths.reserve(indices.size());
    for (const auto i : indices) {
        auto path = path_for(*factory, doc.shapes[i], origin);
        if (!path) return {};
        paths.push_back(std::move(path));
    }
    while (paths.size() > 1) {
        std::vector<Geometry> level;
        level.reserve((paths.size() + 1) / 2);
        for (std::size_t i = 0; i + 1 < paths.size(); i += 2) {
            Geometry joined;
            winrt::com_ptr<ID2D1GeometrySink> sink;
            if (FAILED(factory->CreatePathGeometry(joined.put())) || FAILED(joined->Open(sink.put())) ||
                FAILED(paths[i]->CombineWithGeometry(paths[i + 1].get(), D2D1_COMBINE_MODE_UNION, nullptr,
                                                      outlineTolerance, sink.get())) || FAILED(sink->Close())) return {};
            level.push_back(std::move(joined));
        }
        if (paths.size() % 2) level.push_back(std::move(paths.back()));
        paths = std::move(level);
    }
    ContourSink sink(origin);
    if (FAILED(paths.front()->Simplify(D2D1_GEOMETRY_SIMPLIFICATION_OPTION_LINES, nullptr, outlineTolerance, &sink)) ||
        FAILED(sink.Close())) return {};
    return make_compound(std::move(sink.contours));
}
}

bool can_merge(const Shape& shape) { return is_polygon(shape.kind) || shape.kind == Kind::compound; }

MergeResult merge_shapes(Document& doc, std::span<const int> indices) {
    if (indices.size() < 2 || !std::ranges::is_sorted(indices)) return MergeResult::unsupported;
    int previous = -1;
    for (const auto i : indices) {
        if (i <= previous || static_cast<std::size_t>(i) >= doc.shapes.size() || !can_merge(doc.shapes[i]))
            return MergeResult::unsupported;
        previous = i;
    }
    if (!connected(doc, indices)) return MergeResult::disconnected;
    auto shape = unite(doc, indices);
    if (!shape) return MergeResult::geometryError;
    shape->fillColor = doc.shapes[indices.back()].fillColor;
    shape->fillGradient = doc.shapes[indices.back()].fillGradient;
    shape->strokeGradient = doc.shapes[indices.back()].strokeGradient;
    shape->image = doc.shapes[indices.back()].image;
    shape->neon = doc.shapes[indices.back()].neon;
    shape->strokeColor = doc.shapes[indices.back()].strokeColor;
    shape->strokeWidth = doc.shapes[indices.back()].strokeWidth;
    shape->label = doc.shapes[indices.back()].label;
    shape->text = doc.shapes[indices.back()].text;
    shape->textPlacement = doc.shapes[indices.back()].textPlacement;
    shape->wrapText = doc.shapes[indices.back()].wrapText;
    shape->rotationDegrees = doc.shapes[indices.back()].rotationDegrees;
    shape->flipX = doc.shapes[indices.back()].flipX;
    shape->flipY = doc.shapes[indices.back()].flipY;
    const auto group = doc.shapes[indices.back()].component;
    if (group && std::ranges::all_of(indices, [&](int index) { return doc.shapes[index].component == group; }))
        shape->component = group;
    sync_connector_positions(doc);
    const auto insertion = indices.back() - static_cast<int>(indices.size()) + 1;
    for (auto i = indices.rbegin(); i != indices.rend(); ++i) doc.shapes.erase(doc.shapes.begin() + *i);
    doc.shapes.insert(doc.shapes.begin() + insertion, std::move(*shape));
    return MergeResult::success;
}

std::optional<Point> snap_to_anchor(std::span<const Shape> shapes, int ignored, Point point, DragAxis axis,
                                    double tolerance, std::optional<Point> direction) {
    std::optional<Point> nearest;
    double best = tolerance * tolerance;
    for (std::size_t i = shapes.size(); i > 0; --i) {
        if (static_cast<int>(i - 1) == ignored) continue;
        const auto& shape = shapes[i - 1];
        const auto b = bounds(shape);
        if (point.x < b.left - tolerance || point.x > b.right + tolerance ||
            point.y < b.top - tolerance || point.y > b.bottom + tolerance) continue;
        const auto consider = [&](Point p) {
            const double x = p.x - point.x, y = p.y - point.y;
            if (direction && std::abs(x * direction->y - y * direction->x) > vertexTolerance) return;
            if ((axis == DragAxis::horizontal && std::abs(y) > vertexTolerance) ||
                (axis == DragAxis::vertical && std::abs(x) > vertexTolerance)) return;
            const double distance = x * x + y * y;
            if (distance > best || (nearest && distance == best)) return;
            if (axis == DragAxis::horizontal) p.y = point.y;
            if (axis == DragAxis::vertical) p.x = point.x;
            nearest = p;
            best = distance;
        };
        visit_vertices(shape, consider);
        for (int side = 0; side < side_count(shape.kind); ++side)
            consider(side_midpoint(shape, side));
    }
    return nearest;
}
} // namespace fw3::design
