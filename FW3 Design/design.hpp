#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fw3::design {

enum class Kind { line, triangle, quadrilateral, ellipse, compound };
enum class DragAxis { free, undecided, horizontal, vertical };
enum class CoordinateMode { absolute, normalized };

struct Point {
    double x{}, y{};
    friend bool operator==(Point, Point) = default;
};

struct Bounds {
    double left{}, top{}, right{}, bottom{};
};

using Contours = std::vector<std::vector<Point>>;

struct Shape {
    Kind kind{};
    std::array<Point, 4> points{};
    int radius{};
    std::optional<std::uint32_t> fillColor, strokeColor;
    // A merged shape shares its contours in local 0–1 coordinates. The two points hold its canvas bounds.
    std::shared_ptr<const Contours> contours;
};

struct Guides {
    Bounds reference;
    int horizontalGap{}, verticalGap{};
};

struct Document {
    std::vector<Shape> shapes;
    std::optional<Guides> guides;
    CoordinateMode coordinates = CoordinateMode::absolute;
};

inline constexpr int maxGap = 10000;
inline constexpr std::size_t maxShapes = 5000;
inline constexpr std::size_t maxContourPoints = 12000;
inline constexpr double vertexTolerance = .001;

std::string_view name(Kind kind);
std::optional<Kind> parse_kind(std::string_view value);
std::optional<std::uint32_t> parse_color(std::string_view value);
int point_count(Kind kind);
int anchor_count(Kind kind);
Point anchor(const Shape& shape, int index);
Bounds bounds(const Shape& shape);
Shape make_shape(Kind kind, Point position, double size = 104);
std::optional<Shape> make_compound(Contours outline);
Point contour_point(const Shape& shape, Point point);
bool is_polygon(Kind kind);
bool can_merge(const Shape& shape);
enum class MergeResult { success, unsupported, disconnected, geometryError };
MergeResult merge_shapes(Document& doc, std::span<const int> indices);
std::optional<Point> snap_to_vertex(std::span<const Shape> shapes, int ignored, Point point, DragAxis axis,
                                    double tolerance);
bool valid(const Shape& shape);
bool set_guides(Document& doc, const Shape& shape, int horizontalGap, int verticalGap);
void move(Shape& shape, Point delta);
bool resize(Shape& shape, bool vertical, double change);
void move_handle(Shape& shape, int index, Point to);
Point constrain_drag(Point delta, DragAxis& axis);
std::optional<Point> snap_handle(Shape& shape, int index, const std::optional<Guides>& guides,
                                 DragAxis axis, double tolerance, std::optional<Bounds> internal = {});
std::optional<Point> snap_to_guides(const std::optional<Guides>& guides, std::optional<Bounds> internal,
                                   Point point, DragAxis axis, double tolerance);
std::optional<Point> snap(const Guides& guides, Point point, double tolerance);
double nearest_guide(double value, double start, double size, int gap);

std::string json(const Document& doc);
bool read(std::istream& input, Document& doc);
bool load(const std::filesystem::path& path, Document& doc);
bool save(const std::filesystem::path& path, const Document& doc);

} // namespace fw3::design
