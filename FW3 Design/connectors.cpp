#include "connectors.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <tuple>

namespace fw3::design {
namespace {
Point center(Bounds b) { return {(b.left + b.right) / 2, (b.top + b.bottom) / 2}; }
double distance(Point a, Point b) { return std::abs(b.x - a.x) + std::abs(b.y - a.y); }
double cross(Point a, Point b) { return a.x * b.y - a.y * b.x; }

Point outward(Magnet magnet, Point toward) {
    switch (magnet) {
    case Magnet::left: return {-1, 0};
    case Magnet::top: return {0, -1};
    case Magnet::right: return {1, 0};
    case Magnet::bottom: return {0, 1};
    case Magnet::topLeft: return toward.y < toward.x ? Point{0, -1} : Point{-1, 0};
    case Magnet::topRight: return -toward.y > toward.x ? Point{0, -1} : Point{1, 0};
    case Magnet::bottomRight: return toward.y > toward.x ? Point{0, 1} : Point{1, 0};
    case Magnet::bottomLeft: return toward.y > -toward.x ? Point{0, 1} : Point{-1, 0};
    case Magnet::center: return {};
    }
    return {};
}

double path_cost(const ConnectorRoute& route, const std::array<Point, 2>& normals,
                 const std::array<std::optional<Bounds>, 2>& targetBounds, bool automatic) {
    double cost = automatic ? 28.0 * (route.points.size() - 2) : 0;
    for (std::size_t i = 1; i < route.points.size(); ++i) {
        const auto a = route.points[i - 1], b = route.points[i];
        cost += distance(a, b);
        for (const auto& bounds : targetBounds) {
            if (!bounds) continue;
            const auto& p = *bounds;
            if (a.x == b.x && a.x > p.left && a.x < p.right)
                cost += 12 * std::max(0., std::min(std::max(a.y, b.y), p.bottom) - std::max(std::min(a.y, b.y), p.top));
            if (a.y == b.y && a.y > p.top && a.y < p.bottom)
                cost += 12 * std::max(0., std::min(std::max(a.x, b.x), p.right) - std::max(std::min(a.x, b.x), p.left));
        }
    }
    for (int end = 0; end < 2; ++end) {
        const auto a = end ? route.points.back() : route.points.front();
        const auto b = end ? route.points[route.points.size() - 2] : route.points[1];
        const auto n = normals[end];
        if (n == Point{}) continue;
        const auto dot = (b.x - a.x) * n.x + (b.y - a.y) * n.y;
        cost += dot < 0 ? 300 : dot == 0 ? 35 : 0;
    }
    return cost;
}

ConnectorRoute candidate(Point a, Point b, int bends, bool horizontal, int side) {
    const int segments = bends + 1;
    const int horizontalSteps = (segments + (horizontal ? 1 : 0)) / 2;
    const int verticalSteps = segments - horizontalSteps;
    const double detour = std::clamp(distance(a, b) / 8, 14., 60.) * side;
    const auto coordinate_at = [detour](double start, double finish, int step, int steps) {
        if (step == steps) return finish;
        const auto mid = std::lerp(start, finish, static_cast<double>(step) / steps);
        if (std::abs(finish - start) >= 8 * steps) return mid;
        const auto position = mid + (step % 2 ? detour : -detour);
        return position == finish ? position + detour / 2 : position;
    };
    ConnectorRoute route;
    route.points.reserve(segments + 1);
    route.points.push_back(a);
    auto point = a;
    int x = 0, y = 0;
    for (int i = 0; i < segments; ++i) {
        if (horizontal) point.x = coordinate_at(a.x, b.x, ++x, horizontalSteps);
        else point.y = coordinate_at(a.y, b.y, ++y, verticalSteps);
        if (point == route.points.back()) return {};
        route.points.push_back(point);
        horizontal = !horizontal;
    }
    if (point != b) return {};
    return route;
}

bool follows_magnets(const ConnectorRoute& route, const std::array<Point, 2>& normals) {
    const auto& points = route.points;
    for (int end = 0; end < 2; ++end) {
        const auto normal = normals[end];
        if (normal == Point{}) continue;
        const auto anchor = end ? points.back() : points.front();
        const auto next = end ? points[points.size() - 2] : points[1];
        const Point step{next.x - anchor.x, next.y - anchor.y};
        if (cross(step, normal) != 0 || step.x * normal.x + step.y * normal.y <= 0) return false;
    }
    return true;
}

ConnectorRoute automatic_route(Point a, Point b, const std::array<Point, 2>& normals,
                                const std::array<std::optional<Bounds>, 2>& boxes, double clearance) {
    ConnectorRoute best;
    double bestCost = HUGE_VAL;
    const auto consider = [&](ConnectorRoute route) {
        if (route.points.size() < 2 || !follows_magnets(route, normals)) return;
        const auto cost = path_cost(route, normals, boxes, true);
        if (cost < bestCost) {
            bestCost = cost;
            best = std::move(route);
        }
    };
    for (int n = 0; n <= 3; ++n)
        for (const bool horizontal : {true, false})
            for (const int side : {1, -1}) consider(candidate(a, b, n, horizontal, side));
    if (!best.points.empty()) {
        double clearCost = 28.0 * (best.points.size() - 2);
        for (std::size_t i = 1; i < best.points.size(); ++i)
            clearCost += distance(best.points[i - 1], best.points[i]);
        if (bestCost == clearCost) return best;
    }

    // The end segments extend out of their sides before any detour is allowed.
    const auto lead = [clearance](Point p, Point normal, const std::optional<Bounds>& box) {
        if (normal.x < 0) p.x = std::min(p.x, box->left) - clearance;
        if (normal.x > 0) p.x = std::max(p.x, box->right) + clearance;
        if (normal.y < 0) p.y = std::min(p.y, box->top) - clearance;
        if (normal.y > 0) p.y = std::max(p.y, box->bottom) + clearance;
        return p;
    };
    const auto start = lead(a, normals[0], boxes[0]), finish = lead(b, normals[1], boxes[1]);
    std::vector<double> xs{(start.x + finish.x) / 2, std::min(start.x, finish.x) - clearance,
                           std::max(start.x, finish.x) + clearance};
    std::vector<double> ys{(start.y + finish.y) / 2, std::min(start.y, finish.y) - clearance,
                           std::max(start.y, finish.y) + clearance};
    for (const auto& box : boxes) {
        if (!box) continue;
        xs.insert(xs.end(), {box->left - clearance, box->right + clearance});
        ys.insert(ys.end(), {box->top - clearance, box->bottom + clearance});
    }
    const auto try_middle = [&](std::initializer_list<Point> middle) {
        ConnectorRoute route;
        route.points.reserve(middle.size() + 4);
        const auto append = [&](Point p) {
            auto& points = route.points;
            if (!points.empty() && points.back() == p) return true;
            if (points.size() >= 2) {
                const auto before = points[points.size() - 2], last = points.back();
                if ((before.x == last.x && last.x == p.x) || (before.y == last.y && last.y == p.y)) {
                    if ((last.x - before.x) * (p.x - last.x) + (last.y - before.y) * (p.y - last.y) < 0)
                        return false;
                    points.back() = p;
                    return true;
                }
            }
            points.push_back(p);
            return true;
        };
        append(a);
        append(start);
        for (const auto point : middle) if (!append(point)) return;
        if (append(finish) && append(b)) consider(std::move(route));
    };
    try_middle({{finish.x, start.y}});
    try_middle({{start.x, finish.y}});
    for (const auto x : xs) {
        try_middle({{x, start.y}, {x, finish.y}});
        for (const auto y : ys) {
            try_middle({{x, start.y}, {x, y}, {finish.x, y}});
            try_middle({{start.x, y}, {x, y}, {x, finish.y}});
        }
    }
    for (const auto y : ys) try_middle({{start.x, y}, {finish.x, y}});
    if (best.points.empty() && start == finish && normals[0] != Point{}) {
        const auto normal = normals[0];
        const Point outside{start.x + clearance * normal.x, start.y + clearance * normal.y};
        const Point across{start.x - clearance * normal.y, start.y + clearance * normal.x};
        const auto corner = normal.x != 0 ? Point{outside.x, across.y} : Point{across.x, outside.y};
        try_middle({outside, corner, across});
    }
    if (best.points.empty()) {
        const auto left = std::min(start.x, finish.x) - clearance;
        const auto right = std::max(start.x, finish.x) + clearance;
        const auto top = std::min(start.y, finish.y) - clearance;
        const auto bottom = std::max(start.y, finish.y) + clearance;
        try_middle({{start.x, top}, {right, top}, {right, bottom}, {finish.x, bottom}});
        try_middle({{left, start.y}, {left, bottom}, {right, bottom}, {right, finish.y}});
    }
    if (best.points.empty()) return a.x == b.x || a.y == b.y ? ConnectorRoute{{a, b}} : ConnectorRoute{{a, {b.x, a.y}, b}};
    return best;
}
} // namespace

ConnectorTargets::ConnectorTargets(const Document& doc) {
    for (const auto& shape : doc.shapes)
        if (shape.connectionTarget) targets.emplace(shape.connectionTarget.get(), &shape);
}

const Shape* ConnectorTargets::find(const ConnectorLink& link) const {
    if (!link.target) return nullptr;
    const auto found = targets.find(link.target.get());
    return found == targets.end() ? nullptr : found->second;
}

Bounds ConnectorRoute::bounds() const {
    if (points.empty()) return {};
    const auto p = points.front();
    Bounds b{p.x, p.y, p.x, p.y};
    for (const auto q : points) {
        b = {std::min(b.left, q.x), std::min(b.top, q.y), std::max(b.right, q.x), std::max(b.bottom, q.y)};
    }
    return b;
}

Shape make_connector(Point start, Point end) {
    Shape shape{Kind::connector, {start, end}};
    shape.connector = std::make_shared<const Connector>();
    return shape;
}

bool can_attach(Kind kind) { return kind != Kind::connector; }

Point magnet_point(const Shape& shape, Magnet magnet) {
    const auto b = bounds(shape);
    const auto c = center(b);
    const std::array<Point, 9> points{{
        {b.left, c.y}, {c.x, b.top}, {b.right, c.y}, {c.x, b.bottom},
        {b.left, b.top}, {b.right, b.top}, {b.right, b.bottom}, {b.left, b.bottom}, c
    }};
    const auto p = points[static_cast<std::size_t>(magnet)];
    if (p == c) return p;
    if (shape.kind == Kind::line) {
        const auto a = shape.points[0], z = shape.points[1];
        const auto x = z.x - a.x, y = z.y - a.y;
        const auto lengthSquared = x * x + y * y;
        if (!lengthSquared) return a;
        const auto t = std::clamp(((p.x - a.x) * x + (p.y - a.y) * y) / lengthSquared, 0., 1.);
        return {a.x + t * x, a.y + t * y};
    }
    if (shape.kind == Kind::ellipse) {
        const auto frame = frame_bounds(shape);
        const auto radians = shape.frameDegrees * std::numbers::pi / 180;
        const auto cosine = std::cos(radians), sine = std::sin(radians);
        const auto x = p.x - c.x, y = p.y - c.y;
        const auto factor = std::hypot((x * cosine + y * sine) / ((frame.right - frame.left) / 2),
                                     (y * cosine - x * sine) / ((frame.bottom - frame.top) / 2));
        return factor > 0 ? Point{c.x + x / factor, c.y + y / factor} : p;
    }
    if (!is_polygon(shape.kind)) return p;
    const int count = point_count(shape.kind);
    Point origin{};
    for (int i = 0; i < count; ++i) {
        origin.x += shape.points[i].x / count;
        origin.y += shape.points[i].y / count;
    }
    const Point direction{p.x - origin.x, p.y - origin.y};
    double scale = -1;
    for (int i = 0; i < count; ++i) {
        const auto a = shape.points[i], end = shape.points[(i + 1) % count];
        const Point edge{end.x - a.x, end.y - a.y};
        const auto divisor = cross(direction, edge);
        if (std::abs(divisor) < 1e-12) continue;
        const Point d{a.x - origin.x, a.y - origin.y};
        const auto u = cross(d, direction) / divisor;
        if (u >= -1e-9 && u <= 1 + 1e-9) scale = std::max(scale, cross(d, edge) / divisor);
    }
    return scale >= 0 ? Point{origin.x + scale * direction.x, origin.y + scale * direction.y} : p;
}

std::optional<MagnetHit> nearest_magnet(const Document& doc, Point point, double tolerance) {
    std::optional<MagnetHit> result;
    double closest = tolerance * tolerance;
    for (int i = static_cast<int>(doc.shapes.size()) - 1; i >= 0; --i) {
        const auto& shape = doc.shapes[i];
        if (shape.locked || !can_attach(shape.kind)) continue;
        const auto b = bounds(shape);
        if (point.x < b.left - tolerance || point.x > b.right + tolerance ||
            point.y < b.top - tolerance || point.y > b.bottom + tolerance) continue;
        for (std::size_t m = 0; m < magnetKeys.size(); ++m) {
            const auto magnet = static_cast<Magnet>(m);
            const auto p = magnet_point(shape, magnet);
            const auto dx = point.x - p.x, dy = point.y - p.y;
            const auto d = dx * dx + dy * dy;
            if (d <= closest && (!result || d < closest)) {
                closest = d;
                result = MagnetHit{i, magnet, p};
            }
        }
    }
    return result;
}

void set_connector_end(Shape& shape, int end, Point position, Shape* target, Magnet magnet) {
    auto data = *shape.connector;
    data.links[end] = {};
    if (target) {
        if (!target->connectionTarget) target->connectionTarget = std::make_shared<const ConnectionTarget>();
        data.links[end] = {target->connectionTarget, magnet};
        position = magnet_point(*target, magnet);
    }
    shape.points[end] = position;
    if (data != *shape.connector) shape.connector = std::make_shared<const Connector>(std::move(data));
}

std::array<Point, 2> connector_endpoints(const Shape& shape, const ConnectorTargets& targets) {
    std::array<Point, 2> ends{shape.points[0], shape.points[1]};
    for (int i = 0; i < 2; ++i)
        if (const auto target = targets.find(shape.connector->links[i]))
            ends[i] = magnet_point(*target, shape.connector->links[i].magnet);
    return ends;
}

ConnectorRoute route_connector(const Shape& shape, const ConnectorTargets& targets) {
    auto [a, b] = connector_endpoints(shape, targets);
    const auto start = targets.find(shape.connector->links[0]), end = targets.find(shape.connector->links[1]);
    const bool automatic = shape.connector->bends < 0;
    // Computed magnet coordinates can differ by a few ULPs. A tiny bend at
    // the midpoint would turn a crossing into two segment endpoints.
    if (std::abs(a.x - b.x) < 1e-7) b.x = a.x;
    if (std::abs(a.y - b.y) < 1e-7) b.y = a.y;
    if (const auto& lanes = shape.connector->lanes) {
        const Point middle{(a.x + b.x) / 2, (a.y + b.y) / 2};
        ConnectorRoute route;
        route.points.reserve(lanes->offsets.size() + 3);
        route.points.push_back(a);
        bool horizontal = lanes->startsHorizontal;
        auto p = a;
        for (const double offset : lanes->offsets) {
            if (horizontal) p.x = middle.x + offset;
            else p.y = middle.y + offset;
            route.points.push_back(p);
            horizontal = !horizontal;
        }
        if (horizontal) p.x = b.x;
        else p.y = b.y;
        route.points.push_back(p);
        route.points.push_back(b);
        return route;
    }
    const auto d = Point{b.x - a.x, b.y - a.y};
    const std::array<Point, 2> normals{
        start ? outward(shape.connector->links[0].magnet, d) : Point{},
        end ? outward(shape.connector->links[1].magnet, {-d.x, -d.y}) : Point{}
    };
    int bends = shape.connector->bends;
    if (bends == 0 && d.x != 0 && d.y != 0 && (!start || !end)) {
        auto& free = start ? b : end ? a : b;
        const auto fixed = end ? b : a;
        const auto normal = start ? normals[0] : normals[1];
        const bool horizontal = normal == Point{} ? std::abs(d.x) >= std::abs(d.y) : normal.x != 0;
        if (horizontal) free.y = fixed.y;
        else free.x = fixed.x;
    }
    if ((bends == 0 || bends == 1) && (a.x == b.x || a.y == b.y)) return {{a, b}};
    if (bends == 0) bends = 1;
    if (a == b && bends < 3 && (!automatic || normals == std::array<Point, 2>{})) return {{a, b}};
    if (bends < 0 && !start && !end)
        return a.x == b.x || a.y == b.y ? ConnectorRoute{{a, b}} : ConnectorRoute{{a, {b.x, a.y}, b}};

    ConnectorRoute best;
    double bestCost = HUGE_VAL;
    const std::array targetBounds{start ? std::optional{bounds(*start)} : std::nullopt,
                                  end ? std::optional{bounds(*end)} : std::nullopt};
    if (automatic)
        return automatic_route(a, b, normals, targetBounds, std::max(12., shape.stroke_dip() / 2. + 6));
    for (const bool horizontal : {true, false}) {
        for (const int side : {1, -1}) {
            auto route = candidate(a, b, bends, horizontal, side);
            if (route.points.empty()) continue;
            const auto cost = path_cost(route, normals, targetBounds, false);
            if (cost < bestCost) {
                bestCost = cost;
                best = std::move(route);
            }
        }
    }
    if (best.points.empty()) return {{a, {b.x, a.y}, b}};
    return best;
}

void set_connector_bends(Connector& connector, int bends) {
    if (bends != connector.bends) connector.lanes.reset();
    connector.bends = bends;
}

bool remove_connector_bend(Shape& shape, const ConnectorTargets& targets, std::size_t vertex) {
    if (!shape.connector || shape.locked) return false;
    const auto route = route_connector(shape, targets);
    const auto& points = route.points;
    if (!vertex || vertex >= points.size() - 1) return false;
    const auto a = points.front(), b = points.back();
    auto data = *shape.connector;
    const auto count = points.size() - 2;
    if (count == 1 || (count == 2 && (a.x == b.x || a.y == b.y))) {
        if (a.x != b.x && a.y != b.y && targets.find(data.links[0]) && targets.find(data.links[1]))
            return false;
        data.bends = 0;
        data.lanes.reset();
    } else {
        // Reorient the shorter side of the route. Unchanged runs keep their exact coordinates.
        const bool fromStart = vertex <= count + 1 - vertex;
        const bool firstHorizontal = data.lanes ? data.lanes->startsHorizontal : a.y == points[1].y;
        ConnectorLanes lanes{firstHorizontal != fromStart, {}};
        const Point middle{(a.x + b.x) / 2, (a.y + b.y) / 2};
        for (std::size_t i = 1; i + 1 < count; ++i) {
            const auto j = i < vertex ? i : i + 1;
            const auto p = points[j], q = points[j + 1];
            const bool horizontal = lanes.startsHorizontal != (i % 2 != 0);
            lanes.offsets.push_back(horizontal ? (p.y + q.y) / 2 - middle.y : (p.x + q.x) / 2 - middle.x);
        }
        data.bends = static_cast<int>(count - 1);
        data.lanes = std::move(lanes);
    }
    auto next = shape;
    next.connector = std::make_shared<const Connector>(std::move(data));
    if (!next.connector->bends) {
        const auto straight = route_connector(next, targets);
        next.points[0] = straight.points.front();
        next.points[1] = straight.points.back();
    }
    if (!valid(next)) return false;
    shape = std::move(next);
    return true;
}

bool move_connector_bend(Shape& shape, const ConnectorRoute& route, std::size_t vertex, Point to) {
    if (!shape.connector || vertex == 0 || vertex + 1 >= route.points.size()) return false;
    const auto previous = route.points[vertex];
    if (to == previous) return false;
    const auto a = route.points.front(), b = route.points.back();
    const Point middle{(a.x + b.x) / 2, (a.y + b.y) / 2};
    auto connector = *shape.connector;
    if (route.points.size() == 3) {
        const bool horizontal = a.y == previous.y;
        const bool sameRow = std::abs(to.y - (horizontal ? a.y : b.y)) < 1e-7;
        const bool sameColumn = std::abs(to.x - (horizontal ? b.x : a.x)) < 1e-7;
        if (sameRow) {
            connector.lanes = ConnectorLanes{true, {to.x - middle.x}};
        } else if (sameColumn) {
            connector.lanes = ConnectorLanes{false, {to.y - middle.y}};
        } else {
            connector.lanes = horizontal ? ConnectorLanes{true, {to.x - middle.x, to.y - middle.y}}
                                         : ConnectorLanes{false, {to.y - middle.y, to.x - middle.x}};
        }
    } else {
        const bool startsHorizontal = connector.lanes ? connector.lanes->startsHorizontal : a.y == route.points[1].y;
        const auto horizontal = [&](std::size_t segment) { return startsHorizontal != (segment % 2 != 0); };
        const bool beforeHorizontal = horizontal(vertex - 1);
        const bool beforeChanged = beforeHorizontal ? to.y != previous.y : to.x != previous.x;
        const bool afterChanged = beforeHorizontal ? to.x != previous.x : to.y != previous.y;
        const bool extendStart = vertex == 1 && beforeChanged;
        const bool extendEnd = vertex + 2 == route.points.size() && afterChanged;
        const auto offset = [&](Point p, bool horizontalLane) { return horizontalLane ? p.y - middle.y : p.x - middle.x; };
        ConnectorLanes lanes{startsHorizontal != extendStart, {}};
        lanes.offsets.reserve(route.points.size() - 3 + static_cast<int>(extendStart) + static_cast<int>(extendEnd));
        // A short perpendicular leg keeps the attachment in place while its adjacent run slides.
        if (extendStart) lanes.offsets.push_back(offset(to, beforeHorizontal));
        for (std::size_t i = 1; i + 2 < route.points.size(); ++i) {
            const auto p = i == vertex - 1 || i == vertex ? to : route.points[i];
            lanes.offsets.push_back(offset(p, horizontal(i)));
        }
        if (extendEnd) lanes.offsets.push_back(offset(to, !beforeHorizontal));
        connector.lanes = std::move(lanes);
    }
    connector.bends = static_cast<int>(connector.lanes->offsets.size()) + 1;
    auto next = shape;
    next.connector = std::make_shared<const Connector>(std::move(connector));
    if (!valid(next)) return false;
    shape = std::move(next);
    return true;
}

void sync_connector_positions(Document& doc) {
    const ConnectorTargets targets(doc);
    for (auto& shape : doc.shapes) {
        if (!shape.connector) continue;
        const auto ends = connector_endpoints(shape, targets);
        std::copy(ends.begin(), ends.end(), shape.points.begin());
    }
}

double rounded_corner(const ConnectorRoute& route, std::size_t i, int radius) {
    if (!radius || i == 0 || i + 1 == route.points.size()) return 0;
    return std::min({static_cast<double>(radius), distance(route.points[i - 1], route.points[i]) / 2,
                     distance(route.points[i], route.points[i + 1]) / 2});
}

std::vector<ConnectorDrawing> route_connectors(const Document& doc, const ConnectorTargets& targets) {
    if (std::ranges::none_of(doc.shapes, [](const Shape& s) { return bool(s.connector); })) return {};
    std::vector<ConnectorDrawing> result(doc.shapes.size());
    struct Segment {
        std::size_t shape, part;
        Point a, b;
        double length, firstCorner, lastCorner;
        double width;
    };
    struct Event { double x; int type; std::size_t segment; };
    std::vector<Segment> segments;
    std::vector<Event> events;
    for (std::size_t i = 0; i < doc.shapes.size(); ++i) {
        const auto& shape = doc.shapes[i];
        if (!shape.connector) continue;
        auto& drawing = result[i];
        drawing.route = route_connector(shape, targets);
        const auto& points = drawing.route.points;
        drawing.jumps.resize(points.size() - 1);
        if (!shape.visible_stroke()) continue;
        for (std::size_t k = 1; k < points.size(); ++k) {
            const auto a = points[k - 1], b = points[k];
            if (a == b) continue;
            const auto index = segments.size();
            segments.push_back({i, k - 1, a, b, distance(a, b),
                rounded_corner(drawing.route, k - 1, shape.radius), rounded_corner(drawing.route, k, shape.radius),
                shape.stroke_dip()});
            if (a.y == b.y) {
                events.push_back({std::min(a.x, b.x), 2, index});
                events.push_back({std::max(a.x, b.x), 0, index});
            } else {
                events.push_back({a.x, 1, index});
            }
        }
    }
    std::ranges::sort(events, [](const Event& a, const Event& b) {
        return std::tie(a.x, a.type, a.segment) < std::tie(b.x, b.type, b.segment);
    });
    std::map<std::pair<double, std::size_t>, std::size_t> active;
    for (const auto& event : events) {
        const auto& v = segments[event.segment];
        if (event.type == 0) active.erase({v.a.y, event.segment});
        if (event.type == 2) active.emplace(std::pair{v.a.y, event.segment}, event.segment);
        if (event.type != 1) continue;
        const auto minY = std::min(v.a.y, v.b.y), maxY = std::max(v.a.y, v.b.y);
        for (auto it = active.lower_bound({minY, 0}); it != active.end() && it->first.first < maxY; ++it) {
            const auto& h = segments[it->second];
            if (h.a.y <= minY || h.shape == v.shape) continue;
            const auto atH = std::abs(v.a.x - h.a.x), atV = std::abs(h.a.y - v.a.y);
            const bool horizontalOver = h.shape > v.shape;
            const auto overWidth = horizontalOver ? h.width : v.width;
            const double gap = overWidth / 2. + std::max(1., overWidth * .4);
            const double underDirection = horizontalOver ? (v.b.y < v.a.y ? 1. : -1.) : (h.b.x > h.a.x ? 1. : -1.);
            const auto underDistance = horizontalOver ? atV : atH;
            const auto underLength = horizontalOver ? v.length : h.length;
            const auto radius = std::min({
                3. + (h.width + v.width) / 2.,
                atH - h.firstCorner, h.length - atH - h.lastCorner,
                atV - v.firstCorner, v.length - atV - v.lastCorner,
                (underDirection > 0 ? underLength - underDistance : underDistance) - gap / 2
            });
            if (radius < 1) continue;
            auto& over = result[horizontalOver ? h.shape : v.shape];
            over.jumpReach = std::max(over.jumpReach, radius);
            result[h.shape].jumps[h.part].push_back(horizontalOver ? LineJump{atH, radius, true}
                : LineJump{atH + underDirection * radius, gap, false});
            result[v.shape].jumps[v.part].push_back(horizontalOver ? LineJump{atV + underDirection * radius, gap, false}
                : LineJump{atV, radius, true});
        }
    }
    for (auto& drawing : result)
        for (auto& jumps : drawing.jumps)
            std::ranges::sort(jumps, {}, &LineJump::distance);
    return result;
}
} // namespace fw3::design
