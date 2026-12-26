#pragma once
#include "design.hpp"
#include <unordered_map>

namespace fw3::design {
inline constexpr int maxConnectorBends = 32;
inline constexpr std::array<std::string_view, 6> arrowheadKeys{"none", "triangle", "open", "stealth", "diamond", "oval"};
inline constexpr std::array<std::string_view, 9> magnetKeys{
    "left", "top", "right", "bottom", "top-left", "top-right", "bottom-right", "bottom-left", "center"};

struct MagnetHit {
    int index;
    Magnet magnet;
    Point point;
};

class ConnectorTargets {
public:
    explicit ConnectorTargets(const Document& doc);
    const Shape* find(const ConnectorLink& link) const;
private:
    std::unordered_map<const ConnectionTarget*, const Shape*> targets;
};

struct ConnectorRoute {
    std::vector<Point> points;
    Bounds bounds() const;
};

struct LineJump {
    double distance, radius;
    bool over;
};

struct ConnectorDrawing {
    ConnectorRoute route;
    std::vector<std::vector<LineJump>> jumps;
    double jumpReach{};
};

Shape make_connector(Point start, Point end);
bool can_attach(Kind kind);
Point magnet_point(const Shape& shape, Magnet magnet);
std::optional<MagnetHit> nearest_magnet(const Document& doc, Point point, double tolerance);
void set_connector_end(Shape& connector, int end, Point position, Shape* target = nullptr, Magnet magnet = {});
std::array<Point, 2> connector_endpoints(const Shape& shape, const ConnectorTargets& targets);
ConnectorRoute route_connector(const Shape& shape, const ConnectorTargets& targets);
bool move_connector_bend(Shape& shape, const ConnectorRoute& route, std::size_t vertex, Point to);
bool remove_connector_bend(Shape& shape, const ConnectorTargets& targets, std::size_t vertex);
void set_connector_bends(Connector& connector, int bends);
void sync_connector_positions(Document& doc);
double rounded_corner(const ConnectorRoute& route, std::size_t vertex, int radius);
std::vector<ConnectorDrawing> route_connectors(const Document& doc, const ConnectorTargets& targets);
} // namespace fw3::design
