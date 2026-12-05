#include "design.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <windows.h>
#include <objbase.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>

namespace fw3::design {
namespace {
constexpr double maxCoordinate = 1000000;
constexpr double minExtent = 2;
constexpr double coordinateTolerance = 1e-9;
constexpr unsigned maxFileBytes = 4 * 1024 * 1024;
constexpr std::array<std::string_view, 5> names{"line", "triangle", "quadrilateral", "ellipse", "compound"};

bool coordinate(double value) { return std::abs(value) <= maxCoordinate; }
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

void write_bounds(std::ostream& out, Bounds bounds) {
    out << "{\"left\": " << bounds.left << ", \"top\": " << bounds.top
        << ", \"right\": " << bounds.right << ", \"bottom\": " << bounds.bottom << "}";
}

Bounds normalization_frame(const Document& doc) {
    if (doc.shapes.empty() && !doc.guides) return {0, 0, 1, 1};
    auto frame = doc.guides ? doc.guides->reference : bounds(doc.shapes.front());
    for (const auto& shape : doc.shapes) {
        const auto b = bounds(shape);
        frame.left = std::min(frame.left, b.left);
        frame.top = std::min(frame.top, b.top);
        frame.right = std::max(frame.right, b.right);
        frame.bottom = std::max(frame.bottom, b.bottom);
    }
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

std::string color_text(std::uint32_t argb) {
    const bool opaque = (argb >> 24) == 0xff;
    auto value = opaque ? (argb & 0xffffff) : (argb << 8) | (argb >> 24);
    std::string hex(opaque ? 7 : 9, '#');
    for (auto i = hex.size() - 1; i > 0; --i, value >>= 4) hex[i] = "0123456789ABCDEF"[value & 15];
    return hex;
}
}

std::string_view name(Kind kind) { return names[static_cast<int>(kind)]; }

std::optional<Kind> parse_kind(std::string_view value) {
    const auto found = std::find(names.begin(), names.end(), value);
    if (found == names.end()) return {};
    return static_cast<Kind>(found - names.begin());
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

int anchor_count(Kind kind) { return kind == Kind::ellipse || kind == Kind::compound ? 4 : point_count(kind); }

Point anchor(const Shape& shape, int index) {
    if (shape.kind == Kind::compound) {
        const auto a = shape.points[0], b = shape.points[1];
        return std::array<Point, 4>{{a, {b.x, a.y}, b, {a.x, b.y}}}[index];
    }
    if (shape.kind != Kind::ellipse) return shape.points[index];
    const auto b = bounds(shape);
    const double x = (b.left + b.right) / 2, y = (b.top + b.bottom) / 2;
    return std::array<Point, 4>{{{b.left, y}, {x, b.top}, {b.right, y}, {x, b.bottom}}}[index];
}

Bounds bounds(const Shape& shape) {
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
    case Kind::ellipse: case Kind::compound:
        result.points = {p, Point{right, bottom}};
        break;
    }
    return result;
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

bool valid(const Shape& shape) {
    if (!gap_valid(shape.radius) || (shape.radius && !is_polygon(shape.kind)) ||
        (shape.kind == Kind::line && shape.fillColor)) return false;
    for (int i = 0; i < point_count(shape.kind); ++i)
        if (!coordinate(shape.points[i].x) || !coordinate(shape.points[i].y)) return false;
    if (shape.kind == Kind::compound)
        return shape.contours && shape.points[0].x < shape.points[1].x && shape.points[0].y < shape.points[1].y;
    if (shape.kind != Kind::ellipse) return true;
    return has_extent({shape.points[0].x, shape.points[0].y, shape.points[1].x, shape.points[1].y});
}

bool set_guides(Document& doc, const Shape& shape, int horizontalGap, int verticalGap) {
    const auto b = bounds(shape);
    if (shape.kind != Kind::quadrilateral || !valid_reference(b) ||
        !gap_valid(horizontalGap) || !gap_valid(verticalGap)) return false;
    doc.guides = Guides{b, horizontalGap, verticalGap};
    return true;
}

void move(Shape& shape, Point delta) {
    for (int i = 0; i < point_count(shape.kind); ++i) {
        shape.points[i].x += delta.x;
        shape.points[i].y += delta.y;
    }
}

bool resize(Shape& shape, bool vertical, double change) {
    const auto axis = vertical ? &Point::y : &Point::x;
    const auto b = bounds(shape);
    const double start = vertical ? b.top : b.left;
    const double span = (vertical ? b.bottom : b.right) - start;
    double nextSpan = span + change;
    const double minimum = shape.kind == Kind::ellipse ? minExtent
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

void move_handle(Shape& shape, int index, Point to) {
    if (shape.kind == Kind::compound) {
        auto& a = shape.points[0];
        auto& b = shape.points[1];
        const auto minWidth = std::min(b.x - a.x, 1.0), minHeight = std::min(b.y - a.y, 1.0);
        if (index == 0 || index == 3) a.x = std::min(to.x, b.x - minWidth);
        else b.x = std::max(to.x, a.x + minWidth);
        if (index == 0 || index == 1) a.y = std::min(to.y, b.y - minHeight);
        else b.y = std::max(to.y, a.y + minHeight);
        return;
    }
    if (shape.kind != Kind::ellipse) {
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
                                   Point point, DragAxis axis, double tolerance) {
    std::optional<Point> nearest;
    double distance = HUGE_VAL;
    const auto consider = [&](Point candidate) {
        if (axis == DragAxis::horizontal) candidate.y = point.y;
        if (axis == DragAxis::vertical) candidate.x = point.x;
        const auto dx = std::abs(candidate.x - point.x), dy = std::abs(candidate.y - point.y);
        const double squared = dx * dx + dy * dy;
        if (dx <= tolerance && dy <= tolerance && squared < distance) {
            nearest = candidate;
            distance = squared;
        }
    };
    if (guides) {
        const auto b = guides->reference;
        consider({nearest_guide(point.x, b.left, b.right - b.left, guides->verticalGap),
                  nearest_guide(point.y, b.top, b.bottom - b.top, guides->horizontalGap)});
    }
    if (internal) {
        const auto b = *internal;
        const Point center{(b.left + b.right) / 2, (b.top + b.bottom) / 2};
        const bool nearVertical = axis != DragAxis::vertical && point.y >= b.top && point.y <= b.bottom &&
                                  std::abs(point.x - center.x) <= tolerance;
        const bool nearHorizontal = axis != DragAxis::horizontal && point.x >= b.left && point.x <= b.right &&
                                    std::abs(point.y - center.y) <= tolerance;
        if (nearVertical || nearHorizontal)
            consider({nearVertical ? center.x : point.x, nearHorizontal ? center.y : point.y});
    }
    return nearest;
}

std::optional<Point> snap_handle(Shape& shape, int index, const std::optional<Guides>& guides,
                                 DragAxis axis, double tolerance, std::optional<Bounds> internal) {
    const auto current = anchor(shape, index);
    const auto target = snap_to_guides(guides, internal, current, axis, tolerance);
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
    if (!apply(*target)) {
        if (!internal || shape.kind != Kind::ellipse || axis != DragAxis::free) return {};
        // A cardinal ellipse handle can use the reachable centerline when it cannot reach the crossing.
        const auto permitted = index % 2 == 0 ? DragAxis::horizontal : DragAxis::vertical;
        const auto projected = snap_to_guides({}, internal, current, permitted, tolerance);
        if (!projected || !apply(*projected)) return {};
    }
    return snap_to_guides(guides, internal, anchor(shape, index), DragAxis::free, roundingTolerance);
}

std::string json(const Document& doc) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    const bool normalized = doc.coordinates == CoordinateMode::normalized;
    const bool compound = std::ranges::any_of(doc.shapes, [](const auto& shape) { return shape.kind == Kind::compound; });
    const bool styled = !normalized && !compound && std::ranges::any_of(doc.shapes, [](const auto& shape) {
        return shape.fillColor.has_value() || shape.strokeColor.has_value();
    });
    const auto frame = normalized ? normalization_frame(doc) : Bounds{};
    const auto encode = [&](Point p) {
        if (!normalized) return p;
        return Point{(p.x - frame.left) / (frame.right - frame.left),
                     (p.y - frame.top) / (frame.bottom - frame.top)};
    };
    const auto version = compound ? 3 : normalized || styled ? 2 : 1;
    out << std::setprecision(17) << "{\n  \"format\": \"FW3 Design\",\n  \"version\": " << version
        << ",\n  \"coordinates\": {";
    if (normalized) {
        out << "\"mode\": \"normalized\", \"unit\": \"ratio (0 to 1)\", \"lengthUnit\": \"DIP (1/96 inch)\","
               " \"origin\": \"reference bounds top left\", \"referenceBoundsDip\": ";
        write_bounds(out, frame);
    } else {
        out << "\"mode\": \"absolute\", \"unit\": \"DIP (1/96 inch)\", \"origin\": \"canvas top left\"";
    }
    out << ", \"positiveX\": \"right\", \"positiveY\": \"down\"},"
           "\n  \"stackingOrder\": \"back to front\",\n  \"shapes\": [";
    for (std::size_t i = 0; i < doc.shapes.size(); ++i) {
        const auto& shape = doc.shapes[i];
        out << (i ? ",\n" : "\n") << "    {\"type\": \"" << name(shape.kind) << "\"";
        if (shape.fillColor) out << ", \"fillColor\": \"" << color_text(*shape.fillColor) << "\"";
        if (shape.strokeColor) out << ", \"strokeColor\": \"" << color_text(*shape.strokeColor) << "\"";
        if (shape.kind == Kind::compound) {
            out << ", \"fillRule\": \"even-odd\", \"contours\": [";
            bool firstContour = true;
            for (const auto& contour : *shape.contours) {
                out << (firstContour ? "[" : ", [");
                firstContour = false;
                bool firstPoint = true;
                for (const auto point : contour) {
                    const auto p = encode(contour_point(shape, point));
                    out << (firstPoint ? "[" : ", [") << p.x << ", " << p.y << "]";
                    firstPoint = false;
                }
                out << "]";
            }
            out << "]}";
            continue;
        }
        if (shape.kind == Kind::ellipse) {
            out << ", \"bounds\": ";
            write_bounds(out, transform_bounds(bounds(shape), encode));
            out << "}";
            continue;
        }
        if (is_polygon(shape.kind))
            out << ", \"cornerRounding\": " << shape.radius << ", \"vertices\": [";
        else
            out << ", \"endpoints\": [";
        for (int j = 0; j < point_count(shape.kind); ++j) {
            const auto p = encode(shape.points[j]);
            out << (j ? ", [" : "[") << p.x << ", " << p.y << "]";
        }
        out << "]}";
    }
    out << (doc.shapes.empty() ? "" : "\n  ") << "],\n  \"guides\": ";
    if (doc.guides) {
        const auto& g = *doc.guides;
        out << "{\"referenceBounds\": ";
        write_bounds(out, transform_bounds(g.reference, encode));
        out << ", \"xGapBetweenColumns\": " << g.verticalGap << ", \"yGapBetweenRows\": " << g.horizontalGap
            << ", \"repeat\": \"both directions along each axis\"}";
    } else {
        out << "null";
    }
    return out.str() + "\n}\n";
}

bool load(const std::filesystem::path& path, Document& doc) {
    std::ifstream in(path, std::ios::binary);
    return in && read(in, doc);
}

bool read(std::istream& input, Document& doc) {
    using namespace winrt::Windows::Data::Json;
    std::string contents;
    char chunk[8192];
    do {
        input.read(chunk, sizeof(chunk));
        contents.append(chunk, static_cast<std::size_t>(input.gcount()));
        if (contents.size() > maxFileBytes) return false;
    } while (input);
    if (input.bad() || !input.eof() || contents.empty()) return false;
    if (contents.starts_with("\xEF\xBB\xBF")) contents.erase(0, 3);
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
        const auto root = JsonObject::Parse(winrt::to_hstring(contents));
        const auto version = root.GetNamedNumber(L"version");
        if (root.GetNamedString(L"format") != L"FW3 Design" || (version != 1 && version != 2 && version != 3)) return false;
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
        loaded.coordinates = normalized ? CoordinateMode::normalized : CoordinateMode::absolute;
        const auto shapes = root.GetNamedArray(L"shapes");
        if (shapes.Size() > maxShapes) return false;
        loaded.shapes.reserve(shapes.Size());
        for (const auto& entry : shapes) {
            const auto item = entry.GetObject();
            const auto kind = parse_kind(winrt::to_string(item.GetNamedString(L"type")));
            if (!kind) return false;
            Shape shape{*kind};
            if (*kind == Kind::compound) {
                if (version != 3 || item.GetNamedString(L"fillRule", L"even-odd") != L"even-odd") return false;
                Contours outline;
                std::size_t total = 0;
                for (const auto& figure : item.GetNamedArray(L"contours")) {
                    const auto list = figure.GetArray();
                    total += list.Size();
                    if (list.Size() < 3 || total > maxContourPoints) return false;
                    auto& contour = outline.emplace_back();
                    contour.reserve(list.Size());
                    for (const auto& vertex : list) {
                        const auto pair = vertex.GetArray();
                        if (pair.Size() != 2) return false;
                        contour.push_back(decode({pair.GetNumberAt(0), pair.GetNumberAt(1)}));
                    }
                }
                auto merged = make_compound(std::move(outline));
                if (!merged) return false;
                shape = std::move(*merged);
            } else if (*kind == Kind::ellipse) {
                const auto b = transform_bounds(read_bounds(item.GetNamedObject(L"bounds")), decode);
                shape.points = {Point{b.left, b.top}, Point{b.right, b.bottom}};
            } else {
                const bool polygon = is_polygon(*kind);
                if (polygon) shape.radius = parse_gap(item.GetNamedNumber(L"cornerRounding", 0));
                const auto points = item.GetNamedArray(polygon ? L"vertices" : L"endpoints");
                if (points.Size() != static_cast<unsigned>(point_count(*kind))) return false;
                for (unsigned i = 0; i < points.Size(); ++i) {
                    const auto pair = points.GetArrayAt(i);
                    if (pair.Size() != 2) return false;
                    shape.points[i] = decode({pair.GetNumberAt(0), pair.GetNumberAt(1)});
                }
            }
            shape.fillColor = read_color(item, L"fillColor");
            shape.strokeColor = read_color(item, L"strokeColor");
            if (!valid(shape)) return false;
            loaded.shapes.push_back(shape);
        }
        const auto guides = root.GetNamedValue(L"guides", JsonValue::CreateNullValue());
        if (guides.ValueType() != JsonValueType::Null) {
            const auto g = guides.GetObject();
            const auto reference = transform_bounds(read_bounds(g.GetNamedObject(L"referenceBounds")), decode);
            if (!valid_reference(reference)) return false;
            loaded.guides = Guides{reference, parse_gap(g.GetNamedNumber(L"yGapBetweenRows")),
                                   parse_gap(g.GetNamedNumber(L"xGapBetweenColumns"))};
        }
        doc = std::move(loaded);
        return true;
    } catch (const winrt::hresult_error&) {
        return false;
    }
}

bool save(const std::filesystem::path& path, const Document& doc) {
    const auto contents = json(doc);
    if (contents.size() > maxFileBytes) return false;
    GUID guid{};
    if (FAILED(CoCreateGuid(&guid))) return false;
    wchar_t name[40]{};
    StringFromGUID2(guid, name, ARRAYSIZE(name));
    const auto temp = path.parent_path() / (std::wstring(name) + L".tmp");
    const HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const auto size = static_cast<DWORD>(contents.size());
    const bool ok = WriteFile(file, contents.data(), size, &written, nullptr) && written == size && FlushFileBuffers(file);
    CloseHandle(file);
    if (ok && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(temp.c_str());
    return false;
}
} // namespace fw3::design
