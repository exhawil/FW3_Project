#include "design.hpp"
#include "tools.hpp"
#include "connectors.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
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

bool shares_vertex(const Shape& a, const Shape& b, Bounds y) {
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

using Geometry = winrt::com_ptr<ID2D1PathGeometry>;
constexpr float outlineTolerance = .05f;

MergeResult check_connected(const Document& doc, std::span<const int> indices, std::span<const Geometry> paths) {
    std::vector<Bounds> boxes;
    boxes.reserve(indices.size());
    for (int index : indices) boxes.push_back(bounds(doc.shapes[index]));
    std::vector<bool> visited(indices.size());
    std::vector<std::size_t> connected{0};
    visited.front() = true;
    for (std::size_t i = 0; i < connected.size(); ++i) {
        const auto from = connected[i];
        const auto& x = boxes[from];
        for (std::size_t other = 0; other < indices.size(); ++other) {
            if (visited[other]) continue;
            const auto& y = boxes[other];
            if (x.right + vertexTolerance < y.left || y.right + vertexTolerance < x.left ||
                x.bottom + vertexTolerance < y.top || y.bottom + vertexTolerance < x.top) continue;
            D2D1_GEOMETRY_RELATION relation{};
            if (FAILED(paths[from]->CompareWithGeometry(paths[other].get(), nullptr, outlineTolerance, &relation)) ||
                relation == D2D1_GEOMETRY_RELATION_UNKNOWN) return MergeResult::geometryError;
            // Keep snapped vertices connected even when rounding trims their corners.
            if (relation != D2D1_GEOMETRY_RELATION_DISJOINT ||
                shares_vertex(doc.shapes[indices[from]], doc.shapes[indices[other]], y)) {
                visited[other] = true;
                connected.push_back(other);
                if (connected.size() == indices.size()) return MergeResult::success;
            }
        }
    }
    return MergeResult::disconnected;
}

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
    if (shape.kind == Kind::ellipse) {
        const auto frame = frame_bounds(shape);
        const double rx = (frame.right - frame.left) / 2, ry = (frame.bottom - frame.top) / 2;
        const double angle = shape.frameDegrees * std::numbers::pi / 180;
        const double c = std::cos(angle), s = std::sin(angle);
        // Bound the chord error in DIP and always include all four axis extrema.
        const int quarters = std::clamp(static_cast<int>(std::ceil(std::numbers::pi /
            (4 * std::acos(1 - .01 / std::max(rx, ry))))), 12, 512);
        for (int i = 0; i < 4 * quarters; ++i) {
            const double a = i * std::numbers::pi / (2 * quarters);
            const double x = rx * std::cos(a), y = ry * std::sin(a);
            const auto p = convert({frame.left + rx + c*x - s*y, frame.top + ry + s*x + c*y});
            if (!i) sink->BeginFigure(p, D2D1_FIGURE_BEGIN_FILLED);
            else sink->AddLine(p);
        }
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    } else if (shape.kind == Kind::compound) {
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

Geometry combine(ID2D1Factory& factory, const Geometry& a, const Geometry& b, D2D1_COMBINE_MODE mode) {
    Geometry joined;
    winrt::com_ptr<ID2D1GeometrySink> sink;
    if (FAILED(factory.CreatePathGeometry(joined.put())) || FAILED(joined->Open(sink.put())) ||
        FAILED(a->CombineWithGeometry(b.get(), mode, nullptr, outlineTolerance, sink.get())) ||
        FAILED(sink->Close())) return {};
    return joined;
}

MergeResult merge_geometry(const Document& doc, std::span<const int> indices, Shape& result, int& styleIndex) {
    winrt::com_ptr<ID2D1Factory> factory;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.put()))) return MergeResult::geometryError;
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
        if (!path) return MergeResult::geometryError;
        paths.push_back(std::move(path));
    }
    // Only an enclosing filled region can be the shell. Bounds alone are not
    // sufficient for rotated ellipses, concave outlines or an existing hole.
    std::size_t largest = 0;
    float area = 0;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        float size{};
        if (FAILED(paths[i]->ComputeArea(nullptr, outlineTolerance, &size))) return MergeResult::geometryError;
        if (size > area) { area = size; largest = i; }
    }
    bool contains = true;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        if (i == largest) continue;
        D2D1_GEOMETRY_RELATION relation{};
        if (FAILED(paths[largest]->CompareWithGeometry(paths[i].get(), nullptr, outlineTolerance, &relation)))
            return MergeResult::geometryError;
        if (relation != D2D1_GEOMETRY_RELATION_CONTAINS) { contains = false; break; }
    }
    Geometry shell;
    if (contains) {
        styleIndex = indices[largest];
        shell = std::move(paths[largest]);
        paths.erase(paths.begin() + largest);
    } else {
        const auto status = check_connected(doc, indices, paths);
        if (status != MergeResult::success) return status;
    }

    // Unite cutters before subtraction so overlapping holes stay empty.
    while (paths.size() > 1) {
        std::vector<Geometry> level;
        level.reserve((paths.size() + 1) / 2);
        for (std::size_t i = 0; i + 1 < paths.size(); i += 2) {
            auto joined = combine(*factory, paths[i], paths[i+1], D2D1_COMBINE_MODE_UNION);
            if (!joined) return MergeResult::geometryError;
            level.push_back(std::move(joined));
        }
        if (paths.size() % 2) level.push_back(std::move(paths.back()));
        paths = std::move(level);
    }
    if (shell) {
        paths.front() = combine(*factory, shell, paths.front(), D2D1_COMBINE_MODE_EXCLUDE);
        if (!paths.front()) return MergeResult::geometryError;
    }
    ContourSink sink(origin);
    if (FAILED(paths.front()->Simplify(D2D1_GEOMETRY_SIMPLIFICATION_OPTION_LINES, nullptr, outlineTolerance, &sink)) ||
        FAILED(sink.Close())) return MergeResult::geometryError;
    auto outline = make_compound(std::move(sink.contours));
    if (!outline) return MergeResult::geometryError;
    result = std::move(*outline);
    return MergeResult::success;
}
}

bool can_merge(const Shape& shape) { return !shape.locked && has_fill(shape.kind); }

std::optional<Shape> boolean_outline(const Document& doc,std::span<const int> ids,std::wstring_view op) {
    if (ids.size()<2 || (op!=L"union" && op!=L"sub" && op!=L"intersect" && op!=L"xor")) return {};
    const auto mode=op==L"intersect"?D2D1_COMBINE_MODE_INTERSECT:
                    op==L"xor"?D2D1_COMBINE_MODE_XOR:D2D1_COMBINE_MODE_UNION;
    winrt::com_ptr<ID2D1Factory> factory;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,factory.put()))) return {};
    const Point origin=doc.shapes[ids.front()].points[0];
    // Combine balanced subtrees so large arrays do not rebuild the growing
    // left-hand path on every iteration.
    auto build=[&](auto&& self,std::span<const int> items)->Geometry {
        if (items.size()==1) {
            const auto& s=doc.shapes[items.front()];
            if (!can_merge(s)) return {};
            return path_for(*factory,s,origin);
        }
        auto a=self(self,items.first(items.size()/2));
        auto b=self(self,items.subspan(items.size()/2));
        if (!a || !b) return {};
        return combine(*factory,a,b,mode);
    };
    auto path=build(build,ids.subspan(op==L"sub"?1:0));
    if (op==L"sub") {
        auto a=build(build,ids.first(1));
        if (!a || !path) return {};
        path=combine(*factory,a,path,D2D1_COMBINE_MODE_EXCLUDE);
    }
    ContourSink sink(origin);
    if (!path || FAILED(path->Simplify(D2D1_GEOMETRY_SIMPLIFICATION_OPTION_LINES,nullptr,outlineTolerance,&sink)) ||
        FAILED(sink.Close())) return {};
    return make_compound(std::move(sink.contours));
}
Contours outlines(const Shape& shape) {
    if (shape.kind==Kind::line) return {{shape.points[0],shape.points[1]}};
    if (!has_fill(shape.kind)) return {};
    winrt::com_ptr<ID2D1Factory> factory;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,factory.put()))) return {};
    const auto origin=shape.points[0];
    auto path=path_for(*factory,shape,origin);
    ContourSink sink(origin);
    if (!path || FAILED(path->Simplify(D2D1_GEOMETRY_SIMPLIFICATION_OPTION_LINES,
        nullptr,outlineTolerance,&sink)) || FAILED(sink.Close())) return {};
    return std::move(sink.contours);
}

std::optional<Shape> clip_lettering(const Shape& lettering, const Shape& surface) {
    winrt::com_ptr<ID2D1Factory> factory;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.put()))) return {};
    const auto origin = lettering.points[0];
    auto glyphs = path_for(*factory, lettering, origin);
    auto mask = path_for(*factory, surface, origin);
    if (!glyphs || !mask) return {};
    auto clipped = combine(*factory, glyphs, mask, D2D1_COMBINE_MODE_INTERSECT);
    ContourSink sink(origin);
    if (!clipped || FAILED(clipped->Simplify(D2D1_GEOMETRY_SIMPLIFICATION_OPTION_LINES,
                                            nullptr, outlineTolerance, &sink)) || FAILED(sink.Close())) return {};
    return make_compound(std::move(sink.contours));
}

// Widen emits overlapping pieces with winding fill. Resolve them before
// flattening to the editor's even-odd contours, including curved joins.
static bool flatten_band(ID2D1Factory& factory, const Geometry& band, ContourSink& output) {
    Geometry border;
    winrt::com_ptr<ID2D1GeometrySink> sink;
    return SUCCEEDED(factory.CreatePathGeometry(border.put())) && SUCCEEDED(border->Open(sink.put())) &&
        SUCCEEDED(band->Outline(nullptr, outlineTolerance, sink.get())) && SUCCEEDED(sink->Close()) &&
        SUCCEEDED(border->Simplify(D2D1_GEOMETRY_SIMPLIFICATION_OPTION_LINES, nullptr, outlineTolerance, &output)) &&
        SUCCEEDED(output.Close());
}

std::optional<TreadPath> tread_path(const Shape& shape, double thickness, double gapFraction) {
    if (!can_merge(shape) || thickness <= 0 || gapFraction <= 0 || gapFraction >= 1) return {};
    const auto box = bounds(shape);
    const Point origin{box.left, box.top};
    winrt::com_ptr<ID2D1Factory> factory;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.put()))) return {};
    auto source = path_for(*factory, shape, origin);
    // The outside of a centered stroke is the track for the middle of each block.
    winrt::com_ptr<ID2D1StrokeStyle> style;
    auto props = D2D1::StrokeStyleProperties();
    props.lineJoin = D2D1_LINE_JOIN_ROUND;
    Geometry band;
    winrt::com_ptr<ID2D1GeometrySink> sink;
    ContourSink edges(origin);
    if (!source || FAILED(factory->CreateStrokeStyle(props, nullptr, 0, style.put())) ||
        FAILED(factory->CreatePathGeometry(band.put())) || FAILED(band->Open(sink.put())) ||
        FAILED(source->Widen(float(thickness), style.get(), nullptr, outlineTolerance, sink.get())) ||
        FAILED(sink->Close()) ||
        !flatten_band(*factory, band, edges) || edges.contours.empty()) return {};
    const auto area = [](const auto& ring) {
        double sum = 0;
        auto a = ring.back();
        for (auto b : ring) {
            sum += a.x*b.y - b.x*a.y;
            a = b;
        }
        return sum;
    };
    auto& outer = *std::ranges::max_element(edges.contours, {}, [&](const auto& ring) { return std::abs(area(ring)); });
    if (area(outer) < 0) std::ranges::reverse(outer);
    // Anchor the pattern at the middle of a flat top, not at a corner.
    const double cx = (box.left + box.right) / 2;
    auto top = std::ranges::min_element(outer, {}, [cx](Point p) {
        return std::pair{p.y, std::abs(p.x - cx)};
    });
    const double topY = top->y;
    for (std::size_t i = 0; i < outer.size(); ++i) {
        const auto a = outer[i], b = outer[(i+1)%outer.size()];
        if (a.y == topY && b.y == topY && std::min(a.x,b.x) < cx && cx < std::max(a.x,b.x)) {
            top = outer.insert(outer.begin()+i+1, Point{cx, topY});
            break;
        }
    }
    std::rotate(outer.begin(), top, outer.end());
    double length = 0;
    for (std::size_t i = 0; i < outer.size(); ++i) {
        const auto a = outer[i], b = outer[(i+1)%outer.size()];
        length += std::hypot(a.x-b.x, a.y-b.y);
    }
    if (length <= 0) return {};
    return TreadPath{std::move(outer), length, thickness, gapFraction};
}

std::optional<Shape> make_tread(const TreadPath& path, int count) {
    if (count < 3 || count > 512 || path.points.size() < 3 || path.length <= 0) return {};
    winrt::com_ptr<ID2D1Factory> factory;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.put()))) return {};
    const Point origin = path.points.front();
    const auto& points = path.points;
    const auto local = [&](Point p) { return D2D1::Point2F(float(p.x-origin.x), float(p.y-origin.y)); };
    std::vector<double> lengths{0};
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto a = points[i], b = points[(i+1)%points.size()];
        lengths.push_back(lengths.back()+std::hypot(b.x-a.x, b.y-a.y));
    }
    const auto at = [&](double distance) {
        if (distance < 0) distance += path.length;
        if (distance >= path.length) distance -= path.length;
        const auto next = std::upper_bound(lengths.begin(), lengths.end(), distance);
        if (next == lengths.end() || next == lengths.begin()) return points.front();
        const auto i = next-lengths.begin()-1;
        const auto a = points[i], b = points[(i+1)%points.size()];
        const double t = (distance-lengths[i])/(lengths[i+1]-lengths[i]);
        return Point{std::lerp(a.x,b.x,t), std::lerp(a.y,b.y,t)};
    };
    auto props = D2D1::StrokeStyleProperties();
    props.lineJoin = D2D1_LINE_JOIN_ROUND;
    winrt::com_ptr<ID2D1StrokeStyle> style;
    if (FAILED(factory->CreateStrokeStyle(props, nullptr, 0, style.put()))) return {};
    const auto band = [&](double start, double end, bool closed) -> Geometry {
        Geometry track, strip;
        winrt::com_ptr<ID2D1GeometrySink> sink;
        if (FAILED(factory->CreatePathGeometry(track.put())) || FAILED(track->Open(sink.put()))) return {};
        sink->BeginFigure(local(at(start)), D2D1_FIGURE_BEGIN_HOLLOW);
        for (auto it = std::upper_bound(lengths.begin(), lengths.end(), start); it != lengths.end()-1 && *it < end; ++it)
            sink->AddLine(local(points[it-lengths.begin()]));
        if (!closed) sink->AddLine(local(at(end)));
        sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
        if (FAILED(sink->Close()) || FAILED(factory->CreatePathGeometry(strip.put())) || FAILED(strip->Open(sink.put())) ||
            FAILED(track->Widen(float(path.thickness), style.get(), nullptr, outlineTolerance, sink.get())) ||
            FAILED(sink->Close())) return {};
        return strip;
    };
    const double pitch = path.length / count, halfGap = pitch*path.gapFraction/2;
    ContourSink output(origin);
    if (path.notched) {
        auto strip = band(0, path.length, true);
        Geometry cuts;
        winrt::com_ptr<ID2D1GeometrySink> sink;
        if (!strip || FAILED(factory->CreatePathGeometry(cuts.put())) || FAILED(cuts->Open(sink.put()))) return {};
        sink->SetFillMode(D2D1_FILL_MODE_WINDING);
        for (int i = 0; i < count; ++i) {
            const double d = i*pitch;
            const auto p = at(d), a = at(d-halfGap), b = at(d+halfGap);
            const double length = std::hypot(b.x-a.x,b.y-a.y);
            if (length < 1e-6) return {};
            const double tx = (b.x-a.x)/length, ty = (b.y-a.y)/length;
            const auto corner = [&](double along, double out) {
                return local({p.x+tx*along+ty*out, p.y+ty*along-tx*out});
            };
            const double base = path.thickness*.1;
            sink->BeginFigure(corner(-halfGap,base), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(corner(halfGap,base));
            sink->AddLine(corner(halfGap,path.thickness));
            sink->AddLine(corner(-halfGap,path.thickness));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        }
        if (FAILED(sink->Close())) return {};
        auto outline = combine(*factory, strip, cuts, D2D1_COMBINE_MODE_EXCLUDE);
        if (!outline || !flatten_band(*factory, outline, output) || output.contours.size() < 2) return {};
    } else {
        // Keep blocks separate even when their inner ends meet at a sharp corner.
        for (int i = 0; i < count; ++i) {
            auto block = band(i*pitch+halfGap, (i+1)*pitch-halfGap, false);
            if (!block || !flatten_band(*factory, block, output)) return {};
        }
        if (output.contours.size() != static_cast<std::size_t>(count)) return {};
    }
    auto result = make_compound(std::move(output.contours));
    if (!result) return {};
    result->fillColor = 0xff808890;
    result->strokeWidth = 0;
    return result;
}

MergeResult merge_shapes(Document& doc, std::span<const int> indices) {
    if (indices.size() < 2 || !std::ranges::is_sorted(indices)) return MergeResult::unsupported;
    int previous = -1;
    for (const auto i : indices) {
        if (i <= previous || static_cast<std::size_t>(i) >= doc.shapes.size() || !can_merge(doc.shapes[i]))
            return MergeResult::unsupported;
        previous = i;
    }
    int styleIndex = indices.back();
    Shape outline;
    const auto status = merge_geometry(doc, indices, outline, styleIndex);
    if (status != MergeResult::success) return status;
    auto shape = doc.shapes[styleIndex];
    if (shape.features) {
        auto f=std::make_shared<Features>(*shape.features);
        f->curves.reset(); f->source.reset(); f->overrides=0;
        shape.features=f;
    }
    shape.kind = Kind::compound;
    shape.points = outline.points;
    shape.contours = std::move(outline.contours);
    shape.radius = 0;
    shape.frameDegrees = 0;
    if (shape.component && !std::ranges::all_of(indices, [&](int i) {
            return doc.shapes[i].component == shape.component;
        })) shape.component.reset();
    if (!valid(shape)) return MergeResult::geometryError;
    sync_connector_positions(doc);
    const auto insertion = indices.back() - static_cast<int>(indices.size()) + 1;
    for (auto i = indices.rbegin(); i != indices.rend(); ++i) doc.shapes.erase(doc.shapes.begin() + *i);
    doc.shapes.insert(doc.shapes.begin() + insertion, std::move(shape));
    return MergeResult::success;
}

std::optional<Point> snap_to_anchor(std::span<const Shape> shapes, int ignored, Point point, DragAxis axis,
                                    double tolerance, std::optional<Point> direction, const Component* ignoredGroup,
                                    SpatialIndex* index) {
    std::optional<Point> nearest;
    double best = tolerance * tolerance;
    const auto candidates=index?index->near_layers(shapes,point,tolerance):std::span<const int>{};
    for (size_t i=index?candidates.size():shapes.size();i>0;--i) {
        const int layer=index?candidates[i-1]:static_cast<int>(i-1);
        if (layer==ignored) continue;
        const auto& shape=shapes[layer];
        if (ignoredGroup && shape.component.get() == ignoredGroup) continue;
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
