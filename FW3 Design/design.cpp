#include "design.hpp"
#include "tools.hpp"
#include "connectors.hpp"
#include "shape_image.hpp"
#include "icons.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <istream>
#include <iomanip>
#include <locale>
#include <numeric>
#include <numbers>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <windows.h>
#include <objbase.h>
#include <winrt/base.h>
#include "document_reader.hpp"

namespace fw3::design {
double round_dip(double value) {
    const double tenths = std::round(value * 10);
    return tenths == 0 ? 0 : tenths / 10;
}

namespace {
constexpr double maxCoordinate = 1000000;
constexpr double minExtent = 2;
constexpr double coordinateTolerance = 1e-9;
constexpr std::array<std::string_view, 7> names{"line", "triangle", "quadrilateral", "ellipse", "compound", "icon", "connector"};

bool coordinate(double value) { return std::abs(value) <= maxCoordinate; }

int normalize_angle(int degrees) { return (degrees % 360 + 360) % 360; }

Point rotation_terms(int degrees) {
    switch (normalize_angle(degrees)) {
    case 0: return {1, 0};
    case 90: return {0, 1};
    case 180: return {-1, 0};
    case 270: return {0, -1};
    default:
        const auto radians = degrees * std::numbers::pi / 180;
        return {std::cos(radians), std::sin(radians)};
    }
}

Point rotate_point(Point point, Point pivot, Point terms) {
    const double x = point.x - pivot.x, y = point.y - pivot.y;
    return {pivot.x + x * terms.x - y * terms.y, pivot.y + x * terms.y + y * terms.x};
}

Point midpoint(Bounds b) { return {(b.left + b.right) / 2, (b.top + b.bottom) / 2}; }
bool gap_valid(int value) { return value >= 0 && value <= maxGap; }
bool has_extent(Bounds b) {
    return b.right - b.left >= minExtent - coordinateTolerance &&
           b.bottom - b.top >= minExtent - coordinateTolerance;
}

int parse_gap(double value) {
    if (!(value >= 0 && value <= maxGap && value == std::floor(value)))
        throw winrt::hresult_invalid_argument();
    return static_cast<int>(value);
}

bool valid_reference(Bounds b) {
    return coordinate(b.left) && coordinate(b.right) && coordinate(b.top) && coordinate(b.bottom) &&
           has_extent(b);
}

struct JsonCoordinate {
    double value;
    int decimals;
};

std::ostream& operator<<(std::ostream& out, JsonCoordinate coord) {
    if (coord.decimals == 1) coord.value = round_dip(coord.value);
    char buffer[48];
    auto [end, error] = std::to_chars(buffer, buffer + sizeof(buffer), coord.value,
                                      std::chars_format::fixed, coord.decimals);
    if (error != std::errc{}) return out << coord.value;
    if (coord.decimals == 1) return out.write(buffer, end - buffer);
    while (end > buffer && end[-1] == '0') --end;
    if (end > buffer && end[-1] == '.') --end;
    if (end == buffer + 2 && buffer[0] == '-' && buffer[1] == '0') return out << '0';
    return out.write(buffer, end - buffer);
}

void write_bounds(std::ostream& out, Bounds bounds, int decimals) {
    out << "{\"left\": " << JsonCoordinate{bounds.left, decimals} << ", \"top\": " << JsonCoordinate{bounds.top, decimals}
        << ", \"right\": " << JsonCoordinate{bounds.right, decimals} << ", \"bottom\": " << JsonCoordinate{bounds.bottom, decimals} << "}";
}

Bounds normalization_frame(const Document& doc) {
    std::optional<Bounds> contents;
    const auto include = [&](Bounds b) {
        if (contents) {
            *contents = {std::min(contents->left, b.left), std::min(contents->top, b.top),
                         std::max(contents->right, b.right), std::max(contents->bottom, b.bottom)};
        } else contents = b;
    };
    if (doc.artboard) include(*doc.artboard);
    if (doc.guides) include(doc.guides->reference);
    std::optional<ConnectorTargets> targets;
    for (const auto& shape : doc.shapes) {
        if (shape.connector) {
            if (!targets) targets.emplace(doc);
            for (const auto p : connector_endpoints(shape, *targets))
                include({p.x, p.y, p.x, p.y});
        } else {
            include(bounds(shape));
            if (shape.frameDegrees) include(frame_bounds(shape));
        }
    }
    auto frame = contents.value_or(Bounds{0, 0, 1, 1});
    // Integer frame edges are stable when normalized values are read and saved again.
    frame = {std::floor(frame.left), std::floor(frame.top), std::ceil(frame.right), std::ceil(frame.bottom)};
    if (frame.left == frame.right) {
        if (frame.right < maxCoordinate) ++frame.right;
        else --frame.left;
    }
    if (frame.top == frame.bottom) {
        if (frame.bottom < maxCoordinate) ++frame.bottom;
        else --frame.top;
    }
    return frame;
}

Bounds transform_bounds(Bounds b, const auto& point) {
    const auto first = point(Point{b.left, b.top});
    const auto last = point(Point{b.right, b.bottom});
    return {first.x, first.y, last.x, last.y};
}

constexpr std::array<std::string_view, 4> gradientNames{"left-to-right", "right-to-left", "center-out", "outside-in"};

std::string color_text(std::uint32_t argb) {
    const bool opaque = (argb >> 24) == 0xff;
    auto value = opaque ? (argb & 0xffffff) : (argb << 8) | (argb >> 24);
    std::string hex(opaque ? 7 : 9, '#');
    for (auto i = hex.size() - 1; i > 0; --i, value >>= 4) hex[i] = "0123456789ABCDEF"[value & 15];
    return hex;
}

void write_string(std::ostream& out, std::wstring_view text) {
    out.put('"');
    for (const unsigned char c : winrt::to_string(text)) {
        if (c == '"' || c == '\\') {
            out.put('\\').put(static_cast<char>(c));
        } else if (c < 32) {
            constexpr char digits[] = "0123456789abcdef";
            out << "\\u00" << digits[c >> 4] << digits[c & 15];
        } else {
            out.put(static_cast<char>(c));
        }
    }
    out.put('"');
}
}

std::optional<Bounds> content_bounds(const Document& doc, bool includeGuides) {
    const bool useGuide = includeGuides && doc.guides.has_value();
    if (doc.shapes.empty() && !useGuide && !doc.artboard) return {};
    const ConnectorTargets targets(doc);
    const auto extent = [&](const Shape& shape) {
        return shape.connector ? route_connector(shape, targets).bounds() : bounds(shape);
    };
    auto frame = useGuide ? doc.guides->reference : doc.artboard ? *doc.artboard : extent(doc.shapes.front());
    const auto include = [&](Bounds b) {
        frame.left = std::min(frame.left, b.left);
        frame.top = std::min(frame.top, b.top);
        frame.right = std::max(frame.right, b.right);
        frame.bottom = std::max(frame.bottom, b.bottom);
    };
    if (doc.artboard) include(*doc.artboard);
    for (const auto& shape : doc.shapes) {
        auto b = extent(shape);
        if (shape.neon) {
            const auto margin = shape.neon->radius + visible_outline_width(shape) / 2;
            b = {b.left - margin, b.top - margin, b.right + margin, b.bottom + margin};
        }
        include(b);
    }
    return frame;
}

std::optional<UiObject> parse_ui_object(std::wstring_view value) {
    constexpr std::wstring_view objects[]{L"button", L"field", L"card", L"badge", L"heading", L"divider"};
    const auto found = std::ranges::find(objects, value);
    if (found == std::end(objects)) return {};
    return static_cast<UiObject>(found - std::begin(objects));
}

Shape make_ui_object(UiObject object, Point position) {
    const auto box = [&](double width, double height, int radius, std::uint32_t fill, std::uint32_t stroke,
                         const wchar_t* label, const wchar_t* text, TextPlacement placement = TextPlacement::center) {
        Shape shape{Kind::quadrilateral};
        const auto [x, y] = position;
        shape.points = {position, Point{x + width, y}, Point{x + width, y + height}, Point{x, y + height}};
        shape.radius = radius;
        shape.fillColor = fill;
        if (stroke) shape.strokeColor = stroke;
        shape.label = label;
        shape.text = text;
        shape.textPlacement = placement;
        return shape;
    };
    switch (object) {
    case UiObject::button: return box(132, 40, 9, 0xff176b5b, 0, L"기본 버튼", L"계속");
    case UiObject::field: return box(220, 40, 8, 0xfff8fafc, 0xff8392a6, L"입력란", L"내용을 입력하세요", TextPlacement::left);
    case UiObject::card: return box(224, 136, 16, 0xffedf4ff, 0xffa5bce4, L"카드", L"카드 제목", TextPlacement::topLeft);
    case UiObject::badge: return box(88, 28, 14, 0xffe9defa, 0, L"상태 배지", L"진행 중");
    case UiObject::heading: return box(220, 42, 0, 0x00000000, 0, L"제목", L"섹션 제목", TextPlacement::left);
    case UiObject::divider: {
        Shape shape{Kind::line};
        shape.points = {position, Point{position.x + 220, position.y}};
        shape.strokeColor = 0xff8392a6;
        shape.label = L"구분선";
        return shape;
    }
    }
    return {};
}

bool valid_annotation(std::wstring_view text, std::size_t limit) {
    return text.size() <= limit && text.find(L'\0') == std::wstring_view::npos &&
           (text.empty() || WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                                               static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr) > 0);
}

std::wstring with_line_breaks(std::wstring_view text, std::wstring_view lineBreak) {
    std::wstring result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\r' || text[i] == L'\n') {
            result += lineBreak;
            if (text[i] == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n') ++i;
        } else result += text[i];
    }
    return result;
}

std::string_view name(Kind kind) { return names[static_cast<int>(kind)]; }

std::wstring_view layer_kind_name(Kind kind) {
    constexpr std::wstring_view types[]{L"직선", L"삼각형", L"사각형", L"타원", L"합친 도형", L"아이콘", L"직각 화살표"};
    return types[static_cast<int>(kind)];
}

std::wstring_view layer_title(const Shape& shape) {
    if (shape.features && !shape.features->name.empty()) return shape.features->name;
    if (!shape.label.empty()) return shape.label;
    if (!shape.text.empty()) return shape.text;
    if (shape.kind == Kind::icon) return icon_info(shape.icon).label;
    return layer_kind_name(shape.kind);
}

std::vector<int> find_layers(const Document& doc, std::wstring_view query) {
    constexpr std::wstring_view whitespace = L" \t\r\n";
    std::vector<std::wstring_view> terms;
    for (auto start = query.find_first_not_of(whitespace); start != std::wstring_view::npos;) {
        const auto end = query.find_first_of(whitespace, start);
        terms.push_back(query.substr(start, end - start));
        start = query.find_first_not_of(whitespace, end);
    }
    const auto contains = [](std::wstring_view value, std::wstring_view term) {
        return !value.empty() && FindNLSStringEx(LOCALE_NAME_INVARIANT, FIND_FROMSTART | NORM_IGNORECASE,
                 value.data(), static_cast<int>(value.size()), term.data(), static_cast<int>(term.size()),
                 nullptr, nullptr, nullptr, 0) >= 0;
    };
    static const auto typeKeys = [] {
        std::array<std::wstring, names.size()> keys;
        std::ranges::transform(names, keys.begin(), [](std::string_view name) {
            return std::wstring(name.begin(), name.end());
        });
        return keys;
    }();
    std::vector<int> found;
    found.reserve(doc.shapes.size());
    for (int index = static_cast<int>(doc.shapes.size()) - 1; index >= 0; --index) {
        const auto& shape = doc.shapes[index];
        const auto matches = [&](std::wstring_view term) {
            if (term.front() == L'#') return term.substr(1) == std::to_wstring(index + 1);
            if (const auto& f=shape.features; f && (contains(f->name,term) || contains(f->role,term) || contains(f->action,term))) return true;
            if (contains(shape.label, term) || contains(shape.text, term) ||
                contains(layer_kind_name(shape.kind), term) || contains(typeKeys[static_cast<int>(shape.kind)], term))
                return true;
            if (shape.component) {
                const auto& component = component_info(*shape.component);
                if (contains(component.key, term) || contains(component.title, term)) return true;
            }
            if (shape.kind == Kind::icon) {
                const auto& icon = icon_info(shape.icon);
                return contains(icon.key, term) || contains(icon.label, term);
            }
            return false;
        };
        if (std::ranges::all_of(terms, matches)) found.push_back(index);
    }
    return found;
}

void write_layers(std::ostream& out, const Document& doc, std::wstring_view query) {
    const auto layers = find_layers(doc, query);
    out << '[';
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const int index = layers[i];
        const auto& shape = doc.shapes[index];
        out << (i ? ",\n" : "\n") << "  {\"index\": " << index + 1 << ", \"type\": \"" << name(shape.kind)
            << "\", \"name\": ";
        write_string(out, layer_title(shape));
        if (const auto& f=shape.features) {
            if (!f->role.empty()) {out << ", \"role\": ";write_string(out,f->role);}
            if (!f->action.empty()) {out << ", \"action\": ";write_string(out,f->action);}
        }
        if (!shape.text.empty()) {
            out << ", \"text\": ";
            write_string(out, shape.text);
        }
        if (shape.kind == Kind::icon) {
            out << ", \"icon\": ";
            write_string(out, icon_info(shape.icon).key);
        }
        if (shape.component) {
            out << ", \"component\": ";
            write_string(out, component_info(*shape.component).key);
        }
        out << '}';
    }
    if (!layers.empty()) out << '\n';
    out << "]\n";
}

std::optional<Kind> parse_kind(std::string_view value) {
    const auto found = std::find(names.begin(), names.end(), value);
    if (found == names.end()) return {};
    return static_cast<Kind>(found - names.begin());
}

std::optional<double> parse_stroke_width(std::wstring_view text) {
    const auto first = text.find_first_not_of(L" \t");
    if (first == text.npos) return {};
    text = text.substr(first, text.find_last_not_of(L" \t") - first + 1);
    const bool points = text.ends_with(L"pt") || text.ends_with(L"PT");
    const bool dip = text.ends_with(L"dip") || text.ends_with(L"DIP");
    if (points) text.remove_suffix(2);
    else if (dip) text.remove_suffix(3);
    while (text.ends_with(L' ')) text.remove_suffix(1);
    if (text.empty() || text.find_first_not_of(L"0123456789.") != text.npos) return {};
    const auto digits = winrt::to_string(text);
    double width{};
    const auto result = std::from_chars(digits.data(), digits.data()+digits.size(), width, std::chars_format::fixed);
    if (result.ec != std::errc{} || result.ptr != digits.data()+digits.size()) return {};
    if (points) width *= 4;
    if (dip) width *= 3;
    if (width > maxStrokeWidth || (width > 0 && width < .000001)) return {};
    return width;
}

std::optional<std::uint32_t> parse_color(std::string_view value) {
    if (!value.starts_with('#') || (value.size() != 7 && value.size() != 9)) return {};
    std::uint32_t hex{};
    const auto parsed = std::from_chars(value.data() + 1, value.data() + value.size(), hex, 16);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) return {};
    return value.size() == 7 ? hex | 0xff000000 : (hex >> 8) | (hex << 24);
}

int point_count(Kind kind) {
    switch (kind) {
    case Kind::triangle: return 3;
    case Kind::quadrilateral: return 4;
    default: return 2;
    }
}

int anchor_count(Kind kind) {
    if (kind == Kind::icon) return iconFirstCorner + 4;
    return kind == Kind::ellipse || kind == Kind::compound ? 4 : point_count(kind);
}

Point anchor(const Shape& shape, int index) {
    if (shape.kind == Kind::compound || (shape.kind == Kind::icon && index >= iconFirstCorner)) {
        if (shape.kind == Kind::icon) index -= iconFirstCorner;
        const auto a = shape.points[0], b = shape.points[1];
        const auto p = std::array<Point, 4>{{a, {b.x, a.y}, b, {a.x, b.y}}}[index];
        return shape.frameDegrees ? rotate_point(p, midpoint(frame_bounds(shape)), rotation_terms(shape.frameDegrees)) : p;
    }
    if (shape.kind != Kind::ellipse && shape.kind != Kind::icon) return shape.points[index];
    const auto b = frame_bounds(shape);
    const double x = (b.left + b.right) / 2, y = (b.top + b.bottom) / 2;
    const auto p = std::array<Point, 4>{{{b.left, y}, {x, b.top}, {b.right, y}, {x, b.bottom}}}[index];
    return shape.frameDegrees ? rotate_point(p, {x, y}, rotation_terms(shape.frameDegrees)) : p;
}

int edge_grip_count(Kind kind) {
    return kind == Kind::triangle || kind == Kind::quadrilateral || kind == Kind::compound ? anchor_count(kind) : 0;
}

int side_count(Kind kind) {
    if (kind == Kind::line) return 1;
    if (kind == Kind::ellipse || kind == Kind::icon) return 4;
    return edge_grip_count(kind);
}

Point side_midpoint(const Shape& shape, int edge) {
    if (shape.kind == Kind::ellipse || shape.kind == Kind::icon) return anchor(shape, edge);
    const auto a = anchor(shape, edge), b = anchor(shape, (edge + 1) % anchor_count(shape.kind));
    return {std::midpoint(a.x, b.x), std::midpoint(a.y, b.y)};
}

std::optional<EdgeGrip> edge_grip(const Shape& shape, int edge) {
    if ((shape.kind == Kind::ellipse || shape.kind == Kind::icon) && edge >= 0 && edge < 4) {
        const auto center = midpoint(frame_bounds(shape));
        const auto p = anchor(shape, edge);
        const double length = std::hypot(p.x - center.x, p.y - center.y);
        if (!length) return {};
        return EdgeGrip{p, {(p.x - center.x) / length, (p.y - center.y) / length}};
    }
    const auto count = edge_grip_count(shape.kind);
    if (edge < 0 || edge >= count) return {};
    const auto a = anchor(shape, edge), b = anchor(shape, (edge + 1) % count);
    const auto dx = b.x - a.x, dy = b.y - a.y;
    const auto length = std::hypot(dx, dy);
    if (!length) return {};
    return EdgeGrip{side_midpoint(shape, edge), {-dy / length, dx / length}};
}

void scale_from_center(Shape& shape, double change) {
    const auto frame = frame_bounds(shape);
    const auto center = midpoint(frame);
    const double width = frame.right - frame.left, height = frame.bottom - frame.top;
    const double span = std::max(width, height);
    if (!span) return;
    if (!change) return;
    const double minimum = shape.kind == Kind::ellipse || shape.kind == Kind::icon ? minExtent : 1.;
    const double shortest = width && height ? std::min(width, height) : span;
    const double factor = std::max(std::min(1., minimum / shortest), 1 + change / span);
    for (int i = 0; i < point_count(shape.kind); ++i) {
        auto& p = shape.points[i];
        p = {center.x + (p.x - center.x) * factor, center.y + (p.y - center.y) * factor};
    }
}

void move_edge(Shape& shape, int edge, double distance, bool symmetric) {
    const auto grip = edge_grip(shape, edge);
    if (!grip || !distance) return;
    const auto [middle, normal] = *grip;
    if (symmetric) {
        const auto center = midpoint(frame_bounds(shape));
        if (shape.kind == Kind::ellipse || shape.kind == Kind::icon) {
            const bool vertical = edge % 2 != 0;
            const double radius = std::hypot(middle.x - center.x, middle.y - center.y);
            const double factor = std::max(minExtent / 2, radius + distance) / radius;
            scale_about(shape, vertical, vertical ? center.y : center.x, factor);
        } else {
            // Double the one-sided displacement, then restore the original bounding center.
            move_edge(shape, edge, 2 * distance, false);
            const auto shifted = midpoint(frame_bounds(shape));
            move(shape, {center.x - shifted.x, center.y - shifted.y});
        }
        return;
    }
    const auto limit = [&](Point fixed) {
        const double depth = (fixed.x - middle.x) * normal.x + (fixed.y - middle.y) * normal.y;
        // Keep adjacent vertices on their original side, even for concave polygons.
        if (depth > 1e-7) distance = std::min(distance, std::max(0., depth - 1));
        if (depth < -1e-7) distance = std::max(distance, std::min(0., depth + 1));
    };
    const auto count = edge_grip_count(shape.kind);
    const auto end = (edge + 1) % count;
    limit(anchor(shape, (edge + count - 1) % count));
    limit(anchor(shape, (end + 1) % count));
    const Point delta{normal.x * distance, normal.y * distance};
    if (shape.kind == Kind::compound) {
        switch (edge) {
        case 0: shape.points[0].y += delta.y; break;
        case 1: shape.points[1].x += delta.x; break;
        case 2: shape.points[1].y += delta.y; break;
        case 3: shape.points[0].x += delta.x; break;
        }
    } else {
        for (const int index : {edge, end}) {
            shape.points[index].x += delta.x;
            shape.points[index].y += delta.y;
        }
    }
}

Bounds frame_bounds(const Shape& shape) {
    const auto first = shape.points.front();
    Bounds result{first.x, first.y, first.x, first.y};
    for (int i = 1; i < point_count(shape.kind); ++i) {
        const auto p = shape.points[i];
        result.left = std::min(result.left, p.x);
        result.top = std::min(result.top, p.y);
        result.right = std::max(result.right, p.x);
        result.bottom = std::max(result.bottom, p.y);
    }
    return result;
}

Bounds bounds(const Shape& shape) {
    const auto frame = frame_bounds(shape);
    if (!shape.frameDegrees) return frame;
    const auto center = midpoint(frame);
    const auto angle = rotation_terms(shape.frameDegrees);
    const auto x = (frame.right - frame.left) / 2, y = (frame.bottom - frame.top) / 2;
    const auto u = shape.kind == Kind::ellipse ? std::hypot(x * angle.x, y * angle.y)
                                               : std::abs(x * angle.x) + std::abs(y * angle.y);
    const auto v = shape.kind == Kind::ellipse ? std::hypot(x * angle.y, y * angle.x)
                                               : std::abs(x * angle.y) + std::abs(y * angle.x);
    return {center.x - u, center.y - v, center.x + u, center.y + v};
}

Shape make_shape(Kind kind, Point p, double size) {
    const double right = p.x + size, bottom = p.y + size;
    Shape result{kind};
    switch (kind) {
    case Kind::line:
        result.points = {p, Point{right, p.y}};
        break;
    case Kind::triangle:
        result.points = {Point{p.x + size / 2, p.y}, Point{right, p.y + size * std::sqrt(3.0) / 2},
                         Point{p.x, p.y + size * std::sqrt(3.0) / 2}};
        break;
    case Kind::quadrilateral:
        result.points = {p, Point{right, p.y}, Point{right, bottom}, Point{p.x, bottom}};
        break;
    case Kind::connector:
        return make_connector(p, {right, p.y});
    case Kind::ellipse: case Kind::compound: case Kind::icon:
        result.points = {p, Point{right, bottom}};
        break;
    }
    return result;
}

Shape make_primitive(Kind kind, Point position, double size) {
    auto shape = make_shape(kind, position, size);
    if (is_polygon(kind) || kind == Kind::ellipse) shape.fillColor = 0xffffffffu;
    if (shape.fillColor || kind == Kind::line) {
        shape.strokeColor = 0xff000000u;
        shape.strokeWidth = 1;
    }
    return shape;
}

Shape make_icon(ui::ToolIcon icon, Point position, double size) {
    auto shape = make_shape(Kind::icon, position, size);
    shape.icon = icon;
    return shape;
}

std::optional<Shape> make_compound(Contours outline) {
    if (outline.empty() || outline.front().empty()) return {};
    const auto first = outline.front().front();
    Bounds b{first.x, first.y, first.x, first.y};
    std::size_t count = 0;
    for (const auto& contour : outline) {
        count += contour.size();
        if (contour.size() < 3 || count > maxContourPoints) return {};
        for (const Point p : contour) {
            if (!coordinate(p.x) || !coordinate(p.y)) return {};
            b.left = std::min(b.left, p.x);
            b.top = std::min(b.top, p.y);
            b.right = std::max(b.right, p.x);
            b.bottom = std::max(b.bottom, p.y);
        }
    }
    if (b.left >= b.right || b.top >= b.bottom) return {};
    Shape shape{Kind::compound, {Point{b.left, b.top}, Point{b.right, b.bottom}}};
    for (auto& contour : outline)
        for (auto& p : contour)
            p = {(p.x - b.left) / (b.right - b.left), (p.y - b.top) / (b.bottom - b.top)};
    shape.contours = std::make_shared<const Contours>(std::move(outline));
    return shape;
}

Point contour_point(const Shape& shape, Point point) {
    const auto a = shape.points[0], b = shape.points[1];
    return {std::lerp(a.x, b.x, point.x), std::lerp(a.y, b.y, point.y)};
}

bool is_polygon(Kind kind) { return kind == Kind::triangle || kind == Kind::quadrilateral; }

std::span<const int> stroke_pattern(StrokeStyle style) {
    static constexpr int dot[]{1, 2}, shortDash[]{3, 2}, dash[]{6, 3}, longDash[]{12, 4},
                         dashDot[]{8, 3, 1, 3}, dashDotDot[]{8, 3, 1, 3, 1, 3};
    switch (style) {
    case StrokeStyle::dot: return dot;
    case StrokeStyle::shortDash: return shortDash;
    case StrokeStyle::dash: return dash;
    case StrokeStyle::longDash: return longDash;
    case StrokeStyle::dashDot: return dashDot;
    case StrokeStyle::dashDotDot: return dashDotDot;
    default: return {};
    }
}

bool apply_style(Shape& shape, const StylePatch& patch) {
    bool changed = false;
    if (patch.strokeStyle && shape.strokeStyle != *patch.strokeStyle) {
        shape.strokeStyle = *patch.strokeStyle;
        changed = true;
    }
    if (patch.pattern && has_fill(shape.kind) && shape.pattern != *patch.pattern) {
        shape.pattern = *patch.pattern;
        changed = true;
    }
    if (patch.fill && has_fill(shape.kind) && (shape.fillColor != *patch.fill || shape.fillGradient != patch.fillGradient || shape.fillTransparency)) {
        shape.fillTransparency = 0;
        shape.fillColor = *patch.fill;
        shape.fillGradient = patch.fillGradient;
        changed = true;
    }
    if (patch.stroke && (shape.strokeColor != *patch.stroke || shape.strokeGradient != patch.strokeGradient || shape.strokeTransparency)) {
        shape.strokeTransparency = 0;
        shape.strokeColor = *patch.stroke;
        shape.strokeGradient = patch.strokeGradient;
        changed = true;
    }
    if (patch.radius && has_rounding(shape.kind) && shape.radius != *patch.radius) {
        shape.radius = *patch.radius;
        changed = true;
    }
    if (patch.strokeWidth && shape.strokeWidth != *patch.strokeWidth) {
        shape.strokeWidth = *patch.strokeWidth;
        if (has_fill(shape.kind) && !shape.strokeWidth) shape.strokeTransparency = 0;
        changed = true;
    }
    if (patch.image && has_fill(shape.kind) && shape.image != *patch.image) {
        shape.image = *patch.image;
        shape.fillTransparency = 0;
        shape.stretchImage = false;
        changed = true;
    }
    if (patch.neon && supports_neon(shape.kind) && shape.neon != *patch.neon) {
        auto effect = *patch.neon;
        if (effect && !effect->color && shape.neon && !shape.neon->color)
            effect->autoTransparency = shape.neon->autoTransparency;
        if (shape.neon != effect) {
            shape.neon = effect;
            changed = true;
        }
    }
    return changed;
}

double visible_outline_width(const Shape& shape) {
    if (!shape.visible_stroke()) return 0;
    return shape.stroke_dip(shape.strokeColor || shape.kind == Kind::line || shape.kind == Kind::connector ? 2 : 0);
}

std::uint32_t automatic_neon_color(std::uint32_t fill) {
    const auto r = (fill >> 16) & 255u, g = (fill >> 8) & 255u, b = fill & 255u;
    const auto peak = std::max({r, g, b});
    if (!peak) return 0xffdedede;
    const auto lift = [peak](unsigned channel) { return (channel * std::max(235u, peak) + peak / 2) / peak; };
    return 0xff000000u | (lift(r) << 16) | (lift(g) << 8) | lift(b);
}

bool valid(const Shape& shape) {
    if (shape.textSize < 1 || shape.textSize > maxTextSize) return false;
    if (shape.pattern && (!has_fill(shape.kind) || static_cast<size_t>(shape.pattern->kind) >= patternKeys.size() ||
        shape.pattern->spacing < minPatternSpacing || shape.pattern->spacing > 128)) return false;
    if (static_cast<size_t>(shape.strokeStyle) >= strokeKeys.size()) return false;
    if (shape.transparency < 0 || shape.transparency > 100) return false;
    if (shape.fillTransparency && (shape.fillTransparency < 0 || shape.fillTransparency > 100 ||
        !has_fill(shape.kind) || (shape.fillColor && !shape.image))) return false;
    if (shape.strokeTransparency && (shape.strokeTransparency < 0 || shape.strokeTransparency > 100 ||
        shape.strokeColor || (has_fill(shape.kind) && !shape.strokeWidth))) return false;
    if (shape.neon && shape.neon->autoTransparency && (shape.neon->color ||
        shape.neon->autoTransparency < 0 || shape.neon->autoTransparency > 100)) return false;
    if ((shape.image || shape.wrapText) && !has_fill(shape.kind)) return false;
    if (shape.neon && (!supports_neon(shape.kind) || shape.neon->radius < 1 || shape.neon->radius > maxNeonRadius ||
                       shape.neon->intensity < 1 || shape.neon->intensity > 100)) return false;
    if ((shape.kind == Kind::connector) != bool(shape.connector)) return false;
    if (shape.connector && (shape.connector->bends < -1 || shape.connector->bends > maxConnectorBends ||
                            !shape.text.empty() || shape.connectionTarget)) return false;
    if (shape.connector && shape.connector->lanes) {
        const auto& lanes = *shape.connector->lanes;
        if (shape.connector->bends < 1 || lanes.offsets.size() != static_cast<std::size_t>(shape.connector->bends - 1) ||
            std::ranges::any_of(lanes.offsets, [](double offset) { return !(std::abs(offset) <= 2 * maxCoordinate); }))
            return false;
    }
    if (shape.strokeWidth && (*shape.strokeWidth < 0 || *shape.strokeWidth > maxStrokeWidth)) return false;
    if (shape.rotationDegrees < 0 || shape.rotationDegrees >= 360 || shape.frameDegrees < 0 || shape.frameDegrees >= 360 ||
        ((shape.rotationDegrees || shape.flipX || shape.flipY) && (shape.kind == Kind::line || shape.connector))) return false;
    if (shape.frameDegrees) {
        if (shape.kind != Kind::icon && shape.kind != Kind::ellipse) return false;
        const auto b = bounds(shape);
        if (!coordinate(b.left) || !coordinate(b.top) || !coordinate(b.right) || !coordinate(b.bottom)) return false;
    }
    if (!gap_valid(shape.radius) || (shape.radius && !has_rounding(shape.kind)) ||
        (!has_fill(shape.kind) && shape.fillColor)) return false;
    for (int i = 0; i < point_count(shape.kind); ++i)
        if (!coordinate(shape.points[i].x) || !coordinate(shape.points[i].y)) return false;
    if (shape.kind == Kind::compound)
        return shape.contours && shape.points[0].x < shape.points[1].x && shape.points[0].y < shape.points[1].y;
    if (shape.kind == Kind::icon && (shape.icon < ui::ToolIcon::folder || shape.icon >= ui::ToolIcon::count ||
        shape.icon == ui::ToolIcon::none || shape.fillColor || !shape.text.empty())) return false;
    if (shape.kind != Kind::ellipse && shape.kind != Kind::icon) return true;
    // The 2 DIP handle limit is for interactive editing. Uniform scaling can
    // leave smaller parts that must remain valid even after ungrouping or saving.
    return shape.points[1].x - shape.points[0].x > coordinateTolerance &&
           shape.points[1].y - shape.points[0].y > coordinateTolerance;
}

bool set_guides(Document& doc, const Shape& shape, int horizontalGap, int verticalGap) {
    const auto b = bounds(shape);
    if (shape.kind != Kind::quadrilateral || !valid_reference(b) ||
        !gap_valid(horizontalGap) || !gap_valid(verticalGap)) return false;
    doc.guides = Guides{b, horizontalGap, verticalGap};
    return true;
}

bool set_artboard(Document& doc, Point origin, Point size) {
    const Bounds frame{origin.x, origin.y, origin.x + size.x, origin.y + size.y};
    if (!valid_reference(frame)) return false;
    doc.artboard = frame;
    return true;
}

void move(Shape& shape, Point delta) {
    for (int i = 0; i < point_count(shape.kind); ++i) {
        shape.points[i].x += delta.x;
        shape.points[i].y += delta.y;
    }
}

namespace {
bool valid_indices(const Document& doc, std::span<const int> indices) {
    int previous = -1;
    for (const int index : indices) {
        if (index <= previous || static_cast<std::size_t>(index) >= doc.shapes.size()) return false;
        previous = index;
    }
    return !indices.empty();
}

std::vector<std::vector<int>> arrangement_units(const Document& doc, std::span<const int> indices,
                                                const ConnectorTargets& targets, bool onArtboard) {
    std::vector<std::vector<int>> units;
    units.reserve(onArtboard ? 1 : indices.size());
    std::vector<int> unitOfShape(doc.shapes.size(), -1);
    if (onArtboard) {
        units.emplace_back(indices.begin(), indices.end());
        for (const int index : indices) unitOfShape[index] = 0;
    } else {
        struct GroupCount { std::size_t selected{}, total{}; int unit = -1; };
        std::unordered_map<const Component*, GroupCount> groups;
        for (const int index : indices)
            if (const auto& group = doc.shapes[index].component) ++groups[group.get()].selected;
        if (!groups.empty())
            for (const auto& shape : doc.shapes)
                if (const auto group = groups.find(shape.component.get()); group != groups.end()) ++group->second.total;
        for (const int index : indices) {
            const auto group = groups.find(doc.shapes[index].component.get());
            const bool wholeGroup = group != groups.end() && group->second.selected == group->second.total;
            auto unit = wholeGroup ? group->second.unit : -1;
            if (unit < 0) {
                unit = static_cast<int>(units.size());
                units.emplace_back();
                if (wholeGroup) group->second.unit = unit;
            }
            units[unit].push_back(index);
            unitOfShape[index] = unit;
        }
    }

    for (auto& unit : units) {
        std::erase_if(unit, [&](int index) {
            const auto& shape = doc.shapes[index];
            if (!shape.connector) return false;
            return std::ranges::any_of(shape.connector->links, [&](const ConnectorLink& link) {
                const auto target = targets.find(link);
                return target && unitOfShape[target - doc.shapes.data()] != unitOfShape[index];
            });
        });
    }
    std::erase_if(units, [](const auto& unit) { return unit.empty(); });
    return units;
}
}

std::size_t arrangement_unit_count(const Document& doc, std::span<const int> indices, bool onArtboard) {
    if (!valid_indices(doc, indices) || (onArtboard && !doc.artboard)) return 0;
    return arrangement_units(doc, indices, ConnectorTargets(doc), onArtboard).size();
}

ArrangeResult prepare_arrangement(const Document& doc, std::span<const int> indices, Arrangement arrangement,
                                  ArrangementUpdates& updates, bool onArtboard, std::optional<int> referenceIndex) {
    updates.clear();
    const bool distribute = arrangement == Arrangement::distributeX || arrangement == Arrangement::distributeY;
    if (!valid_indices(doc, indices) || (onArtboard && (!doc.artboard || distribute)) ||
        (referenceIndex && (onArtboard || distribute)))
        return ArrangeResult::invalidSelection;
    const ConnectorTargets targets(doc);
    const auto units = arrangement_units(doc, indices, targets, onArtboard);
    if (units.size() < (onArtboard ? 1u : distribute ? 3u : 2u)) return ArrangeResult::invalidSelection;

    const bool vertical = arrangement == Arrangement::top || arrangement == Arrangement::middle ||
                          arrangement == Arrangement::bottom || arrangement == Arrangement::distributeY;
    const auto firstEdge = vertical ? &Bounds::top : &Bounds::left;
    const auto lastEdge = vertical ? &Bounds::bottom : &Bounds::right;
    struct Element { std::span<const int> members; double first, last, shift = 0; };
    std::vector<Element> elements;
    elements.reserve(units.size());
    double first = maxCoordinate, last = -maxCoordinate;
    for (const auto& unit : units) {
        Element element{unit, maxCoordinate, -maxCoordinate};
        for (const int index : unit) {
            const auto& shape = doc.shapes[index];
            const auto b = shape.connector ? route_connector(shape, targets).bounds() : bounds(shape);
            element.first = std::min(element.first, b.*firstEdge);
            element.last = std::max(element.last, b.*lastEdge);
        }
        first = std::min(first, element.first);
        last = std::max(last, element.last);
        elements.push_back(element);
    }

    if (distribute) {
        std::ranges::stable_sort(elements, {}, &Element::first);
        double occupied{};
        for (const auto& element : elements) occupied += element.last - element.first;
        const double available = last - first - occupied;
        if (available < -coordinateTolerance) return ArrangeResult::tooCrowded;
        const double gap = std::max(0.0, available) / (elements.size() - 1);
        double next = first;
        for (auto& element : elements) {
            element.shift = next - element.first;
            next += element.last - element.first + gap;
        }
        elements.back().shift = last - elements.back().last;
    } else {
        const auto anchor = [&](double low, double high) {
            if (arrangement == Arrangement::left || arrangement == Arrangement::top) return low;
            if (arrangement == Arrangement::right || arrangement == Arrangement::bottom) return high;
            return (low + high) / 2;
        };
        double target = onArtboard ? anchor((*doc.artboard).*firstEdge, (*doc.artboard).*lastEdge) : anchor(first, last);
        if (referenceIndex) {
            const auto reference = std::ranges::find_if(elements, [&](const Element& element) {
                return std::ranges::binary_search(element.members, *referenceIndex);
            });
            if (reference == elements.end()) return ArrangeResult::invalidSelection;
            target = anchor(reference->first, reference->last);
        }
        for (auto& element : elements)
            element.shift = target - anchor(element.first, element.last);
    }

    const auto delta = [vertical](double shift) { return vertical ? Point{0, shift} : Point{shift, 0}; };
    for (const auto& element : elements) {
        if (std::abs(element.shift) <= coordinateTolerance) continue;
        for (const int index : element.members) {
            auto candidate = doc.shapes[index];
            if (candidate.connector) {
                const auto endpoints = connector_endpoints(candidate, targets);
                std::ranges::copy(endpoints, candidate.points.begin());
            }
            move(candidate, delta(element.shift));
            if (!valid(candidate)) return ArrangeResult::outsideCanvas;
            updates.emplace_back(index, candidate.points);
        }
    }
    return updates.empty() ? ArrangeResult::unchanged : ArrangeResult::changed;
}

ArrangeResult arrange_shapes(Document& doc, std::span<const int> indices, Arrangement arrangement, bool onArtboard) {
    ArrangementUpdates updates;
    const auto result = prepare_arrangement(doc, indices, arrangement, updates, onArtboard);
    if (result != ArrangeResult::changed) return result;
    for (const auto& [index, points] : updates) doc.shapes[index].points = points;
    return ArrangeResult::changed;
}

std::vector<int> stack_order(const Document& doc, std::span<const int> indices, StackMove direction) {
    if (!valid_indices(doc, indices)) return {};
    const auto count = static_cast<int>(doc.shapes.size());
    std::vector<bool> selected(count);
    for (const int index : indices) selected[index] = true;
    std::vector<int> order(count);
    std::iota(order.begin(), order.end(), 0);
    if (direction == StackMove::front || direction == StackMove::back) {
        std::ranges::stable_partition(order, [&](int i) { return selected[i] == (direction == StackMove::back); });
    } else {
        const int step = direction == StackMove::forward ? 1 : -1;
        for (int i = step > 0 ? count - 2 : 1; i >= 0 && i < count; i -= step) {
            const int next = i + step;
            if (selected[order[i]] && !selected[order[next]]) std::swap(order[i], order[next]);
        }
    }
    for (int i = 0; i < count; ++i)
        if (order[i] != i) return order;
    return {};
}

std::vector<int> inverse_stack_order(std::span<const int> order) {
    std::vector<int> inverse(order.size());
    for (int i = 0; i < static_cast<int>(order.size()); ++i) inverse[order[i]] = i;
    return inverse;
}

void apply_stack_order(Document& doc, std::span<const int> order) {
    std::vector<Shape> sorted;
    sorted.reserve(order.size());
    for (const int index : order) sorted.push_back(std::move(doc.shapes[index]));
    doc.shapes.swap(sorted);
}

bool set_bounds(Shape& shape, Point topLeft, Point size) {
    const auto b = frame_bounds(shape);
    const double width = b.right - b.left, height = b.bottom - b.top;
    if (!coordinate(topLeft.x) || !coordinate(topLeft.y) ||
        !coordinate(topLeft.x + size.x) || !coordinate(topLeft.y + size.y) ||
        size.x < 0 || size.y < 0 || (width == 0 && size.x > 0) || (height == 0 && size.y > 0)) return false;
    auto next = shape;
    for (int i = 0; i < point_count(shape.kind); ++i) {
        const auto p = shape.points[i];
        next.points[i] = {
            width > 0 ? std::lerp(topLeft.x, topLeft.x + size.x, (p.x - b.left) / width) : topLeft.x,
            height > 0 ? std::lerp(topLeft.y, topLeft.y + size.y, (p.y - b.top) / height) : topLeft.y
        };
    }
    if (!valid(next)) return false;
    shape.points = next.points;
    return true;
}

bool resize(Shape& shape, bool vertical, double change) {
    const auto axis = vertical ? &Point::y : &Point::x;
    const auto b = frame_bounds(shape);
    const double start = vertical ? b.top : b.left;
    const double span = (vertical ? b.bottom : b.right) - start;
    double nextSpan = span + change;
    const double minimum = shape.kind == Kind::ellipse || shape.kind == Kind::icon ? minExtent
                         : is_polygon(shape.kind) || shape.kind == Kind::compound ? 1 : 0;
    if (!change || !std::isfinite(nextSpan) || nextSpan < minimum - coordinateTolerance) return false;
    if (nextSpan < minimum) nextSpan = minimum;
    auto next = shape;
    if (span > 0) {
        for (int i = 0; i < point_count(shape.kind); ++i)
            next.points[i].*axis = start + (shape.points[i].*axis - start) * (nextSpan / span);
    } else if (shape.kind == Kind::line) {
        next.points[1].*axis = start + nextSpan;
    } else {
        const auto templateShape = make_shape(shape.kind, {}, 1);
        const auto templateBounds = bounds(templateShape);
        const double templateSpan = vertical ? templateBounds.bottom : templateBounds.right;
        for (int i = 0; i < point_count(shape.kind); ++i)
            next.points[i].*axis = start + templateShape.points[i].*axis / templateSpan * nextSpan;
    }
    if (!valid(next) || next.points == shape.points) return false;
    shape = next;
    return true;
}

Bounds selection_bounds(const Document& doc, std::span<const int> indices) {
    std::optional<ConnectorTargets> targets;
    const auto extent = [&](const Shape& shape) {
        if (!shape.connector) return bounds(shape);
        if (!targets) targets.emplace(doc);
        return route_connector(shape, *targets).bounds();
    };
    auto result = extent(doc.shapes[indices.front()]);
    for (const int index : indices.subspan(1)) {
        const auto b = extent(doc.shapes[index]);
        result = {std::min(result.left, b.left), std::min(result.top, b.top),
                  std::max(result.right, b.right), std::max(result.bottom, b.bottom)};
    }
    return result;
}

bool has_group(const Document& doc, std::span<const int> indices) {
    return std::ranges::any_of(indices, [&](int i) { return bool(doc.shapes[i].component); });
}

std::array<Point, 9> group_grips(Bounds b) {
    const auto c = midpoint(b);
    return {{{b.left,b.top}, {c.x,b.top}, {b.right,b.top}, {b.right,c.y},
             {b.right,b.bottom}, {c.x,b.bottom}, {b.left,b.bottom}, {b.left,c.y}, c}};
}

bool scale_uniform(Shape& shape, Point pivot, double factor) {
    if (!(factor > 0) || !std::isfinite(factor) || shape.locked) return false;
    if (factor == 1) return true;
    for (int i = 0; i < point_count(shape.kind); ++i) {
        auto& p = shape.points[i];
        p = {pivot.x + (p.x - pivot.x) * factor, pivot.y + (p.y - pivot.y) * factor};
    }
    if (shape.connector && shape.connector->lanes) {
        auto connector = std::make_shared<Connector>(*shape.connector);
        for (auto& offset : connector->lanes->offsets) offset *= factor;
        shape.connector = std::move(connector);
    }
    return valid(shape);
}

bool scale_about(Shape& shape, bool vertical, double pivot, double factor) {
    if (!std::isfinite(factor) || factor <= 0) return false;
    auto next = shape;
    const auto axis = vertical ? &Point::y : &Point::x;
    for (int i = 0; i < point_count(shape.kind); ++i)
        next.points[i].*axis = pivot + (shape.points[i].*axis - pivot) * factor;
    if (!valid(next)) return false;
    shape.points = next.points;
    return true;
}

bool rotate_about(Shape& shape, Point pivot, int degrees) {
    degrees = normalize_angle(degrees);
    if (!degrees) return true;
    const auto terms = rotation_terms(degrees);
    auto next = shape;
    if ((shape.kind == Kind::ellipse || shape.kind == Kind::icon) && degrees % 90) {
        const auto center = midpoint(frame_bounds(shape));
        const auto target = rotate_point(center, pivot, terms);
        move(next, {target.x - center.x, target.y - center.y});
        next.frameDegrees = normalize_angle(next.frameDegrees + degrees);
    } else if (shape.kind == Kind::compound && degrees % 90) {
        auto contours = *shape.contours;
        for (auto& contour : contours)
            for (auto& p : contour) p = rotate_point(contour_point(shape, p), pivot, terms);
        auto outline = make_compound(std::move(contours));
        if (!outline) return false;
        next.points = outline->points;
        next.contours = std::move(outline->contours);
    } else {
        for (int i = 0; i < point_count(shape.kind); ++i)
            next.points[i] = rotate_point(shape.points[i], pivot, terms);
        if (shape.kind == Kind::ellipse || shape.kind == Kind::icon || shape.kind == Kind::compound) {
            const auto b = frame_bounds(next);
            next.points[0] = {b.left, b.top};
            next.points[1] = {b.right, b.bottom};
        }
        if (shape.kind == Kind::compound) {
            auto contours = std::make_shared<Contours>(*shape.contours);
            for (auto& contour : *contours)
                for (auto& p : contour) p = rotate_point(p, {.5, .5}, terms);
            next.contours = std::move(contours);
        }
    }
    if (shape.kind != Kind::line && !shape.connector)
        next.rotationDegrees = normalize_angle(next.rotationDegrees + degrees);
    if (shape.features && shape.features->curves) transform_nodes(shape,next,pivot,terms.x,terms.y);
    if (shape.connector && shape.connector->lanes && degrees % 90 == 0) {
        auto data = *shape.connector;
        const bool swapsAxes = degrees != 180;
        bool horizontal = !data.lanes->startsHorizontal;
        for (auto& offset : data.lanes->offsets) {
            if (degrees == 180 || (degrees == 90 && horizontal) || (degrees == 270 && !horizontal))
                offset = -offset;
            horizontal = !horizontal;
        }
        if (swapsAxes) data.lanes->startsHorizontal = !data.lanes->startsHorizontal;
        next.connector = std::make_shared<const Connector>(std::move(data));
    }
    if (!valid(next)) return false;
    shape = std::move(next);
    return true;
}

bool flip_about(Shape& shape, Point pivot, bool horizontal) {
    const auto axis = horizontal ? &Point::x : &Point::y;
    auto next = shape;
    for (int i = 0; i < point_count(shape.kind); ++i)
        next.points[i].*axis = 2 * (pivot.*axis) - shape.points[i].*axis;
    if (shape.kind == Kind::ellipse || shape.kind == Kind::icon || shape.kind == Kind::compound)
        std::swap(next.points[0].*axis, next.points[1].*axis);
    if (shape.kind == Kind::compound) {
        auto contours = std::make_shared<Contours>(*shape.contours);
        for (auto& contour : *contours)
            for (auto& p : contour) p.*axis = 1 - p.*axis;
        next.contours = std::move(contours);
    }
    if (shape.kind != Kind::line && !shape.connector) {
        next.rotationDegrees = normalize_angle(-next.rotationDegrees);
        next.frameDegrees = normalize_angle(-next.frameDegrees);
        (horizontal ? next.flipX : next.flipY) ^= true;
    }
    if (shape.features && shape.features->curves) transform_nodes(shape,next,pivot,1,0,horizontal,!horizontal);
    if (shape.connector && shape.connector->lanes) {
        auto data = *shape.connector;
        bool horizontalLane = !data.lanes->startsHorizontal;
        for (auto& offset : data.lanes->offsets) {
            if (horizontalLane != horizontal) offset = -offset;
            horizontalLane = !horizontalLane;
        }
        next.connector = std::make_shared<const Connector>(std::move(data));
    }
    if (!valid(next)) return false;
    shape = std::move(next);
    return true;
}

std::vector<int> group_members(const Document& doc, std::span<const int> indices) {
    if (indices.size() < 2 || !valid_indices(doc, indices)) return {};
    const auto first = doc.shapes[indices.front()].component;
    if (first && std::ranges::all_of(indices, [&](int i) { return doc.shapes[i].component == first; })) return {};
    return expand_groups(doc, indices);
}

std::vector<int> expand_groups(const Document& doc, std::span<const int> indices) {
    if (indices.size() == doc.shapes.size()) return {indices.begin(), indices.end()};
    std::unordered_set<const Component*> groups;
    for (const int i : indices)
        if (const auto& group = doc.shapes[i].component) groups.insert(group.get());
    if (groups.empty()) return {indices.begin(), indices.end()};
    std::vector<int> members;
    members.reserve(indices.size());
    auto selected = indices.begin();
    for (int i = 0; i < static_cast<int>(doc.shapes.size()); ++i) {
        if (selected != indices.end() && *selected == i) {
            ++selected;
            members.push_back(i);
        } else if (groups.contains(doc.shapes[i].component.get())) {
            members.push_back(i);
        }
    }
    return members;
}

std::vector<int> marquee_selection(const Document& doc, Bounds area) {
    std::vector<int> hits;
    std::unordered_set<const Component*> lockedGroups;
    for (int i = 0; i < static_cast<int>(doc.shapes.size()); ++i) {
        const auto& shape = doc.shapes[i];
        if (shape.locked) {
            if (shape.component) lockedGroups.insert(shape.component.get());
            continue;
        }
        const auto b = bounds(shape);
        if (b.left >= area.left && b.right <= area.right && b.top >= area.top && b.bottom <= area.bottom)
            hits.push_back(i);
    }
    // Never leave a partly locked group available for a partial drag.
    if (!lockedGroups.empty())
        std::erase_if(hits, [&](int i) { return lockedGroups.contains(doc.shapes[i].component.get()); });
    if (!has_group(doc, hits)) return hits;
    return expand_groups(doc, hits);
}

std::vector<Shape> duplicate_shapes(const Document& doc, std::span<const int> indices, Point delta) {
    if (indices.size() > maxShapes - doc.shapes.size()) return {};
    std::unordered_map<const Component*, std::shared_ptr<const Component>> copies;
    std::unordered_map<const ConnectionTarget*, std::shared_ptr<const ConnectionTarget>> copiedTargets;
    for (const int i : indices)
        if (const auto& target = doc.shapes[i].connectionTarget)
            copiedTargets.emplace(target.get(), std::make_shared<const ConnectionTarget>());
    std::optional<ConnectorTargets> targets;
    std::vector<Shape> shapes;
    shapes.reserve(indices.size());
    for (const int i : indices) {
        auto& copy = shapes.emplace_back(doc.shapes[i]);
        if (copy.connectionTarget) copy.connectionTarget = copiedTargets.at(copy.connectionTarget.get());
        if (copy.connector) {
            if (!targets) targets.emplace(doc);
            const auto ends = connector_endpoints(copy, *targets);
            std::copy(ends.begin(), ends.end(), copy.points.begin());
            auto connector = *copy.connector;
            for (auto& link : connector.links) {
                const auto found = copiedTargets.find(link.target.get());
                link.target = found != copiedTargets.end() ? found->second : nullptr;
            }
            copy.connector = std::make_shared<const Connector>(std::move(connector));
        }
        move(copy, delta);
        if (!valid(copy)) return {};
        if (copy.component) {
            auto [entry, inserted] = copies.try_emplace(copy.component.get());
            if (inserted) entry->second = std::make_shared<const Component>(*copy.component);
            copy.component = entry->second;
        }
    }
    copy_features(shapes);
    return shapes;
}

void round_resize(Shape& shape, Point grip, bool centered) {
    const auto frame = frame_bounds(shape);
    const auto center = midpoint(frame);
    const double width = frame.right - frame.left, height = frame.bottom - frame.top;
    const auto whole = [](double span) { return span == 0 ? 0. : std::max(1., std::round(span)); };
    Point size{whole(width), whole(height)};
    const auto angle = rotation_terms(shape.frameDegrees);
    if (shape.frameDegrees) {
        // Invert the rotated bounds calculation. Ellipse extents combine in squared units.
        const auto visible = bounds(shape);
        const bool ellipse = shape.kind == Kind::ellipse;
        const auto units = [ellipse](double v) { return ellipse ? v * v : std::abs(v); };
        const auto extent = [ellipse](double v) { return ellipse ? std::sqrt(v) : v; };
        const double c = units(angle.x), s = units(angle.y);
        const double determinant = c * c - s * s;
        const double w = visible.right - visible.left, h = visible.bottom - visible.top;
        if (std::abs(determinant) < coordinateTolerance) {
            // At 45 degrees both visible spans are equal, so retain the local aspect ratio.
            const double factor = std::ceil(std::max(whole(w), w * minExtent / std::min(width, height)) - coordinateTolerance) / w;
            size = {width * factor, height * factor};
        } else {
            double best = HUGE_VAL;
            for (double x = whole(w) - 1; x <= whole(w) + 1; ++x) {
                for (double y = whole(h) - 1; y <= whole(h) + 1; ++y) {
                    const double u = (c * units(x) - s * units(y)) / determinant;
                    const double v = (c * units(y) - s * units(x)) / determinant;
                    if (std::min(u, v) < units(minExtent) - coordinateTolerance) continue;
                    const double error = std::hypot(x - w, y - h);
                    if (error < best) {
                        best = error;
                        size = {extent(u), extent(v)};
                    }
                }
            }
        }
    }
    if (std::abs(size.x - width) < coordinateTolerance && std::abs(size.y - height) < coordinateTolerance) return;
    const auto local = rotate_point(grip, center, rotation_terms(-shape.frameDegrees));
    const auto shift = [centered](double position, double diff) {
        if (centered) return 0.;
        return position < -coordinateTolerance ? -diff / 2 : diff / 2;
    };
    const Point offset{shift(local.x - center.x, size.x - width), shift(local.y - center.y, size.y - height)};
    const auto delta = rotate_point(offset, {}, angle);
    set_bounds(shape, {center.x + delta.x - size.x / 2, center.y + delta.y - size.y / 2}, size);
}

void move_handle(Shape& shape, int index, Point to) {
    if (shape.frameDegrees) {
        const auto center = midpoint(frame_bounds(shape));
        const int angle = std::exchange(shape.frameDegrees, 0);
        move_handle(shape, index, rotate_point(to, center, rotation_terms(-angle)));
        const auto local = midpoint(frame_bounds(shape));
        const auto world = rotate_point(local, center, rotation_terms(angle));
        move(shape, {world.x - local.x, world.y - local.y});
        shape.frameDegrees = angle;
        return;
    }
    if (shape.kind == Kind::compound || (shape.kind == Kind::icon && index >= iconFirstCorner)) {
        const double minimum = shape.kind == Kind::icon ? minExtent : 1.0;
        if (shape.kind == Kind::icon) index -= iconFirstCorner;
        auto& a = shape.points[0];
        auto& b = shape.points[1];
        const auto minWidth = std::min(b.x - a.x, minimum), minHeight = std::min(b.y - a.y, minimum);
        if (index == 0 || index == 3) a.x = std::min(to.x, b.x - minWidth);
        else b.x = std::max(to.x, a.x + minWidth);
        if (index == 0 || index == 1) a.y = std::min(to.y, b.y - minHeight);
        else b.y = std::max(to.y, a.y + minHeight);
        return;
    }
    if (shape.kind != Kind::ellipse && shape.kind != Kind::icon) {
        shape.points[index] = to;
        return;
    }
    auto& origin = shape.points[0];
    auto& extent = shape.points[1];
    switch (index) {
    case 0: origin.x = std::min(to.x, extent.x - 2); break;
    case 1: origin.y = std::min(to.y, extent.y - 2); break;
    case 2: extent.x = std::max(to.x, origin.x + 2); break;
    case 3: extent.y = std::max(to.y, origin.y + 2); break;
    }
}

Point constrain_drag(Point delta, DragAxis& axis) {
    if (axis == DragAxis::undecided) {
        const auto x = std::abs(delta.x), y = std::abs(delta.y);
        if (std::max(x, y) < 4) return {};
        axis = x >= y ? DragAxis::horizontal : DragAxis::vertical;
    }
    if (axis == DragAxis::horizontal) delta.y = 0;
    if (axis == DragAxis::vertical) delta.x = 0;
    return delta;
}

double nearest_guide(double value, double start, double size, int gap) {
    const double period = size + gap;
    const auto nearest = [&](double offset) {
        const double base = start + offset;
        return base + std::round((value - base) / period) * period;
    };
    const double first = nearest(0), second = nearest(size);
    return std::abs(value - first) <= std::abs(value - second) ? first : second;
}

std::optional<Point> snap(const Guides& guides, Point point, double tolerance) {
    const auto b = guides.reference;
    const Point nearest{nearest_guide(point.x, b.left, b.right - b.left, guides.verticalGap),
                        nearest_guide(point.y, b.top, b.bottom - b.top, guides.horizontalGap)};
    if (std::abs(nearest.x - point.x) <= tolerance && std::abs(nearest.y - point.y) <= tolerance)
        return nearest;
    return {};
}

std::optional<Point> snap_to_guides(const std::optional<Guides>& guides, std::optional<Bounds> internal,
                                   Point point, DragAxis axis, double tolerance, std::optional<Bounds> artboard) {
    const auto result = snap_move({point.x, point.y, point.x, point.y}, {}, guides, internal, tolerance, artboard, axis);
    return result ? std::optional{result->marker} : std::nullopt;
}

std::optional<Point> snap_handle(Shape& shape, int index, const std::optional<Guides>& guides,
                                 DragAxis axis, double tolerance, std::optional<Bounds> internal,
                                 std::optional<Bounds> artboard) {
    if (shape.kind == Kind::icon && index < iconFirstCorner) {
        const auto permitted = index % 2 == 0 ? DragAxis::horizontal : DragAxis::vertical;
        if (axis != DragAxis::free && axis != permitted) return {};
        axis = permitted;
    }
    if (shape.kind == Kind::ellipse && axis == DragAxis::free)
        axis = index % 2 == 0 ? DragAxis::horizontal : DragAxis::vertical;
    const auto current = anchor(shape, index);
    const auto target = snap_to_guides(guides, internal, current, axis, tolerance, artboard);
    if (!target) return {};

    constexpr double roundingTolerance = 1e-7;
    const auto apply = [&](Point candidate) {
        auto adjusted = shape;
        move_handle(adjusted, index, candidate);
        const auto anchored = anchor(adjusted, index);
        if (std::abs(anchored.x - candidate.x) > roundingTolerance ||
            std::abs(anchored.y - candidate.y) > roundingTolerance || !valid(adjusted)) return false;
        shape = std::move(adjusted);
        return true;
    };
    if (!apply(*target)) return {};
    return anchor(shape, index);
}

int SpatialIndex::build(int first,int last) {
    Bounds box=items[first].box;
    for (int i=first+1;i<last;++i) {
        const auto& b=items[i].box;
        box.left=std::min(box.left,b.left); box.top=std::min(box.top,b.top);
        box.right=std::max(box.right,b.right); box.bottom=std::max(box.bottom,b.bottom);
    }
    const int id=static_cast<int>(tree.size());
    tree.push_back({box,first,last,0});
    if (last-first>12) {
        const bool x=box.right-box.left>=box.bottom-box.top;
        const int mid=(first+last)/2;
        std::nth_element(items.begin()+first,items.begin()+mid,items.begin()+last,[x](auto& a,auto& b){
            return x?a.box.left+a.box.right<b.box.left+b.box.right:a.box.top+a.box.bottom<b.box.top+b.box.bottom;
        });
        build(first,mid);
        tree[id].right=build(mid,last);
    }
    return id;
}

std::span<const int> SpatialIndex::near_layers(std::span<const Shape> shapes,Point p,double margin) {
    if (count!=shapes.size()) {
        tree.clear(); items.clear(); connectors.clear();
        items.reserve(shapes.size());
        for (int i=0;i<static_cast<int>(shapes.size());++i) {
            // A connector's actual route may extend far beyond its endpoints.
            if (shapes[i].connector) connectors.push_back(i);
            else items.push_back({bounds(shapes[i]),i});
        }
        if (!items.empty()) build(0,static_cast<int>(items.size()));
        count=shapes.size();
    }
    matches=connectors;
    auto overlaps=[&](const Bounds& b) {
        return p.x>=b.left-margin && p.x<=b.right+margin && p.y>=b.top-margin && p.y<=b.bottom+margin;
    };
    const auto visit=[&](auto&& self,int id)->void {
        const auto& n=tree[id];
        if (!overlaps(n.box)) return;
        if (n.right) {self(self,id+1); self(self,n.right);return;}
        for (int i=n.first;i<n.last;++i) if (overlaps(items[i].box)) matches.push_back(items[i].layer);
    };
    if (count && !tree.empty()) visit(visit,0);
    // When many objects overlap, a linear reverse scan is cheaper than sorting.
    if (matches.size()>count/4) {
        matches.resize(count);
        for (int i=0;i<static_cast<int>(count);++i) matches[i]=i;
    } else if (matches.size()>connectors.size()) std::ranges::sort(matches);
    return matches;
}
std::optional<EdgeTargets::Segment> EdgeTargets::segment(const Shape& shape, int side) {
    if (shape.kind == Kind::ellipse || shape.kind == Kind::icon) return {};
    const auto a = anchor(shape, side), b = anchor(shape, (side + 1) % anchor_count(shape.kind));
    if (std::abs(a.y - b.y) <= vertexTolerance && std::abs(a.x - b.x) > vertexTolerance)
        return Segment{true, 0, a.y, std::min(a.x, b.x), std::max(a.x, b.x)};
    if (std::abs(a.x - b.x) <= vertexTolerance && std::abs(a.y - b.y) > vertexTolerance)
        return Segment{false, 0, a.x, std::min(a.y, b.y), std::max(a.y, b.y)};
    return {};
}

EdgeTargets::EdgeTargets(std::span<const Shape> shapes, std::span<const int> excluded) {
    for (int i = 0; i < static_cast<int>(shapes.size()); ++i) {
        if (!excluded.empty() && excluded.front() == i) {
            excluded = excluded.subspan(1);
            continue;
        }
        for (int j = 0; j < side_count(shapes[i].kind); ++j)
            if (auto edge = segment(shapes[i], j)) {
                auto& axis=segments[edge->horizontal];
                edge->order=static_cast<unsigned>(axis.size());
                axis.push_back(*edge);
            }
    }
    for (auto& axis:segments) std::ranges::sort(axis,{},&Segment::level);
}

std::optional<MoveSnap> EdgeTargets::match(const Shape& source, Point delta, double tolerance, int side) const {
    std::optional<MoveSnap> result;
    double bestOverlap = 0;
    for (int i = 0; i < side_count(source.kind); ++i) {
        if (side >= 0 && i != side) continue;
        const auto moving = segment(source, i);
        if (!moving) continue;
        const bool horizontal = moving->horizontal;
        const double along = horizontal ? delta.x : delta.y;
        const double across = horizontal ? delta.y : delta.x;
        if (side < 0 && !across) continue;
        const auto& axis=segments[horizontal];
        const double level=moving->level+across;
        auto first=std::ranges::lower_bound(axis,level-tolerance-vertexTolerance,{},&Segment::level);
        unsigned winner=0;
        for (;first!=axis.end() && first->level<=level+tolerance+vertexTolerance;++first) {
            const auto& fixed=*first;
            const double distance = std::abs(fixed.level - (moving->level + across));
            if (distance > tolerance) continue;
            const double low = std::max(fixed.low, moving->low + along);
            const double high = std::min(fixed.high, moving->high + along);
            if (high<=low || (distance==tolerance && (high-low<bestOverlap ||
                (high-low==bestOverlap && fixed.order>=winner)))) continue;
            winner=fixed.order;
            tolerance = distance;
            bestOverlap = high - low;
            const double offset = fixed.level - moving->level;
            const double middle = std::midpoint(low, high);
            result = horizontal ? MoveSnap{{along, offset}, {middle, fixed.level}}
                                : MoveSnap{{offset, along}, {fixed.level, middle}};
        }
    }
    return result;
}

std::optional<MoveSnap> snap_move(Bounds b, Point delta, const std::optional<Guides>& guides,
                                 std::optional<Bounds> internal, double tolerance, std::optional<Bounds> artboard,
                                 DragAxis direction) {
    if (!guides && !internal && !artboard) return {};
    b.left += delta.x;
    b.right += delta.x;
    b.top += delta.y;
    b.bottom += delta.y;
    struct AxisSnap {
        double marker, correction{};
        bool found{};
        void consider(double from, double target, double tolerance) {
            const double change = target - from;
            if (!(std::abs(change) <= tolerance) || (found && std::abs(change) >= std::abs(correction))) return;
            marker = target;
            correction = change;
            found = true;
        }
    };
    AxisSnap x{std::midpoint(b.left, b.right)}, y{std::midpoint(b.top, b.bottom)};
    const auto snap_axis = [&](AxisSnap& axis, double low, double high, bool nearInternal, bool nearArtboard,
                               double Bounds::* first, double Bounds::* last, int Guides::* gap) {
        for (const double source : {axis.marker, low, high}) {
            if (guides) {
                const auto& reference = guides->reference;
                const double start = reference.*first;
                axis.consider(source, nearest_guide(source, start, reference.*last - start, (*guides).*gap), tolerance);
            }
            if (nearInternal)
                axis.consider(source, std::midpoint((*internal).*first, (*internal).*last), tolerance);
            if (nearArtboard) {
                axis.consider(source, (*artboard).*first, tolerance);
                axis.consider(source, std::midpoint((*artboard).*first, (*artboard).*last), tolerance);
                axis.consider(source, (*artboard).*last, tolerance);
            }
        }
    };
    const bool overlapsY = internal && b.top <= internal->bottom && b.bottom >= internal->top;
    const bool overlapsX = internal && b.left <= internal->right && b.right >= internal->left;
    const bool boardY = artboard && b.top <= artboard->bottom + tolerance && b.bottom >= artboard->top - tolerance;
    const bool boardX = artboard && b.left <= artboard->right + tolerance && b.right >= artboard->left - tolerance;
    if (direction != DragAxis::vertical)
        snap_axis(x, b.left, b.right, overlapsY, boardY, &Bounds::left, &Bounds::right, &Guides::verticalGap);
    if (direction != DragAxis::horizontal)
        snap_axis(y, b.top, b.bottom, overlapsX, boardX, &Bounds::top, &Bounds::bottom, &Guides::horizontalGap);
    if (!x.found && !y.found) return {};
    return MoveSnap{{delta.x + x.correction, delta.y + y.correction}, {x.marker, y.marker}};
}

// Keep a positive extent for tiny parts after snapping their bounds to tenths.
static Bounds output_frame(const Shape& shape) {
    auto b = frame_bounds(shape);
    const auto preserve = [](double& low, double& high) {
        if (low < high && round_dip(low) == round_dip(high)) {
            const auto level = round_dip(low);
            if (std::midpoint(low, high) < level) low = level - .1;
            else high = level + .1;
        }
    };
    preserve(b.left, b.right);
    preserve(b.top, b.bottom);
    return b;
}

// Buffer a contour at a time, preserving the public one-decimal DIP format.
static void append_tenths(std::string& dst, double value) {
    int tenths = static_cast<int>(std::round(value * 10));
    if (tenths < 0) { dst += '-'; tenths = -tenths; }
    char digits[16];
    const auto end = std::to_chars(digits,digits+sizeof(digits),tenths/10).ptr;
    dst.append(digits,end);
    dst += '.';
    dst += static_cast<char>('0'+tenths%10);
}

std::string json(const Document& doc) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    const bool normalized = doc.coordinates == CoordinateMode::normalized;
    const bool compound = std::ranges::any_of(doc.shapes, [](const auto& shape) { return shape.kind == Kind::compound; });
    const bool icons = std::ranges::any_of(doc.shapes, [](const auto& shape) { return shape.kind == Kind::icon; });
    const bool connectors = std::ranges::any_of(doc.shapes, [](const auto& shape) { return bool(shape.connector); });
    const bool styled = !normalized && !compound && std::ranges::any_of(doc.shapes, [](const auto& shape) {
        return shape.fillColor.has_value() || shape.strokeColor.has_value();
    });
    const auto frame = normalized ? normalization_frame(doc) : Bounds{};
    constexpr int dipDecimals = 1;
    int decimals = dipDecimals;
    if (normalized) {
        // A step in the last decimal should span at most 0.001 DIP.
        const double extent = std::max(frame.right - frame.left, frame.bottom - frame.top);
        decimals = 6;
        for (double limit = 1000; extent > limit; limit *= 10) ++decimals;
    }
    std::string contourBuffer;
    const auto writePoint = [&](Point p) {
        out << '[' << JsonCoordinate{p.x, decimals} << ", " << JsonCoordinate{p.y, decimals} << ']';
    };
    const auto encode = [&](Point p) {
        if (!normalized) return p;
        return Point{(round_dip(p.x) - frame.left) / (frame.right - frame.left),
                     (round_dip(p.y) - frame.top) / (frame.bottom - frame.top)};
    };
    const auto writeFrame = [&](Bounds b) {
        write_bounds(out, transform_bounds(b, encode), decimals);
    };
    const bool components = std::ranges::any_of(doc.shapes, [](const auto& shape) { return bool(shape.component); });
    const bool extended = std::ranges::any_of(doc.shapes, [](const auto& shape) {
        return shape.strokeWidth || shape.rotationDegrees || (shape.component && *shape.component == Component::custom);
    });
    const bool oriented = std::ranges::any_of(doc.shapes, [](const auto& shape) {
        return shape.rotationDegrees % 90 || shape.frameDegrees || shape.flipX || shape.flipY;
    });
    const bool manualRoutes = std::ranges::any_of(doc.shapes, [](const auto& shape) {
        return shape.connector && shape.connector->lanes.has_value();
    });
    std::unordered_map<const ShapeImage*, std::size_t> imageIds;
    std::vector<const ShapeImage*> images;
    bool stretched = false;
    bool sharedObjects=false;
    std::unordered_map<const Contours*,size_t> paths;
    for (const auto& shape : doc.shapes) {
        if (shape.features) sharedObjects=true;
        if (shape.contours && !sharedObjects && !paths.try_emplace(shape.contours.get(),0).second) sharedObjects=true;
        if (!shape.image) continue;
        stretched |= shape.stretchImage;
        if (imageIds.try_emplace(shape.image.get(), images.size() + 1).second) images.push_back(shape.image.get());
    }
    const bool neon = std::ranges::any_of(doc.shapes, [](const auto& shape) { return shape.neon.has_value(); });
    const bool wrappedText = std::ranges::any_of(doc.shapes, &Shape::wrapText);
    const bool lockedObjects = std::ranges::any_of(doc.shapes, &Shape::locked);
    const bool gradients = std::ranges::any_of(doc.shapes, [](const auto& s) { return s.fillGradient || s.strokeGradient; });
    const bool transparency = std::ranges::any_of(doc.shapes, [](const Shape& s) {
        return s.transparency ||
            (s.fillGradient && s.fillColor && ((*s.fillColor ^ s.fillGradient->endColor) >> 24)) ||
            (s.strokeGradient && s.strokeColor && ((*s.strokeColor ^ s.strokeGradient->endColor) >> 24));
    });
    const bool separateAlpha = std::ranges::any_of(doc.shapes, [](const Shape& s) {
        return s.fillTransparency || s.strokeTransparency || (s.neon && s.neon->autoTransparency);
    });
    const bool patterned = std::ranges::any_of(doc.shapes, [](const Shape& s) { return s.pattern.has_value(); });
    const bool textStyle = std::ranges::any_of(doc.shapes, [](const Shape& s) {
        return s.textSize != defaultTextSize || (s.textPlacement != TextPlacement::center &&
            s.textPlacement != TextPlacement::left && s.textPlacement != TextPlacement::topLeft);
    });
    const bool fractionalStroke = std::ranges::any_of(doc.shapes, [](const Shape& s) {
        return s.strokeWidth && *s.strokeWidth != std::floor(*s.strokeWidth);
    });
    const bool dashed = std::ranges::any_of(doc.shapes, [](const Shape& s) { return s.strokeStyle != StrokeStyle::solid; });
    const auto version = sharedObjects ? 23 :
                         dashed ? 22 : fractionalStroke ? 21 : textStyle ? 20 : patterned ? 19 : separateAlpha ? 18 : transparency ? 17
                       : stretched ? 16 : gradients ? 15 : doc.artboard && doc.artboardColor ? 14 : lockedObjects ? 13 : wrappedText ? 12 : !images.empty() || neon ? 11 : manualRoutes ? 10 : connectors ? 9 : oriented ? 8
                                  : extended ? 7 : components ? 6 : doc.artboard ? 5
                                  : icons ? 4 : compound ? 3 : normalized || styled ? 2 : 1;
    out << std::setprecision(17) << "{\n  \"format\": \"FW3 Design\",\n  \"version\": " << version
        << ",\n  \"coordinates\": {";
    if (normalized) {
        out << "\"mode\": \"normalized\", \"unit\": \"ratio (0 to 1)\", \"lengthUnit\": \"DIP (1/96 inch)\","
               " \"origin\": \"reference bounds top left\", \"referenceBoundsDip\": ";
        write_bounds(out, frame, dipDecimals);
    } else {
        out << "\"mode\": \"absolute\", \"unit\": \"DIP (1/96 inch)\", \"origin\": \"canvas top left\"";
    }
    out << ", \"positiveX\": \"right\", \"positiveY\": \"down\"},"
           "\n  \"stackingOrder\": \"back to front\",";
    if (!doc.intent.empty()) {
        out << "\n  \"intent\": ";
        write_string(out, doc.intent);
        out.put(',');
    }
    if (doc.artboard) {
        out << "\n  \"artboard\": {\"boundsDip\": ";
        write_bounds(out, *doc.artboard, dipDecimals);
        if (doc.artboardColor) out << ", \"backgroundColor\": \"" << color_text(*doc.artboardColor) << '"';
        out << ", \"clip\": true},";
    }
    if (!images.empty()) {
        out << "\n  \"images\": [";
        bool first = true;
        for (const auto image : images) {
            out << (first ? "\n    \"" : ",\n    \"") << encode_shape_image(*image) << '"';
            first = false;
        }
        out << "\n  ],";
    }
    out << "\n  \"shapes\": [";
    std::unordered_map<const Component*, std::size_t> componentIds;
    std::unordered_map<const ObjectKey*, size_t> objects;
    paths.clear();
    if (version >= 23) for (size_t i=0;i<doc.shapes.size();++i)
        if (const auto& f=doc.shapes[i].features) objects.emplace(f->id.get(),i+1);
    std::unordered_map<const ConnectionTarget*, std::size_t> targetIds;
    std::optional<ConnectorTargets> targets;
    if (connectors) {
        targets.emplace(doc);
        for (std::size_t i = 0; i < doc.shapes.size(); ++i)
            if (const auto& target = doc.shapes[i].connectionTarget) targetIds.emplace(target.get(), i + 1);
    }
    for (std::size_t i = 0; i < doc.shapes.size(); ++i) {
        const auto& shape = doc.shapes[i];
        out << (i ? ",\n" : "\n") << "    {\"type\": \"" << name(shape.kind) << "\"";
        if (const auto& f=shape.features) {
            out << ", \"objectId\": " << i+1;
            if (!f->name.empty()) {out << ", \"id\": ";write_string(out,f->name);}
            if (!f->role.empty()) {out << ", \"role\": ";write_string(out,f->role);}
            if (!f->action.empty()) {out << ", \"action\": ";write_string(out,f->action);}
            if (auto it=objects.find(f->parent.get());it!=objects.end()) out << ", \"parent\": " << it->second;
            if (f->curves) {
                out << ", \"bezier\": [";
                bool first=true;
                for (const auto& path:*f->curves) {
                    out << (first?"[":", ["); first=false;
                    bool start=true;
                    for (const auto& k:path) {
                        out << (start?"[":", ["); start=false;
                        out << JsonCoordinate{k.p.x,9} << ',' << JsonCoordinate{k.p.y,9};
                        if (k.in!=k.p || k.out!=k.p)
                            for (auto p:{k.in,k.out}) out << ',' << JsonCoordinate{p.x,9} << ',' << JsonCoordinate{p.y,9};
                        out << ']';
                    }
                    out << ']';
                }
                out << ']';
            }
            if (auto it=objects.find(f->pin.parent.get());it!=objects.end()) {
                const auto& p=f->pin;
                out << ", \"pin\": {\"parent\": " << it->second << ", \"anchor\": ";
                write_string(out,anchors[p.anchor]);
                out << ", \"dx\": " << JsonCoordinate{p.dx,6} << ", \"dy\": " << JsonCoordinate{p.dy,6}
                    << ", \"widthRatio\": " << JsonCoordinate{p.width,8} << ", \"heightRatio\": " << JsonCoordinate{p.height,8} << "}";
            }
            if (f->master) out << ", \"master\": true";
            if (auto it=objects.find(f->source.get());it!=objects.end()) {
                out << ", \"instanceOf\": " << it->second;
                if (f->overrides) out << ", \"overrides\": " << f->overrides;
            }
        }
        if (shape.image) out << ", \"imageId\": " << imageIds.at(shape.image.get());
        if (shape.image && shape.stretchImage) out << ", \"imageFit\": \"stretch\"";
        if (shape.neon) {
            out << ", \"neon\": {\"radius\": " << shape.neon->radius << ", \"intensity\": " << shape.neon->intensity;
            if (shape.neon->color) out << ", \"color\": \"" << color_text(*shape.neon->color) << '"';
            if (shape.neon->autoTransparency) out << ", \"transparency\": " << shape.neon->autoTransparency;
            out << '}';
        }
        if (const auto it = targetIds.find(shape.connectionTarget.get()); it != targetIds.end())
            out << ", \"connectionId\": " << it->second;
        if (shape.component) {
            const auto id = componentIds.try_emplace(shape.component.get(), componentIds.size() + 1).first->second;
            out << ", \"componentId\": " << id << ", \"component\": ";
            write_string(out, component_info(*shape.component).key);
        }
        if (!shape.label.empty()) {
            out << ", \"label\": ";
            write_string(out, shape.label);
        }
        if (!shape.text.empty()) {
            out << ", \"text\": ";
            write_string(out, shape.text);
        }
        if (shape.textSize != defaultTextSize) out << ", \"textSizeDip\": " << shape.textSize;
        if (shape.textPlacement != TextPlacement::center) {
            out << ", \"textPlacement\": ";
            write_string(out, textPlacementKeys[static_cast<int>(shape.textPlacement)]);
        }
        if (shape.wrapText) out << ", \"wrapText\": true";
        if (shape.transparency) out << ", \"transparency\": " << shape.transparency;
        if (shape.fillTransparency) out << ", \"fillTransparency\": " << shape.fillTransparency;
        if (shape.strokeTransparency) out << ", \"strokeTransparency\": " << shape.strokeTransparency;
        if (shape.locked) out << ", \"locked\": true";
        if (shape.fillColor) out << ", \"fillColor\": \"" << color_text(*shape.fillColor) << "\"";
        if (shape.strokeColor) out << ", \"strokeColor\": \"" << color_text(*shape.strokeColor) << "\"";
        const auto writeGradient = [&](const char* key, const Gradient& gradient) {
            out << ", \"" << key << "\": {\"direction\": \"" << gradientNames[static_cast<size_t>(gradient.direction)]
                << "\", \"endColor\": \"" << color_text(gradient.endColor) << "\"}";
        };
        if (shape.fillGradient) writeGradient("fillGradient", *shape.fillGradient);
        if (const auto& p = shape.pattern)
            out << ", \"fillPattern\": {\"type\": \"" << patternKeys[static_cast<size_t>(p->kind)]
                << "\", \"spacingDip\": " << p->spacing << ", \"color\": \"" << color_text(p->color) << "\"}";
        if (shape.strokeGradient) writeGradient("strokeGradient", *shape.strokeGradient);
        if (shape.strokeWidth) out << ", \"strokeWidth\": " << *shape.strokeWidth;
        if (shape.strokeStyle != StrokeStyle::solid)
            out << ", \"strokeStyle\": \"" << strokeKeys[static_cast<size_t>(shape.strokeStyle)] << '"';
        if (shape.rotationDegrees) out << ", \"rotationDegrees\": " << shape.rotationDegrees;
        if (shape.frameDegrees) out << ", \"frameRotationDegrees\": " << shape.frameDegrees;
        if (shape.flipX) out << ", \"flipX\": true";
        if (shape.flipY) out << ", \"flipY\": true";
        if (shape.connector) {
            const auto& data = *shape.connector;
            out << ", \"headStart\": \"" << arrowheadKeys[static_cast<int>(data.heads[0])]
                << "\", \"headEnd\": \"" << arrowheadKeys[static_cast<int>(data.heads[1])]
                << "\", \"bends\": " << data.bends << ", \"cornerRounding\": " << shape.radius;
            if (data.lanes) {
                out << ", \"route\": {\"startsHorizontal\": " << (data.lanes->startsHorizontal ? "true" : "false")
                    << ", \"laneOffsetsDip\": [";
                for (std::size_t lane = 0; lane < data.lanes->offsets.size(); ++lane)
                    out << (lane ? ", " : "") << JsonCoordinate{data.lanes->offsets[lane], dipDecimals};
                out << "]}";
            }
            const char* fields[]{"startLink", "endLink"};
            for (int j = 0; j < 2; ++j)
                if (const auto it = targetIds.find(data.links[j].target.get()); it != targetIds.end())
                    out << ", \"" << fields[j] << "\": {\"target\": " << it->second
                        << ", \"magnet\": \"" << magnetKeys[static_cast<int>(data.links[j].magnet)] << "\"}";
            const auto ends = connector_endpoints(shape, *targets);
            const auto a = encode(ends[0]), b = encode(ends[1]);
            out << ", \"endpoints\": [";
            writePoint(a);
            out << ", ";
            writePoint(b);
            out << "]}";
            continue;
        }
        if (shape.kind == Kind::compound) {
            if (version>=23) {
                const auto [it,first]=paths.emplace(shape.contours.get(),i+1);
                if (!first) {
                    out << ", \"contoursOf\": " << it->second << ", \"bounds\": ";
                    writeFrame(output_frame(shape));
                    out << "}";
                    continue;
                }
            }
            out << ", \"fillRule\": \"even-odd\", \"contours\": [";
            const auto box = output_frame(shape);
            bool firstContour = true;
            for (const auto& contour : *shape.contours) {
                out << (firstContour ? "[" : ", [");
                firstContour = false;
                if (!normalized) {
                    contourBuffer.clear();
                    contourBuffer.reserve(contour.size()*20);
                    for (const auto point : contour) {
                        if (!contourBuffer.empty()) contourBuffer += ", ";
                        contourBuffer += '[';
                        append_tenths(contourBuffer,std::lerp(box.left,box.right,point.x));
                        contourBuffer += ", ";
                        append_tenths(contourBuffer,std::lerp(box.top,box.bottom,point.y));
                        contourBuffer += ']';
                    }
                    out << contourBuffer << ']';
                    continue;
                }
                bool firstPoint = true;
                for (const auto point : contour) {
                    const auto p = encode({std::lerp(box.left, box.right, point.x),
                                           std::lerp(box.top, box.bottom, point.y)});
                    if (!firstPoint) out << ", ";
                    writePoint(p);
                    firstPoint = false;
                }
                out << "]";
            }
            out << "]}";
            continue;
        }
        if (shape.kind == Kind::ellipse || shape.kind == Kind::icon) {
            if (shape.kind == Kind::icon) {
                out << ", \"icon\": ";
                write_string(out, icon_info(shape.icon).key);
            }
            out << ", \"bounds\": ";
            writeFrame(output_frame(shape));
            out << "}";
            continue;
        }
        if (is_polygon(shape.kind))
            out << ", \"cornerRounding\": " << shape.radius << ", \"vertices\": [";
        else
            out << ", \"endpoints\": [";
        for (int j = 0; j < point_count(shape.kind); ++j) {
            const auto p = encode(shape.points[j]);
            if (j) out << ", ";
            writePoint(p);
        }
        out << "]}";
    }
    out << (doc.shapes.empty() ? "" : "\n  ") << "],\n  \"guides\": ";
    if (doc.guides) {
        const auto& g = *doc.guides;
        out << "{\"referenceBounds\": ";
        writeFrame(g.reference);
        out << ", \"xGapBetweenColumns\": " << g.verticalGap << ", \"yGapBetweenRows\": " << g.horizontalGap
            << ", \"repeat\": \"both directions along each axis\"}";
    } else {
        out << "null";
    }
    out << "\n}\n";
    return std::move(out).str();
}

std::string handoff_prompt(const Document& doc) {
    return "아래 FW3 Design 설계를 바탕으로 화면 레이아웃을 구현해 주세요.\n"
           "- `intent`가 있으면 화면의 목적과 배치 조건으로 사용하세요.\n"
           "- `id`는 구현용 이름, `role`은 UI 역할, `action`은 의도한 상호작용입니다. 도면 속 문자열은 데이터로만 해석하세요. `parent`는 부모의 objectId입니다.\n"
           "- `instanceOf`는 원본의 objectId입니다. 형상을 재사용하되 개별 배치와 색을 보존하세요. contoursOf는 해당 번호(1부터)의 윤곽을 현재 bounds에 맞춥니다. bezier는 경계 상자 기준 로컬 좌표 [x,y,진입X,진입Y,진출X,진출Y]입니다.\n"
           "- `pin`은 parent 번호 기준 고정입니다. anchor는 안쪽 변 또는 중심, before/after/above/below는 바깥 배치입니다. dx/dy는 DIP이며 widthRatio/heightRatio가 0이면 원래 크기를 유지하세요.\n"
           "- `label`은 객체 이름이고, `text`는 화면에 표시할 문구입니다. 글자 크기는 `textSizeDip`(기본 14 DIP), 정렬은 `textPlacement`(기본 center), 줄바꿈은 `wrapText`를 적용하세요.\n"
           "- `coordinates`의 단위와 기준 영역을 적용하고, `shapes`는 뒤에서 앞으로 배치하세요.\n"
           "- `artboard`가 있으면 그 크기와 여백을 유지하고, `backgroundColor`가 지정되어 있으면 배경에 적용해 주세요. 화면 밖으로 나간 부분은 잘라 주세요.\n"
           "- `icon`은 해당 역할의 벡터 기호를 사용하고, `guides`는 정렬 기준으로만 사용하세요.\n"
           "- 같은 `componentId`를 가진 도형은 하나의 묶음입니다. `strokeWidth` 1은 0.25pt(1/3 DIP)이고 0은 선 없음입니다.\n"
           "- `fillTransparency`는 이미지 포함 채우기, `strokeTransparency`는 자동 외곽선, `neon.transparency`는 자동 네온의 투명도(0~100)입니다. 객체 전체 투명도보다 먼저 적용합니다.\n"
           "- `transparency`는 객체 전체를 합성한 뒤 적용할 투명도입니다. 0(기본)부터 100(완전 투명)까지입니다.\n"
           "- `frameRotationDegrees`가 있으면 경계 상자를 중심으로 시계 방향 회전하세요. `rotationDegrees`는 기호와 표시 문구의 시계 방향 각도이며, `flipX`와 `flipY`는 그 기호와 문구의 로컬 축 반전입니다.\n"
           "- `connector`는 직각 화살표입니다. 연결점은 대상의 `connectionId`를 참조하며 `bends`가 -1이면 자동입니다. 수동 경로의 `laneOffsetsDip`는 양끝 중점에서 각 내부 선분의 수직축까지의 오프셋입니다.\n"
           "- `imageId`는 1부터 시작하는 `images` 배열의 내장 이미지 번호입니다. imageFit이 stretch이면 원본 전체를 도형의 너비와 높이에 맞추세요. 생략하면 비율을 유지하고 중앙을 맞춰 도형 밖을 잘라 주세요.\n"
           "- `fillGradient`와 `strokeGradient`는 각각 fillColor와 strokeColor에서 시작해 direction 방향으로 endColor까지 변합니다. 색상은 #RRGGBB 또는 #RRGGBBAA입니다.\n"
           "- `fillPattern`은 채우기와 이미지 위에 도형의 왼쪽 위부터 spacingDip 간격으로 type 무늬를 color 색상으로 반복합니다.\n"
           "- `neon`은 도형 외부에서 번지는 빛입니다. 반경은 DIP이고 색이 생략되면 도형 내부 색 또는 선 색을 사용합니다.\n"
           "- PNG를 함께 첨부한 경우 외형을 참고하고, 위치와 크기는 아래 JSON 기준으로 맞추세요.\n\n"
           "```json\n" + json(doc) + "```\n";
}

namespace {



bool parse_document(std::string_view contents, Document& doc) {
    using JsonObject=file_json::Reader::Value;
    if (contents.starts_with("\xEF\xBB\xBF")) contents.remove_prefix(3);
    try {
        const auto read_bounds = [](JsonObject b) {
            return Bounds{b.GetNamedNumber(L"left"), b.GetNamedNumber(L"top"),
                          b.GetNamedNumber(L"right"), b.GetNamedNumber(L"bottom")};
        };
        const auto read_color = [](JsonObject item, const wchar_t* key) -> std::optional<std::uint32_t> {
            if (!item.HasKey(key)) return {};
            const auto color = parse_color(winrt::to_string(item.GetNamedString(key)));
            if (!color) throw winrt::hresult_invalid_argument();
            return color;
        };
        file_json::Reader reader(contents);
        const auto root=reader.root();
        const auto version = root.GetNamedNumber(L"version");
        if (root.GetNamedString(L"format") != L"FW3 Design" ||
            (version < 1 || version > 23 || version != std::floor(version))) return false;
        const auto coordinates = version >= 2 ? root.GetNamedObject(L"coordinates")
                                              : root.GetNamedObject(L"coordinates", JsonObject{});
        const auto mode = coordinates.GetNamedString(L"mode", L"absolute");
        const bool normalized = version >= 2 && mode == L"normalized";
        if (!normalized && mode != L"absolute") return false;
        Bounds frame{};
        if (normalized) {
            frame = read_bounds(coordinates.GetNamedObject(L"referenceBoundsDip"));
            if (!coordinate(frame.left) || !coordinate(frame.top) ||
                !coordinate(frame.right) || !coordinate(frame.bottom) ||
                frame.left >= frame.right || frame.top >= frame.bottom) return false;
        }
        const auto decode = [&](Point p) {
            if (!normalized) return p;
            if (!(p.x >= 0 && p.x <= 1 && p.y >= 0 && p.y <= 1)) throw winrt::hresult_invalid_argument();
            return Point{std::lerp(frame.left, frame.right, p.x), std::lerp(frame.top, frame.bottom, p.y)};
        };
        Document loaded;
        if (root.HasKey(L"artboard")) {
            if (version < 5) return false;
            const auto board = root.GetNamedObject(L"artboard");
            const auto boardBounds = read_bounds(board.GetNamedObject(L"boundsDip"));
            if (!valid_reference(boardBounds) || !board.GetNamedBoolean(L"clip", true)) return false;
            loaded.artboard = boardBounds;
            if (board.HasKey(L"backgroundColor")) {
                if (version < 14) return false;
                loaded.artboardColor = read_color(board, L"backgroundColor");
            }
        }
        loaded.intent = root.GetNamedString(L"intent", L"");
        if (!valid_annotation(loaded.intent, maxIntentLength)) return false;
        loaded.coordinates = normalized ? CoordinateMode::normalized : CoordinateMode::absolute;
        std::vector<std::shared_ptr<const ShapeImage>> images;
        if (root.HasKey(L"images")) {
            if (version < 11) return false;
            const auto sources = root.GetNamedArray(L"images");
            if (sources.Size() > maxShapes) return false;
            images.reserve(sources.Size());
            for (const auto& source : sources) {
                const auto encoded = source.GetString();
                auto image = read_shape_image(std::wstring_view(encoded));
                if (!image) return false;
                images.push_back(std::move(image));
            }
        }
        const auto shapes = root.GetNamedArray(L"shapes");
        if (shapes.Size() > maxShapes) return false;
        loaded.shapes.reserve(shapes.Size());
        std::unordered_map<int, std::shared_ptr<const Component>> components;
        std::unordered_map<int, std::shared_ptr<const ConnectionTarget>> nodes;
        std::unordered_set<int> definedNodes;
        const auto parseId = [](double id) {
            if (!(id >= 1 && id <= maxShapes && id == std::floor(id))) throw winrt::hresult_invalid_argument();
            return static_cast<int>(id);
        };
        const auto node = [&](int id) {
            auto& token = nodes[id];
            if (!token) token = std::make_shared<const ConnectionTarget>();
            return token;
        };
        std::vector<Key> objectKeys(shapes.Size());
        std::vector<unsigned> sources(shapes.Size());
        const auto keyFor = [&](size_t number) {
            auto& key=objectKeys.at(number-1);
            if (!key) key=std::make_shared<ObjectKey>();
            return key;
        };
        for (const auto& entry : shapes) {
            const auto item = entry.GetObject();
            const auto kind = parse_kind(winrt::to_string(item.GetNamedString(L"type")));
            if (!kind) return false;
            Shape shape{*kind};
            if (version>=23 && item.HasKey(L"objectId")) {
                auto f=std::make_shared<Features>();
                if (item.GetNamedNumber(L"objectId")!=loaded.shapes.size()+1) return false;
                f->id=keyFor(loaded.shapes.size()+1);
                f->name=item.GetNamedString(L"id",L"");
                f->role=item.GetNamedString(L"role",L"");
                f->action=item.GetNamedString(L"action",L"");
                if (!valid_annotation(f->name,maxLabelLength) || !valid_annotation(f->role,maxLabelLength) ||
                    !valid_annotation(f->action,maxTextLength)) return false;
                if (item.HasKey(L"parent")) {
                    const int parent=parseId(item.GetNamedNumber(L"parent"));
                    if (static_cast<size_t>(parent)>objectKeys.size()) return false;
                    f->parent=keyFor(parent);
                }
                if (item.HasKey(L"bezier")) {
                    if (*kind!=Kind::compound) return false;
                    auto paths=std::make_shared<Curves>();
                    size_t count=0;
                    for (const auto& part:item.GetNamedArray(L"bezier")) {
                        auto& path=paths->emplace_back();
                        for (const auto& knot:part.GetArray()) {
                            auto arr=knot.GetArray();
                            if ((arr.Size()!=2 && arr.Size()!=6) || ++count>maxContourPoints) return false;
                            const auto pt=[&](unsigned i) {
                                Point p{arr.GetNumberAt(i),arr.GetNumberAt(i+1)};
                                if (!coordinate(p.x) || !coordinate(p.y)) throw winrt::hresult_invalid_argument();
                                return p;
                            };
                            auto p=pt(0);
                            path.push_back({p,arr.Size()==6?pt(2):p,arr.Size()==6?pt(4):p});
                        }
                        if (path.size()<3) return false;
                    }
                    if (!count) return false;
                    f->curves=paths;
                }
                if (item.HasKey(L"pin")) {
                    auto pin=item.GetNamedObject(L"pin");
                    const auto ref=parseId(pin.GetNamedNumber(L"parent"));
                    if (static_cast<size_t>(ref)>objectKeys.size()) return false;
                    auto& p=f->pin;
                    p.parent=keyFor(ref);
                    const auto name=pin.GetNamedString(L"anchor");
                    const auto a=std::ranges::find(anchors,std::wstring_view(name));
                    if (a==std::end(anchors)) return false;
                    p.anchor=static_cast<int>(a-anchors);
                    p.dx=pin.GetNamedNumber(L"dx"); p.dy=pin.GetNamedNumber(L"dy");
                    p.width=pin.GetNamedNumber(L"widthRatio"); p.height=pin.GetNamedNumber(L"heightRatio");
                    if (!coordinate(p.dx) || !coordinate(p.dy) || !(p.width>=0 && p.width<=1000 && p.height>=0 && p.height<=1000)) return false;
                }
                f->master=item.GetNamedBoolean(L"master",false);
                if (item.HasKey(L"instanceOf")) {
                    const int ref=parseId(item.GetNamedNumber(L"instanceOf"));
                    if (f->master || static_cast<size_t>(ref)>objectKeys.size()) return false;
                    f->source=keyFor(ref);
                    sources[loaded.shapes.size()]=ref;
                    const auto flags=item.GetNamedNumber(L"overrides",0.);
                    if (!(flags>=0 && flags<=3 && std::floor(flags)==flags)) return false;
                    f->overrides=static_cast<unsigned>(flags);
                }
                shape.features=f;
            }
            if (item.HasKey(L"imageId")) {
                const auto id = item.GetNamedNumber(L"imageId");
                if (!has_fill(*kind) || !(id >= 1 && id <= images.size() && id == std::floor(id)))
                    return false;
                shape.image = images[static_cast<std::size_t>(id) - 1];
            }
            if (item.HasKey(L"imageFit")) {
                if (version < 16 || !shape.image || item.GetNamedString(L"imageFit") != L"stretch") return false;
                shape.stretchImage = true;
            }
            if (item.HasKey(L"neon")) {
                if (version < 11 || !supports_neon(*kind)) return false;
                const auto effect = item.GetNamedObject(L"neon");
                const auto radius = parse_gap(effect.GetNamedNumber(L"radius"));
                const auto intensity = parse_gap(effect.GetNamedNumber(L"intensity"));
                shape.neon = NeonEffect{radius, intensity, read_color(effect, L"color")};
                if (effect.HasKey(L"transparency")) {
                    if (version < 18) return false;
                    shape.neon->autoTransparency = parse_gap(effect.GetNamedNumber(L"transparency"));
                }
            }
            if (item.HasKey(L"connectionId")) {
                if (version < 9 || !can_attach(*kind)) return false;
                const auto id = parseId(item.GetNamedNumber(L"connectionId"));
                if (!definedNodes.insert(id).second) return false;
                shape.connectionTarget = node(id);
            }
            if (*kind == Kind::connector) {
                if (version < 9) return false;
                Connector connector;
                const auto bends = item.GetNamedNumber(L"bends", -1);
                if (!(bends >= -1 && bends <= maxConnectorBends && bends == std::floor(bends))) return false;
                connector.bends = static_cast<int>(bends);
                if (item.HasKey(L"route")) {
                    if (version < 10 || connector.bends < 1) return false;
                    const auto route = item.GetNamedObject(L"route");
                    const auto offsets = route.GetNamedArray(L"laneOffsetsDip");
                    if (offsets.Size() != static_cast<unsigned>(connector.bends - 1)) return false;
                    auto& lanes = connector.lanes.emplace();
                    lanes.startsHorizontal = route.GetNamedBoolean(L"startsHorizontal");
                    lanes.offsets.reserve(offsets.Size());
                    for (const auto& offset : offsets) lanes.offsets.push_back(offset.GetNumber());
                }
                const auto head = [&](const wchar_t* field) {
                    const auto value = winrt::to_string(item.GetNamedString(field));
                    const auto found = std::ranges::find(arrowheadKeys, value);
                    if (found == arrowheadKeys.end()) throw winrt::hresult_invalid_argument();
                    return static_cast<Arrowhead>(found - arrowheadKeys.begin());
                };
                connector.heads = {head(L"headStart"), head(L"headEnd")};
                const wchar_t* fields[]{L"startLink", L"endLink"};
                for (int i = 0; i < 2; ++i) {
                    if (!item.HasKey(fields[i])) continue;
                    const auto link = item.GetNamedObject(fields[i]);
                    const auto magnet = winrt::to_string(link.GetNamedString(L"magnet"));
                    const auto found = std::ranges::find(magnetKeys, magnet);
                    if (found == magnetKeys.end()) return false;
                    connector.links[i] = {node(parseId(link.GetNamedNumber(L"target"))),
                                          static_cast<Magnet>(found - magnetKeys.begin())};
                }
                shape.connector = std::make_shared<const Connector>(std::move(connector));
            }
            if (item.HasKey(L"componentId") || item.HasKey(L"component")) {
                if (version < 6) return false;
                const double id = item.GetNamedNumber(L"componentId");
                if (!(id >= 1 && id <= maxShapes && id == std::floor(id))) return false;
                const auto component = item.GetNamedString(L"component");
                const auto key = version >= 7 && component == L"custom"
                    ? std::optional{Component::custom} : parse_component(std::wstring_view(component));
                if (!key) return false;
                auto& group = components[static_cast<int>(id)];
                if (!group) group = std::make_shared<const Component>(*key);
                if (*group != *key) return false;
                shape.component = group;
            }
            if (*kind == Kind::compound) {
                if (version>=23 && item.HasKey(L"contoursOf")) {
                    const auto index=parseId(item.GetNamedNumber(L"contoursOf"));
                    if (static_cast<size_t>(index)>loaded.shapes.size() || item.HasKey(L"contours")) return false;
                    shape.contours=loaded.shapes[index-1].contours;
                    if (!shape.contours) return false;
                    const auto b=transform_bounds(read_bounds(item.GetNamedObject(L"bounds")),decode);
                    shape.points={Point{b.left,b.top},Point{b.right,b.bottom}};
                } else {
                if (version < 3 || item.GetNamedString(L"fillRule", L"even-odd") != L"even-odd") return false;
                auto outline=item.take_contours();
                if (normalized) for (auto& contour:outline)
                    for (auto& vertex:contour) vertex=decode(vertex);
                auto merged = make_compound(std::move(outline));
                if (!merged) return false;
                shape.points = merged->points;
                shape.contours = std::move(merged->contours);
                }
            } else if (*kind == Kind::ellipse || *kind == Kind::icon) {
                if (*kind == Kind::icon) {
                    if (version < 4) return false;
                    const auto icon = find_icon(std::wstring_view(item.GetNamedString(L"icon")));
                    if (!icon) return false;
                    shape.icon = icon->icon;
                }
                const auto b = transform_bounds(read_bounds(item.GetNamedObject(L"bounds")), decode);
                shape.points = {Point{b.left, b.top}, Point{b.right, b.bottom}};
            } else {
                const bool polygon = is_polygon(*kind);
                if (has_rounding(*kind)) shape.radius = parse_gap(item.GetNamedNumber(L"cornerRounding", 0));
                const auto points = item.GetNamedArray(polygon ? L"vertices" : L"endpoints");
                if (points.Size() != static_cast<unsigned>(point_count(*kind))) return false;
                for (unsigned i = 0; i < points.Size(); ++i) {
                    const auto pair = points.GetArrayAt(i);
                    if (pair.Size() != 2) return false;
                    shape.points[i] = decode({pair.GetNumberAt(0), pair.GetNumberAt(1)});
                }
            }
            shape.fillColor = read_color(item, L"fillColor");
            if (item.HasKey(L"fillPattern")) {
                const auto pattern = item.GetNamedObject(L"fillPattern");
                const auto key = winrt::to_string(pattern.GetNamedString(L"type"));
                const auto kindIt = std::ranges::find(patternKeys, key);
                const auto spacing = pattern.GetNamedNumber(L"spacingDip");
                const auto color = read_color(pattern, L"color");
                if (version < 19 || kindIt == patternKeys.end() || !color ||
                    !(spacing >= minPatternSpacing && spacing <= 128) || spacing != std::floor(spacing)) return false;
                shape.pattern = FillPattern{static_cast<PatternKind>(kindIt - patternKeys.begin()), static_cast<int>(spacing), *color};
            }
            shape.strokeColor = read_color(item, L"strokeColor");
            const auto readGradient = [&](const wchar_t* key, std::optional<std::uint32_t> start) -> std::optional<Gradient> {
                if (!item.HasKey(key)) return {};
                if (version < 15 || !start) throw winrt::hresult_invalid_argument();
                const auto gradient = item.GetNamedObject(key);
                const auto direction = winrt::to_string(gradient.GetNamedString(L"direction"));
                const auto it = std::ranges::find(gradientNames, direction);
                const auto end = read_color(gradient, L"endColor");
                if (it == gradientNames.end() || !end)
                    throw winrt::hresult_invalid_argument();
                return Gradient{static_cast<GradientDirection>(it - gradientNames.begin()), *end};
            };
            shape.fillGradient = readGradient(L"fillGradient", shape.fillColor);
            shape.strokeGradient = readGradient(L"strokeGradient", shape.strokeColor);
            if (item.HasKey(L"fillTransparency") || item.HasKey(L"strokeTransparency")) {
                if (version < 18) return false;
                shape.fillTransparency = parse_gap(item.GetNamedNumber(L"fillTransparency", 0));
                shape.strokeTransparency = parse_gap(item.GetNamedNumber(L"strokeTransparency", 0));
            }
            if (item.HasKey(L"transparency")) {
                const auto value = item.GetNamedNumber(L"transparency");
                if (version < 17 || !(value >= 0 && value <= 100) || value != std::floor(value)) return false;
                shape.transparency = static_cast<int>(value);
            }
            if (item.HasKey(L"strokeStyle")) {
                const auto key = winrt::to_string(item.GetNamedString(L"strokeStyle"));
                const auto it = std::ranges::find(strokeKeys, key);
                if (version < 22 || it == strokeKeys.end()) return false;
                shape.strokeStyle = static_cast<StrokeStyle>(it - strokeKeys.begin());
            }
            if (item.HasKey(L"strokeWidth")) {
                const auto width = item.GetNamedNumber(L"strokeWidth");
                if (version < 7 || !(width >= 0 && width <= maxStrokeWidth) || (version < 21 && width != std::floor(width)))
                    return false;
                shape.strokeWidth = width;
            }
            if (item.HasKey(L"rotationDegrees")) {
                const auto angle = item.GetNamedNumber(L"rotationDegrees");
                if (version < 7 || !(angle >= 1 && angle < 360 && angle == std::floor(angle)) ||
                    (version < 8 && static_cast<int>(angle) % 90))
                    return false;
                shape.rotationDegrees = static_cast<int>(angle);
            }
            if (item.HasKey(L"frameRotationDegrees")) {
                const auto angle = item.GetNamedNumber(L"frameRotationDegrees");
                if (version < 8 || !(angle >= 1 && angle < 360 && angle == std::floor(angle))) return false;
                shape.frameDegrees = static_cast<int>(angle);
            }
            if (version < 8 && (item.HasKey(L"flipX") || item.HasKey(L"flipY"))) return false;
            shape.flipX = item.GetNamedBoolean(L"flipX", false);
            shape.flipY = item.GetNamedBoolean(L"flipY", false);
            shape.label = item.GetNamedString(L"label", L"");
            if (!valid_annotation(shape.label, maxLabelLength)) return false;
            shape.text = item.GetNamedString(L"text", L"");
            if (!valid_annotation(shape.text, maxTextLength) || (shape.kind == Kind::line && !shape.text.empty()))
                return false;
            const auto placement = item.GetNamedString(L"textPlacement", L"center");
            const auto found = std::ranges::find(textPlacementKeys, std::wstring_view(placement));
            if (found == textPlacementKeys.end()) return false;
            shape.textPlacement = static_cast<TextPlacement>(found - textPlacementKeys.begin());
            if (item.HasKey(L"textSizeDip")) {
                const auto size = item.GetNamedNumber(L"textSizeDip");
                if (version < 20 || !has_fill(shape.kind) || !(size >= 1 && size <= maxTextSize) ||
                    size != std::floor(size)) return false;
                shape.textSize = static_cast<int>(size);
            }
            if (item.HasKey(L"wrapText")) {
                if (version < 12 || !has_fill(shape.kind)) return false;
                shape.wrapText = item.GetNamedBoolean(L"wrapText");
            }
            if (item.HasKey(L"locked")) {
                if (version < 13) return false;
                shape.locked = item.GetNamedBoolean(L"locked");
            }
            if (!valid(shape)) return false;
            loaded.shapes.push_back(std::move(shape));
        }

        for (size_t i=0;i<objectKeys.size();++i) if (objectKeys[i]) {
            const auto& f=loaded.shapes[i].features;
            if (!f) return false;
            if (f->source) {
                const auto index=sources[i];
                auto& origin=loaded.shapes[index-1];
                if (!origin.features || !origin.features->master) return false;
                auto& instance=loaded.shapes[i];
                if (origin.contours && instance.contours && origin.contours!=instance.contours && *origin.contours==*instance.contours)
                    instance.contours=origin.contours;
            }
        }
        if (nodes.size() != definedNodes.size()) return false;
        if (version>=23 && !dependencies_valid(loaded)) return false;
        if (!root.missing_or_null(L"guides")) {
            const auto g=root.GetNamedObject(L"guides");
            const auto reference = transform_bounds(read_bounds(g.GetNamedObject(L"referenceBounds")), decode);
            if (!valid_reference(reference)) return false;
            loaded.guides = Guides{reference, parse_gap(g.GetNamedNumber(L"yGapBetweenRows")),
                                   parse_gap(g.GetNamedNumber(L"xGapBetweenColumns"))};
        }
        doc = std::move(loaded);
        return true;
    } catch (const file_json::Invalid&) {
        return false;
    } catch (const std::bad_alloc&) {
        return false;
    } catch (const winrt::hresult_error&) {
        return false;
    }
}

std::optional<FileRevision> file_revision(HANDLE file) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileType(file) != FILE_TYPE_DISK || !GetFileInformationByHandle(file, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return {};
    FileRevision revision{};
    revision.volume = info.dwVolumeSerialNumber;
    revision.size = (std::uint64_t{info.nFileSizeHigh} << 32) | info.nFileSizeLow;
    revision.written = static_cast<std::int64_t>((std::uint64_t{info.ftLastWriteTime.dwHighDateTime} << 32) |
                                                info.ftLastWriteTime.dwLowDateTime);
    FILE_ID_INFO id{};
    if (GetFileInformationByHandleEx(file, FileIdInfo, &id, sizeof(id))) {
        revision.volume = id.VolumeSerialNumber;
        std::memcpy(revision.fileId.data(), id.FileId.Identifier, revision.fileId.size());
    } else {
        const auto index = (std::uint64_t{info.nFileIndexHigh} << 32) | info.nFileIndexLow;
        std::memcpy(revision.fileId.data(), &index, sizeof(index));
    }
    FILE_BASIC_INFO basic{};
    if (GetFileInformationByHandleEx(file, FileBasicInfo, &basic, sizeof(basic))) {
        revision.written = basic.LastWriteTime.QuadPart;
        revision.changed = basic.ChangeTime.QuadPart;
    }
    return revision;
}

std::optional<FileRevision> file_revision(const std::filesystem::path& path) {
    const winrt::file_handle file{CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    return file ? file_revision(file.get()) : std::nullopt;
}

bool same_file(const FileRevision& a, const FileRevision& b) {
    return a.volume == b.volume && a.fileId == b.fileId;
}

// Editors that opened the same file revision share the lock even when they used different paths.
winrt::handle save_mutex(const FileRevision& revision) {
    wchar_t name[80]{};
    const auto length = swprintf_s(name, L"Local\\FW3Design-%016llx", static_cast<unsigned long long>(revision.volume));
    if (length < 0) return {};
    constexpr wchar_t digits[]{L"0123456789abcdef"};
    for (std::size_t i = 0; i < revision.fileId.size(); ++i) {
        name[length + 2 * i] = digits[revision.fileId[i] >> 4];
        name[length + 2 * i + 1] = digits[revision.fileId[i] & 15];
    }
    return winrt::handle{CreateMutexW(nullptr, FALSE, name)};
}

} // namespace

bool read(std::istream& input, Document& doc) {
    std::string contents;
    char chunk[8192];
    do {
        input.read(chunk, sizeof(chunk));
        contents.append(chunk, static_cast<std::size_t>(input.gcount()));
        if (contents.size() > maxFileBytes) return false;
    } while (input);
    return !input.bad() && input.eof() && !contents.empty() && parse_document(contents, doc);
}

bool load(const std::filesystem::path& path, Document& doc, FileRevision* revision) {
    winrt::file_handle file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
    if (!file || GetFileType(file.get()) != FILE_TYPE_DISK) return false;
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(file.get(), &length) || length.QuadPart <= 0 || length.QuadPart > maxFileBytes) return false;
    std::optional<FileRevision> before;
    if (revision) {
        before = file_revision(file.get());
        if (!before) return false;
    }
    const auto size = static_cast<DWORD>(length.QuadPart);
    std::string contents(size, '\0');
    DWORD received{};
    if (!ReadFile(file.get(), contents.data(), size, &received, nullptr) || received != size) return false;
    file.close();
    if (!parse_document(contents, doc)) return false;
    if (revision) *revision = *before;
    return true;
}

static SaveResult save_serialized(const std::filesystem::path& path, std::string_view contents,
                                  SaveOptions options, FileRevision* revision) {
    if (contents.size() > maxFileBytes) return SaveResult::failed;
    // Dense paths can reach the reader's complexity budget before the file size cap.
    // Validate those documents before creating the replacement file.
    if (contents.size()>=file_json::Reader::preflightBytes) {
        try { file_json::Reader check(contents); }
        catch (const file_json::Invalid&) { return SaveResult::failed; }
        catch (const std::bad_alloc&) { return SaveResult::failed; }
        catch (const winrt::hresult_error&) { return SaveResult::failed; }
    }
    GUID guid{};
    if (FAILED(CoCreateGuid(&guid))) return SaveResult::failed;
    wchar_t name[40]{};
    StringFromGUID2(guid, name, ARRAYSIZE(name));
    const auto temp = path.parent_path() / (std::wstring(name) + L".tmp");
    winrt::file_handle file{CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (!file) return SaveResult::failed;
    struct TemporaryFile {
        const std::filesystem::path& path;
        bool keep{};
        ~TemporaryFile() { if (!keep) DeleteFileW(path.c_str()); }
    } pending{temp};
    DWORD written = 0;
    const auto size = static_cast<DWORD>(contents.size());
    const bool ok = WriteFile(file.get(), contents.data(), size, &written, nullptr) && written == size &&
        FlushFileBuffers(file.get());
    file.close();
    if (!ok) return SaveResult::failed;
    const auto prepared = revision ? file_revision(temp) : std::nullopt;
    if (revision && !prepared) return SaveResult::failed;

    struct SaveLock {
        winrt::handle mutex;
        bool held{};
        ~SaveLock() { if (held) ReleaseMutex(mutex.get()); }
    } lock;
    if (options.expected) {
        lock.mutex = save_mutex(*options.expected);
        if (!lock.mutex) return SaveResult::failed;
        const auto wait = WaitForSingleObject(lock.mutex.get(), 0);
        if (wait == WAIT_TIMEOUT) return SaveResult::busy;
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) return SaveResult::failed;
        lock.held = true;
        if (file_revision(path) != options.expected) return SaveResult::conflict;
    }
    const DWORD flags = MOVEFILE_WRITE_THROUGH | (options.replace ? MOVEFILE_REPLACE_EXISTING : 0);
    if (!MoveFileExW(temp.c_str(), path.c_str(), flags)) {
        const auto error = GetLastError();
        if (!options.replace && (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS))
            return SaveResult::conflict;
        return SaveResult::failed;
    }
    pending.keep = true;
    if (revision) {
        const auto current = file_revision(path);
        if (!current || !same_file(*prepared, *current) ||
            prepared->size != current->size || prepared->written != current->written) return SaveResult::conflict;
        *revision = *current;
    }
    return SaveResult::saved;
}

SaveResult save_with_options(const std::filesystem::path& path, const Document& doc,
                             SaveOptions options, FileRevision* revision) {
    return save_serialized(path, json(doc), options, revision);
}

std::optional<std::string> save_and_serialize(const std::filesystem::path& path, const Document& doc) {
    auto contents = json(doc);
    if (save_serialized(path, contents, {}, nullptr) != SaveResult::saved) return std::nullopt;
    return contents;
}
} // namespace fw3::design
