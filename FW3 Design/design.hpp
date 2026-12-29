#pragma once

#include "Fw3ToolIcon.hpp"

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

enum class Kind { line, triangle, quadrilateral, ellipse, compound, icon, connector };
enum class DragAxis { free, undecided, horizontal, vertical };
enum class CoordinateMode { absolute, normalized };
// Row-major positions. The two axes can be edited independently.
enum class TextPlacement { topLeft, top, topRight, left, center, right, bottomLeft, bottom, bottomRight };
inline constexpr std::array<std::wstring_view, 9> textPlacementKeys{
    L"top-left", L"top", L"top-right", L"left", L"center", L"right", L"bottom-left", L"bottom", L"bottom-right"};
constexpr int textColumn(TextPlacement p) { return static_cast<int>(p) % 3; }
constexpr int textRow(TextPlacement p) { return static_cast<int>(p) / 3; }
inline constexpr int defaultTextSize = 14, maxTextSize = 10000;
std::wstring with_line_breaks(std::wstring_view text, std::wstring_view lineBreak);
enum class Component {
    searchToolbar, searchResults, mailSidebar, imageToolbar, confirmation, statusBar, toggle,
    verticalScrollbar, horizontalScrollbar, scrollView, tabs, folderTree, paneDivider, contextMenu,
    dropdown, checkbox, radio, segmented, slider, progress, tooltip, textArea, searchField, count, custom
};
enum class ComponentCategory { navigation, input, feedback, app };

struct Point {
    double x{}, y{};
    friend bool operator==(Point, Point) = default;
};

struct Bounds {
    double left{}, top{}, right{}, bottom{};
    friend bool operator==(Bounds, Bounds) = default;
};

using Contours = std::vector<std::vector<Point>>;
struct ShapeImage;
struct NeonEffect {
    int radius = 14, intensity = 70;
    std::optional<std::uint32_t> color;
    int autoTransparency{};
    friend bool operator==(const NeonEffect&, const NeonEffect&) = default;
};

enum class Arrowhead { none, triangle, open, stealth, diamond, oval };
enum class Magnet { left, top, right, bottom, topLeft, topRight, bottomRight, bottomLeft, center };
struct ConnectionTarget {};
struct ConnectorLink {
    std::shared_ptr<const ConnectionTarget> target;
    Magnet magnet{};
    friend bool operator==(const ConnectorLink&, const ConnectorLink&) = default;
};
struct ConnectorLanes {
    bool startsHorizontal{};
    std::vector<double> offsets;
    friend bool operator==(const ConnectorLanes&, const ConnectorLanes&) = default;
};
struct Connector {
    std::array<ConnectorLink, 2> links;
    std::array<Arrowhead, 2> heads{Arrowhead::none, Arrowhead::triangle};
    int bends = -1;
    std::optional<ConnectorLanes> lanes;
    friend bool operator==(const Connector&, const Connector&) = default;
};

enum class GradientDirection { leftToRight, rightToLeft, centerOut, outsideIn };
struct Gradient {
    GradientDirection direction;
    std::uint32_t endColor;
    friend bool operator==(const Gradient&, const Gradient&) = default;
};

enum class StrokeStyle { solid, dot, shortDash, dash, longDash, dashDot, dashDotDot };
inline constexpr std::array<std::string_view, 7> strokeKeys{
    "solid", "dot", "short", "dash", "long", "dash-dot", "dash-dot-dot"};
std::span<const int> stroke_pattern(StrokeStyle style);
inline constexpr int minPatternSpacing = 2;
enum class PatternKind { slash, backslash, dots, horizontal, vertical, grid, mesh, checker, brick, zigzag, cross, rings };
inline constexpr std::array<std::string_view, 12> patternKeys{
    "slash", "backslash", "dots", "horizontal", "vertical", "grid", "mesh", "checker", "brick", "zigzag", "cross", "rings"};
struct FillPattern {
    PatternKind kind{};
    int spacing = 12;
    std::uint32_t color = 0xff303030;
    friend bool operator==(FillPattern, FillPattern) = default;
};

struct Features;
struct Shape {
    Kind kind{};
    std::array<Point, 4> points{};
    int radius{};
    std::optional<std::uint32_t> fillColor, strokeColor;
    std::optional<Gradient> fillGradient, strokeGradient;
    std::optional<FillPattern> pattern;
    // A merged shape shares its contours in local 0–1 coordinates. The two points hold its canvas bounds.
    std::shared_ptr<const Contours> contours;
    std::wstring label;
    std::wstring text;
    TextPlacement textPlacement = TextPlacement::center;
    int textSize = defaultTextSize;
    bool wrapText{};
    bool locked{};
    ui::ToolIcon icon = ui::ToolIcon::none;
    std::shared_ptr<const Component> component;
    std::optional<double> strokeWidth;
    StrokeStyle strokeStyle{};
    int rotationDegrees{}, frameDegrees{};
    bool flipX{}, flipY{};
    std::shared_ptr<const ConnectionTarget> connectionTarget;
    std::shared_ptr<const Connector> connector;
    std::shared_ptr<const ShapeImage> image;
    bool stretchImage{};
    std::optional<NeonEffect> neon;
    int transparency{};
    // Images and theme-derived colors have no editable ARGB channel.
    int fillTransparency{}, strokeTransparency{};
    std::shared_ptr<const Features> features;
    friend bool operator==(const Shape&, const Shape&) = default;

    // One stroke unit is 0.25 pt, or 1/3 DIP at 96 DIP per inch.
    double stroke_dip(double fallback = 2) const { return strokeWidth.value_or(fallback) / 3.; }

    bool visible_stroke() const {
        return strokeWidth != 0 && transparency < 100 && strokeTransparency < 100 && (!strokeColor || (*strokeColor >> 24) ||
            (strokeGradient && (strokeGradient->endColor >> 24)));
    }
};

struct Guides {
    Bounds reference;
    int horizontalGap{}, verticalGap{};
};

struct Document {
    std::vector<Shape> shapes;
    std::optional<Guides> guides;
    CoordinateMode coordinates = CoordinateMode::absolute;
    std::wstring intent;
    std::optional<Bounds> artboard;
    std::optional<std::uint32_t> artboardColor;
};

inline constexpr int maxGap = 10000;
inline constexpr int maxStrokeWidth = 64;
std::optional<double> parse_stroke_width(std::wstring_view text);
inline constexpr int maxNeonRadius = 128;
inline constexpr std::size_t maxShapes = 5000;
inline constexpr std::size_t maxContourPoints = 12000;
inline constexpr std::size_t maxLabelLength = 120;
inline constexpr std::size_t maxTextLength = 240;
inline constexpr std::size_t maxIntentLength = 2000;
inline constexpr std::size_t maxFileBytes = 64 * 1024 * 1024;
inline constexpr double vertexTolerance = .001;

std::string_view name(Kind kind);
std::wstring_view layer_kind_name(Kind kind);
std::wstring_view layer_title(const Shape& shape);
std::vector<int> find_layers(const Document& doc, std::wstring_view query);
void write_layers(std::ostream& out, const Document& doc, std::wstring_view query);
std::optional<Kind> parse_kind(std::string_view value);
std::optional<std::uint32_t> parse_color(std::string_view value);
int point_count(Kind kind);
int anchor_count(Kind kind);
inline constexpr int iconFirstCorner = 4;
Point anchor(const Shape& shape, int index);
struct EdgeGrip { Point middle, normal; };
int edge_grip_count(Kind kind);
int side_count(Kind kind);
Point side_midpoint(const Shape& shape, int edge);
std::optional<EdgeGrip> edge_grip(const Shape& shape, int edge);
void move_edge(Shape& shape, int edge, double distance, bool symmetric);
void scale_from_center(Shape& shape, double change);
Bounds bounds(const Shape& shape);
Bounds frame_bounds(const Shape& shape);
std::optional<Bounds> content_bounds(const Document& doc, bool includeGuides = true);
bool valid_annotation(std::wstring_view text, std::size_t limit);
Shape make_shape(Kind kind, Point position, double size = 104);
Shape make_primitive(Kind kind, Point position, double size = 104);
Shape make_icon(ui::ToolIcon icon, Point position, double size = 32);
enum class UiObject { button, field, card, badge, heading, divider };
Shape make_ui_object(UiObject object, Point position);
std::optional<UiObject> parse_ui_object(std::wstring_view value);
struct ComponentInfo { std::wstring_view key; const wchar_t* title; ComponentCategory category; };
std::span<const ComponentInfo> component_catalog();
const ComponentInfo& component_info(Component component);
std::optional<Component> parse_component(std::wstring_view key);
std::vector<Shape> make_component(Component component, Point origin);
std::optional<Shape> make_compound(Contours outline);
std::optional<Shape> vector_text(std::wstring_view text, Bounds area, bool bold = false,
                                 std::uint32_t color = 0xff000000u);
std::optional<Shape> clip_lettering(const Shape& lettering, const Shape& surface);
Point contour_point(const Shape& shape, Point point);
bool is_polygon(Kind kind);
constexpr bool has_fill(Kind kind) { return kind != Kind::line && kind != Kind::icon && kind != Kind::connector; }
constexpr bool supports_neon(Kind kind) { return kind != Kind::icon; }
constexpr bool has_rounding(Kind kind) { return kind == Kind::triangle || kind == Kind::quadrilateral || kind == Kind::connector; }
struct StylePatch {
    std::optional<std::optional<std::uint32_t>> fill, stroke;
    std::optional<Gradient> fillGradient, strokeGradient;
    std::optional<int> radius;
    std::optional<std::optional<double>> strokeWidth;
    std::optional<StrokeStyle> strokeStyle;
    std::optional<std::shared_ptr<const ShapeImage>> image;
    std::optional<std::optional<NeonEffect>> neon;
    std::optional<std::optional<FillPattern>> pattern;
};
bool apply_style(Shape& shape, const StylePatch& patch);
double visible_outline_width(const Shape& shape);
std::uint32_t automatic_neon_color(std::uint32_t fill);
bool can_merge(const Shape& shape);
enum class MergeResult { success, unsupported, disconnected, geometryError };
struct TreadPath {
    std::vector<Point> points;
    double length{}, thickness{}, gapFraction{};
    bool notched{};
};
std::optional<TreadPath> tread_path(const Shape& shape, double thickness, double gapFraction);
std::optional<Shape> make_tread(const TreadPath& path, int count);
MergeResult merge_shapes(Document& doc, std::span<const int> indices);
class SpatialIndex {
    struct Item {Bounds box; int layer;};
    struct Node {Bounds box; int first,last,right;};
    std::vector<Item> items;
    std::vector<Node> tree;
    std::vector<int> connectors, matches;
    size_t count{};
    int build(int first,int last);
public:
    void clear() noexcept {count=0;}
    // Result is ascending in z order and expires at the next query.
    std::span<const int> near_layers(std::span<const Shape> shapes,Point p,double margin);
};
std::optional<Point> snap_to_anchor(std::span<const Shape> shapes, int ignored, Point point, DragAxis axis,
                                    double tolerance, std::optional<Point> direction = {}, const Component* ignoredGroup = nullptr,
                                    SpatialIndex* index=nullptr);
bool valid(const Shape& shape);
bool set_guides(Document& doc, const Shape& shape, int horizontalGap, int verticalGap);
bool set_artboard(Document& doc, Point origin, Point size);
void move(Shape& shape, Point delta);
enum class Arrangement { left, center, right, top, middle, bottom, distributeX, distributeY };
enum class ArrangeResult { changed, unchanged, invalidSelection, tooCrowded, outsideCanvas };
using ArrangementUpdates = std::vector<std::pair<int, std::array<Point, 4>>>;
ArrangeResult prepare_arrangement(const Document& doc, std::span<const int> indices, Arrangement arrangement,
                                  ArrangementUpdates& updates, bool onArtboard = false,
                                  std::optional<int> referenceIndex = {});
std::size_t arrangement_unit_count(const Document& doc, std::span<const int> indices, bool onArtboard = false);
ArrangeResult arrange_shapes(Document& doc, std::span<const int> indices, Arrangement arrangement,
                             bool onArtboard = false);

enum class StackMove { front, forward, backward, back };
// The returned permutation gives the previous index of each new layer.
std::vector<int> stack_order(const Document& doc, std::span<const int> indices, StackMove direction);
std::vector<int> inverse_stack_order(std::span<const int> order);
// Applies a complete permutation, as returned by stack_order.
void apply_stack_order(Document& doc, std::span<const int> order);

bool set_bounds(Shape& shape, Point topLeft, Point size);
bool resize(Shape& shape, bool vertical, double change);
Bounds selection_bounds(const Document& doc, std::span<const int> indices);
bool scale_about(Shape& shape, bool vertical, double pivot, double factor);
bool scale_uniform(Shape& shape, Point pivot, double factor);
std::array<Point, 9> group_grips(Bounds b);
bool has_group(const Document& doc, std::span<const int> indices);
bool rotate_about(Shape& shape, Point pivot, int degrees);
bool flip_about(Shape& shape, Point pivot, bool horizontal);
std::vector<int> group_members(const Document& doc, std::span<const int> indices);
std::vector<int> expand_groups(const Document& doc, std::span<const int> indices);
std::vector<int> marquee_selection(const Document& doc, Bounds area);
std::vector<Shape> duplicate_shapes(const Document& doc, std::span<const int> indices, Point delta);
void move_handle(Shape& shape, int index, Point to);
void round_resize(Shape& shape, Point grip, bool centered);
Point constrain_drag(Point delta, DragAxis& axis);
std::optional<Point> snap_handle(Shape& shape, int index, const std::optional<Guides>& guides,
                                 DragAxis axis, double tolerance, std::optional<Bounds> internal = {},
                                 std::optional<Bounds> artboard = {});
std::optional<Point> snap_to_guides(const std::optional<Guides>& guides, std::optional<Bounds> internal,
                                   Point point, DragAxis axis, double tolerance, std::optional<Bounds> artboard = {});
struct MoveSnap { Point offset, marker; };

// Fixed geometry for one drag. Excluded shape indices must be sorted.
class EdgeTargets {
    struct Segment { bool horizontal; unsigned order{}; double level, low, high; };
    std::array<std::vector<Segment>,2> segments;
    static std::optional<Segment> segment(const Shape& shape, int side);
public:
    EdgeTargets(std::span<const Shape> shapes, std::span<const int> excluded);
    std::optional<MoveSnap> match(const Shape& source, Point delta, double tolerance, int side = -1) const;
};
std::optional<MoveSnap> snap_move(Bounds bounds, Point delta, const std::optional<Guides>& guides,
                                 std::optional<Bounds> internal, double tolerance, std::optional<Bounds> artboard = {},
                                 DragAxis axis = DragAxis::free);
std::optional<Point> snap(const Guides& guides, Point point, double tolerance);
double nearest_guide(double value, double start, double size, int gap);

double round_dip(double value);
std::string json(const Document& doc);
std::string handoff_prompt(const Document& doc);
bool read(std::istream& input, Document& doc);
struct FileRevision {
    std::array<std::uint8_t, 16> fileId{};
    std::uint64_t volume{}, size{};
    std::int64_t written{}, changed{};
    friend bool operator==(const FileRevision&, const FileRevision&) = default;
};

enum class SaveResult { saved, conflict, busy, failed };
struct SaveOptions {
    std::optional<FileRevision> expected;
    bool replace = true;
};

bool load(const std::filesystem::path& path, Document& doc, FileRevision* revision = nullptr);
SaveResult save_with_options(const std::filesystem::path& path, const Document& doc,
                             SaveOptions options, FileRevision* revision = nullptr);
std::optional<std::string> save_and_serialize(const std::filesystem::path& path, const Document& doc);

} // namespace fw3::design
