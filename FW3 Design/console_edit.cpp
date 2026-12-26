#include "console_edit.hpp"
#include "connectors.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>
#include <unordered_map>
#include <winrt/base.h>

namespace fw3::design {
Point PlacementChoice::ball_center(Point center, int index) const {
    const double angle = 2 * std::numbers::pi * index / count;
    const double pitch = (inner + ball) / 2;
    return {center.x + pitch * std::sin(angle), center.y - pitch * std::cos(angle)};
}

namespace {
using Token = std::wstring_view;

std::optional<int> angle(Token token) {
    const bool negative = token.starts_with(L'-');
    if (negative || token.starts_with(L'+')) token.remove_prefix(1);
    if (token.empty()) return {};
    int degrees = 0;
    for (const auto ch : token) {
        if (ch < L'0' || ch > L'9') return {};
        degrees = (degrees * 10 + ch - L'0') % 360;
    }
    return negative ? -degrees : degrees;
}

std::optional<int> integer(Token token) {
    if (token.empty()) return {};
    int value = 0;
    for (const auto ch : token) {
        if (ch < L'0' || ch > L'9' || value > maxGap / 10) return {};
        value = value * 10 + (ch - L'0');
    }
    return value;
}

std::optional<int> percentage(Token token) {
    if (token.ends_with(L'%')) token.remove_suffix(1);
    const auto value = integer(token);
    if (!value || *value > 100) return {};
    return value;
}

std::uint32_t channel(int percent) {
    return (percent * 255 + 50) / 100;
}

std::optional<std::uint32_t> color(std::span<const Token> parts, int transparency) {
    if (parts.size() == 4) {
        const auto t = percentage(parts.back());
        if (!t) return {};
        transparency = *t;
        parts = parts.first(3);
    }
    std::uint32_t argb = channel(100 - transparency);
    if (parts.size() == 3) {
        for (const auto part : parts) {
            const auto value = percentage(part);
            if (!value) return {};
            argb = (argb << 8) | channel(*value);
        }
        return argb;
    }
    if (parts.size() != 1) return {};
    const auto token = parts.front();
    // An absent fill/stroke selects the theme color. Explicit zero is transparent.
    if (token == L"n") return 0u;
    if (token.empty()) return {};
    std::array<size_t, 3> counts{};
    for (const auto ch : token) {
        switch (ch) {
        case L'r': ++counts[0]; break;
        case L'g': ++counts[1]; break;
        case L'b': ++counts[2]; break;
        default: return {};
        }
    }
    const auto peak = std::ranges::max(counts);
    for (const auto count : counts)
        argb = (argb << 8) | static_cast<std::uint32_t>(std::lround(255.0 * count / peak));
    return argb;
}

bool set_transparency(Shape& shape, Token part, int value) {
    const auto set = [value](int& target) {
        if (target == value) return false;
        target = value;
        return true;
    };
    const auto recolor = [alpha = channel(100 - value) << 24](std::uint32_t& color) {
        const auto next = (color & 0xffffffu) | alpha;
        if (color == next) return false;
        color = next;
        return true;
    };
    if (part.empty()) return set(shape.transparency);
    if (part == L"n") {
        auto& effect = *shape.neon;
        return effect.color ? recolor(*effect.color) : set(effect.autoTransparency);
    }
    const bool fill = part == L"f";
    auto& color = fill ? shape.fillColor : shape.strokeColor;
    if (!color || (fill && shape.image))
        return set(fill ? shape.fillTransparency : shape.strokeTransparency);
    auto& gradient = fill ? shape.fillGradient : shape.strokeGradient;
    const bool changed = recolor(*color);
    return (gradient && recolor(gradient->endColor)) || changed;
}

struct Dimension {
    double value{};
    bool percent{};

    double resolve(double current) const {
        if (!percent) return value;
        if (value == 100) return current;
        return std::floor(current * value / 100);
    }
};

bool parse_dimension(Token token, Dimension& dimension) {
    dimension.percent = token.ends_with(L'%');
    if (dimension.percent) token.remove_suffix(1);
    if (token.empty() || token.find_first_not_of(L"0123456789.") != Token::npos) return false;
    const auto digits = winrt::to_string(token);
    const auto end = digits.data() + digits.size();
    const auto result = std::from_chars(digits.data(), end, dimension.value, std::chars_format::fixed);
    return result.ec == std::errc{} && result.ptr == end && dimension.value > 0;
}

std::vector<Token> tokenize(Token line) {
    std::vector<Token> args;
    while (!line.empty()) {
        const auto start = line.find_first_not_of(L" \t,");
        if (start == Token::npos) break;
        line.remove_prefix(start);
        if (line.starts_with(L"//")) break;
        const auto token = line.substr(0, line.find_first_of(L" \t,"));
        args.push_back(token);
        line.remove_prefix(token.size());
    }
    return args;
}

ConsoleStatus parse_style(std::span<const Token> args, StylePatch& patch) {
    if (args.front() == L"dash") {
        if (args.size() != 2) return ConsoleStatus::syntax;
        const auto it = std::ranges::find(strokeKeys, winrt::to_string(args[1]));
        if (it == strokeKeys.end()) return ConsoleStatus::syntax;
        patch.strokeStyle = static_cast<StrokeStyle>(it - strokeKeys.begin());
        return ConsoleStatus::ready;
    }
    const auto cmd = args.front();
    if (cmd == L"p") {
        if (args.size() == 2 && args[1] == L"off") {
            patch.pattern.emplace(std::nullopt);
            return ConsoleStatus::ready;
        }
        if (args.size() < 2 || args.size() > 4) return ConsoleStatus::pattern;
        const auto key = winrt::to_string(args[1]);
        const auto it = std::ranges::find(patternKeys, key);
        if (it == patternKeys.end()) return ConsoleStatus::pattern;
        FillPattern pattern{static_cast<PatternKind>(it - patternKeys.begin())};
        if (args.size() >= 3) pattern.spacing = integer(args[2]).value_or(0);
        if (pattern.spacing < minPatternSpacing || pattern.spacing > 128) return ConsoleStatus::pattern;
        if (args.size() == 4) {
            const auto color = parse_color(winrt::to_string(args[3]));
            if (!color) return ConsoleStatus::pattern;
            pattern.color = *color;
        }
        patch.pattern.emplace(pattern);
        return ConsoleStatus::ready;
    }
    if (cmd == L"r") {
        if (args.size() != 2) return ConsoleStatus::radius;
        patch.radius = integer(args[1]);
        if (!patch.radius || *patch.radius > maxGap) return ConsoleStatus::radius;
        return ConsoleStatus::ready;
    }
    const bool stroke = cmd == L"i" || cmd == L"ig";
    const bool gradient = cmd == L"fg" || cmd == L"ig";
    if (!stroke && !gradient && cmd != L"f" && cmd != L"n") return ConsoleStatus::syntax;
    args = args.subspan(1);
    const auto numeric = [](Token t) { return t.front() >= L'0' && t.front() <= L'9'; };
    // Four numbers are always a complete color. A leading width adds a fifth.
    const bool numericColors = gradient ? args.size() >= 6 : args.size() >= 3 && numeric(args[0]) && numeric(args[1]);
    const bool hasWidth = !args.empty() && (numeric(args.front()) || args.front().starts_with(L'.')) &&
        (args.front().find_first_not_of(L"0123456789") != Token::npos ||
         !numericColors || (gradient ? !numeric(args[1]) || args.size() == 9 : args.size() == 5));
    if (stroke && hasWidth) {
        const auto width = parse_stroke_width(args.front());
        if (!width) return ConsoleStatus::stroke;
        patch.strokeWidth.emplace(*width);
        args = args.subspan(1);
        if (!gradient && args.empty()) return ConsoleStatus::ready;
    }

    if (gradient && args.size() == 1 && args.front() == L"n") {
        (stroke ? patch.stroke : patch.fill).emplace(0u);
        return ConsoleStatus::ready;
    }
    int transparency = 0;
    // A lone r is red unless two more colors follow it.
    auto direction = GradientDirection::leftToRight;
    if (gradient && (numericColors ? !numeric(args.front()) : args.size() >= 3 && !numeric(args[2]))) {
        const auto token = args.front();
        args = args.subspan(1);
        if (token == L"r") direction = GradientDirection::rightToLeft;
        else if (token == L"c") direction = GradientDirection::centerOut;
        else if (token == L"o") direction = GradientDirection::outsideIn;
        else if (token != L"l") return ConsoleStatus::syntax;
    }
    const size_t count = gradient ? 2 : 1;
    const size_t channels = !numericColors ? 1 : args.size() == 4 * count ? 4 : 3;
    if (args.size() == channels * count + 1) {
        const auto value = percentage(args.back());
        if (!value) return ConsoleStatus::transparency;
        transparency = *value;
        args = args.first(args.size() - 1);
    }
    if (args.size() != channels * count) return ConsoleStatus::syntax;
    const auto start = color(args.first(channels), transparency);
    if (!start) return ConsoleStatus::color;
    if (cmd == L"n") {
        if (args.front() == L"n") patch.neon.emplace(std::nullopt);
        else {
            NeonEffect effect;
            effect.color = start;
            patch.neon.emplace(effect);
        }
    } else {
        (stroke ? patch.stroke : patch.fill).emplace(start);
        if (gradient) {
            const auto end = color(args.subspan(channels), transparency);
            if (!end) return ConsoleStatus::color;
            (stroke ? patch.strokeGradient : patch.fillGradient) = Gradient{direction, *end};
        }
    }
    return ConsoleStatus::ready;
}
std::optional<Magnet> arrow_side(wchar_t side) {
    switch (side) {
    case L'u': return Magnet::top;
    case L'd': return Magnet::bottom;
    case L'l': return Magnet::left;
    case L'r': return Magnet::right;
    default: return {};
    }
}

ConsoleChanges prepare_arrows(const Document& doc, std::span<const int> order,
                              std::vector<int> sorted, Token spec) {
    if (spec.size() < 2) return {ConsoleStatus::arrowSyntax};
    const auto start = arrow_side(spec[spec.size() - 2]);
    const auto end = arrow_side(spec.back());
    if (!start || !end) return {ConsoleStatus::arrowSyntax};
    spec.remove_suffix(2);
    const double width = spec.empty() ? 1 : parse_stroke_width(spec).value_or(-1);
    if (width < 0 || width > maxStrokeWidth) return {ConsoleStatus::stroke};
    if (order.size() < 2) return {ConsoleStatus::arrowSelection};
    if (doc.shapes.size() + order.size() - 1 > maxShapes) return {ConsoleStatus::shapeLimit};

    // History uses layer order. The first click determines the source independently.
    ConsoleChanges changes{ConsoleStatus::ready};
    changes.indices = std::move(sorted);
    changes.shapes.reserve(order.size());
    changes.additions.reserve(order.size() - 1);
    for (const int index : changes.indices) {
        const auto& shape = doc.shapes[index];
        if (shape.locked) return {ConsoleStatus::locked};
        if (!can_attach(shape.kind)) return {ConsoleStatus::arrowSelection};
        changes.shapes.push_back(shape);
    }
    const auto target = [&](int index) {
        const auto it = std::ranges::lower_bound(changes.indices, index);
        return &changes.shapes[it - changes.indices.begin()];
    };
    auto* source = target(order.front());
    for (const int index : order.subspan(1)) {
        auto& arrow = changes.additions.emplace_back(make_connector({}, {}));
        arrow.strokeWidth = width;
        set_connector_end(arrow, 0, {}, source, *start);
        set_connector_end(arrow, 1, {}, target(index), *end);
    }
    return changes;
}
ConsoleChanges prepare_text(const Document& doc, std::span<const int> indices, std::span<const Token> args) {
    if (args.empty() || args.size() > 3) return {ConsoleStatus::textStyle};
    std::optional<int> size, column, row;
    for (const auto arg : args) {
        if (arg == L"l" || arg == L"w" || arg == L"r") {
            if (column) return {ConsoleStatus::textStyle};
            column = arg == L"l" ? 0 : arg == L"w" ? 1 : 2;
        } else if (arg == L"u" || arg == L"h" || arg == L"d") {
            if (row) return {ConsoleStatus::textStyle};
            row = arg == L"u" ? 0 : arg == L"h" ? 1 : 2;
        } else {
            if (size) return {ConsoleStatus::textStyle};
            size = integer(arg);
            if (!size || *size < 1 || *size > maxTextSize) return {ConsoleStatus::textStyle};
        }
    }
    if (indices.empty()) return {ConsoleStatus::noSelection};
    ConsoleChanges changes{ConsoleStatus::unsupported};
    for (const auto index : indices) {
        const auto& shape = doc.shapes[index];
        if (!has_fill(shape.kind)) continue;
        if (shape.locked) return {ConsoleStatus::locked};
        if (changes.status == ConsoleStatus::unsupported) changes.status = ConsoleStatus::unchanged;
        const auto placement = static_cast<TextPlacement>(3 * row.value_or(textRow(shape.textPlacement)) +
                                                          column.value_or(textColumn(shape.textPlacement)));
        const int nextSize = size.value_or(shape.textSize);
        if (placement == shape.textPlacement && nextSize == shape.textSize) continue;
        changes.indices.push_back(index);
        auto& next = changes.shapes.emplace_back(shape);
        next.textSize = nextSize;
        next.textPlacement = placement;
        changes.status = ConsoleStatus::ready;
    }
    return changes;
}

ConsoleChanges prepare_bearing(const Document& doc, std::span<const int> indices, std::span<const Token> args) {
    if (indices.size() != 2) return {ConsoleStatus::bearingSelection};
    for (const int index : indices) {
        const auto& shape = doc.shapes[index];
        if (shape.locked) return {ConsoleStatus::locked};
        const auto b = frame_bounds(shape);
        if (shape.kind != Kind::ellipse || std::abs((b.right-b.left) - (b.bottom-b.top)) > 1e-6)
            return {ConsoleStatus::bearingSelection};
    }
    int outer = indices[0], inner = indices[1];
    auto a = frame_bounds(doc.shapes[outer]), b = frame_bounds(doc.shapes[inner]);
    if (a.right-a.left < b.right-b.left) {
        std::swap(a, b);
        std::swap(outer, inner);
    }
    const double diameter = a.right-a.left, current = b.right-b.left;
    const Point center{(a.left+a.right)/2, (a.top+a.bottom)/2};
    const double offset = std::hypot((b.left+b.right)/2-center.x, (b.top+b.bottom)/2-center.y);
    if (current >= diameter || 2*offset + current > diameter + 1e-6) return {ConsoleStatus::bearingSelection};
    const int requested = args.size() == 2 ? integer(args[1]).value_or(0) : 0;
    if (args.size() > 2 || (args.size() == 2 && requested < 3)) return {ConsoleStatus::bearingCount};
    const int available = static_cast<int>(maxShapes - doc.shapes.size());
    if (available < 3 || requested > available) return {ConsoleStatus::shapeLimit};
    ConsoleChanges changes{ConsoleStatus::placementChoices};
    double best = diameter;
    for (int n = requested ? requested : 3; n <= available; ++n) {
        // The chord between adjacent centers equals the ball diameter.
        const double sine = std::sin(std::numbers::pi / n);
        const double ball = diameter * sine / (1 + sine);
        if (ball < 2) break;
        const double hole = diameter - 2 * ball;
        if (hole >= 2) {
            const double difference = std::abs(hole - current);
            if (difference < best) {
                best = difference;
                changes.recommended = static_cast<int>(changes.choices.size());
            }
            changes.choices.push_back({n, hole, ball});
        }
        if (requested) break;
    }
    if (changes.choices.empty()) return {ConsoleStatus::bearingCount};
    if (!requested) return changes;
    const auto choice = changes.choices.front();
    changes.indices.push_back(inner);
    auto& resized = changes.shapes.emplace_back(doc.shapes[inner]);
    if (!set_bounds(resized, {center.x-choice.inner/2, center.y-choice.inner/2}, {choice.inner, choice.inner}))
        return {ConsoleStatus::bearingCount};
    changes.additions.reserve(requested);
    for (int i = 0; i < requested; ++i) {
        const auto p = choice.ball_center(center, i);
        auto ball = make_primitive(Kind::ellipse, {p.x-choice.ball/2, p.y-choice.ball/2}, choice.ball);
        if (!valid(ball)) return {ConsoleStatus::bearingCount};
        changes.additions.push_back(std::move(ball));
    }
    changes.status = ConsoleStatus::ready;
    return changes;
}

ConsoleChanges prepare_tread(const Document& doc, std::span<const int> indices, std::span<const Token> args) {
    if (indices.size() != 1) return {ConsoleStatus::treadSelection};
    const auto& shape = doc.shapes[indices.front()];
    if (shape.locked) return {ConsoleStatus::locked};
    if (!has_fill(shape.kind)) return {ConsoleStatus::treadSelection};
    if (doc.shapes.size() >= maxShapes) return {ConsoleStatus::shapeLimit};
    const auto b = frame_bounds(shape);
    const bool notched = args.size() > 1 && args[1] == L"n";
    if (notched) args = args.subspan(1);
    const int n = args.size() > 1 ? integer(args[1]).value_or(0) : 0;
    const double thickness = args.size() > 2 ? integer(args[2]).value_or(0)
        : std::max(1., std::round(std::min(b.right-b.left, b.bottom-b.top) * .055));
    const int gap = args.size() > 3 ? percentage(args[3]).value_or(0) : (notched ? 8 : 15);
    if (args.size() > 4 || (args.size() > 1 && (n < 3 || n > 512)) ||
        thickness < 1 || thickness > maxGap || gap < 1 || gap > 99) return {ConsoleStatus::treadSyntax};
    ConsoleChanges changes{ConsoleStatus::placementChoices};
    changes.tread = tread_path(shape, thickness, gap/100.);
    if (!changes.tread) return {ConsoleStatus::treadGeometry};
    changes.tread->notched = notched;
    for (int count = n ? n : 3; count <= (n ? n : 512); ++count) {
        const double pitch = changes.tread->length/count;
        const double space = pitch * changes.tread->gapFraction;
        if (pitch-space < 1 || space < .05) break;
        if (count <= 24) changes.recommended = static_cast<int>(changes.choices.size());
        changes.choices.push_back({count, 0, 0, pitch-space, space});
    }
    if (changes.choices.empty()) return {ConsoleStatus::treadGeometry};
    if (!n) return changes;
    auto blocks = make_tread(*changes.tread, n);
    if (!blocks || !valid(*blocks)) return {ConsoleStatus::treadGeometry};
    changes.additions.push_back(std::move(*blocks));
    changes.status = ConsoleStatus::ready;
    return changes;
}

ConsoleChanges prepare_alignment(const Document& doc, std::span<const int> indices, Token direction, int firstSelected) {
    Arrangement mode;
    if (direction == L"h") mode = Arrangement::distributeY;
    else if (direction == L"w") mode = Arrangement::distributeX;
    else if (direction == L"hc") mode = Arrangement::middle;
    else if (direction == L"wc") mode = Arrangement::center;
    else if (direction == L"l") mode = Arrangement::left;
    else if (direction == L"r") mode = Arrangement::right;
    else if (direction == L"u") mode = Arrangement::top;
    else if (direction == L"d") mode = Arrangement::bottom;
    else return {ConsoleStatus::alignSyntax};
    for (const int i : indices)
        if (doc.shapes[i].locked) return {ConsoleStatus::locked};
    ArrangementUpdates updates;
    std::optional<int> reference;
    if (mode == Arrangement::middle || mode == Arrangement::center) reference = firstSelected;
    switch (prepare_arrangement(doc, indices, mode, updates, false, reference)) {
    case ArrangeResult::invalidSelection:
        return {mode == Arrangement::distributeX || mode == Arrangement::distributeY
            ? ConsoleStatus::spacingSelection : ConsoleStatus::alignSelection};
    case ArrangeResult::tooCrowded: return {ConsoleStatus::tooCrowded};
    case ArrangeResult::outsideCanvas: return {ConsoleStatus::outsideCanvas};
    case ArrangeResult::unchanged: return {ConsoleStatus::unchanged};
    case ArrangeResult::changed: break;
    }
    // History stores replacements in document order, not spatial order.
    std::ranges::sort(updates, {}, &ArrangementUpdates::value_type::first);
    ConsoleChanges changes{ConsoleStatus::ready};
    changes.indices.reserve(updates.size());
    changes.shapes.reserve(updates.size());
    for (const auto& [index, points] : updates) {
        changes.indices.push_back(index);
        changes.shapes.emplace_back(doc.shapes[index]).points = points;
    }
    return changes;
}

} // namespace

ConsoleChanges prepare_console_edit(const Document& doc, std::span<const int> selection, std::wstring_view line) {
    auto args = tokenize(line);
    if (args.empty()) return {ConsoleStatus::syntax};
    std::vector<int> sorted(selection.begin(), selection.end());
    std::ranges::sort(sorted);
    if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end()) return {ConsoleStatus::duplicate};
    if (args.front() == L"br") return prepare_bearing(doc, sorted, args);
    if (args.front() == L"bt") return prepare_tread(doc, sorted, args);
    if (args.front() == L"t") return prepare_text(doc, sorted, std::span{args}.subspan(1));
    if (args.front() == L"a") {
        if (args.size() != 2) return {ConsoleStatus::arrowSyntax};
        return prepare_arrows(doc, selection, std::move(sorted), args[1]);
    }
    if (args.front() == L"aa") {
        if (args.size() != 2) return {ConsoleStatus::alignSyntax};
        if (selection.empty()) return {ConsoleStatus::alignSelection};
        return prepare_alignment(doc, sorted, args[1], selection.front());
    }
    const bool sizing = args.front() == L"s";
    const bool transforming = args.front() == L"rr";
    std::optional<int> transparency;
    Token part;
    std::optional<int> degrees;
    Dimension width, height;
    StylePatch patch;
    if (args.front() == L"tr") {
        if (args.size() == 3) {
            part = args[1];
            if (part != L"f" && part != L"i" && part != L"n") return {ConsoleStatus::transparency};
        } else if (args.size() != 2) return {ConsoleStatus::transparency};
        transparency = percentage(args.back());
        if (!transparency) return {ConsoleStatus::transparency};
    } else if (transforming) {
        if (args.size() != 2) return {ConsoleStatus::rotation};
        if (args[1] != L"h" && args[1] != L"w") {
            degrees = angle(args[1]);
            if (!degrees) return {ConsoleStatus::rotation};
        }
    } else if (sizing) {
        if (args.size() != 3 || !parse_dimension(args[1], width) || !parse_dimension(args[2], height))
            return {ConsoleStatus::size};
    } else {
        const auto status = parse_style(args, patch);
        if (status != ConsoleStatus::ready) return {status};
    }
    if (selection.empty()) return {ConsoleStatus::noSelection};
    ConsoleChanges changes{ConsoleStatus::unchanged};
    if (sizing && has_group(doc, sorted)) {
        const auto members = expand_groups(doc, sorted);
        const auto b = selection_bounds(doc, members);
        const double w = b.right - b.left, h = b.bottom - b.top;
        if (!w && !h) return {ConsoleStatus::size};
        const double fx = width.percent ? width.value / 100 : w ? width.value / w : 1;
        const double fy = height.percent ? height.value / 100 : h ? height.value / h : 1;
        const double factor = !w || fx == 1 ? fy : !h || fy == 1 ? fx : std::min(fx, fy);
        if (factor == 1) return changes;
        const Point center{(b.left+b.right)/2, (b.top+b.bottom)/2};
        for (const int i : members) {
            if (doc.shapes[i].locked) return {ConsoleStatus::locked};
            if (!scale_uniform(changes.shapes.emplace_back(doc.shapes[i]), center, factor))
                return {ConsoleStatus::size};
            changes.indices.push_back(i);
        }
        changes.status = ConsoleStatus::ready;
        return changes;
    }
    // rr treats each group as one object. Compute pivots before changing any part.
    std::unordered_map<const Component*, Bounds> groupBounds;
    if (transforming && has_group(doc, sorted)) {
        sorted = expand_groups(doc, sorted);
        std::unordered_map<const Component*, std::vector<int>> groups;
        for (const int index : sorted)
            if (const auto& group = doc.shapes[index].component)
                groups[group.get()].push_back(index);
        for (const auto& [group, members] : groups)
            groupBounds.emplace(group, selection_bounds(doc, members));
    }
    bool applicable = false;
    for (const int index : sorted) {
        auto shape = doc.shapes[index];
        if (shape.locked) return {ConsoleStatus::locked};
        if ((sizing && shape.connector) || ((patch.fill || patch.pattern) && !has_fill(shape.kind)) ||
            (patch.radius && !has_rounding(shape.kind)) || (patch.neon && !supports_neon(shape.kind))) continue;
        if ((part == L"f" && !has_fill(shape.kind)) ||
            (part == L"i" && has_fill(shape.kind) && !shape.strokeColor && !shape.strokeWidth) ||
            (part == L"n" && !shape.neon)) continue;
        applicable = true;
        if (transparency) {
            if (!set_transparency(shape, part, *transparency)) continue;
        } else if (transforming) {
            if (degrees && !*degrees) continue;
            const auto b = shape.component ? groupBounds.at(shape.component.get()) : bounds(shape);
            const Point center{(b.left + b.right) / 2, (b.top + b.bottom) / 2};
            const bool ok = degrees ? rotate_about(shape, center, *degrees)
                                    : flip_about(shape, center, args[1] == L"w");
            if (!ok) return {ConsoleStatus::unsupported};
        } else if (sizing) {
            const auto frame = frame_bounds(shape);
            const double w = frame.right - frame.left, h = frame.bottom - frame.top;
            const double targetW = width.resolve(w), targetH = height.resolve(h);
            if (targetW == w && targetH == h) continue;
            if ((targetW != w && (targetW == 0 || !resize(shape, false, targetW - w))) ||
                (targetH != h && (targetH == 0 || !resize(shape, true, targetH - h))))
                return {ConsoleStatus::size};
        } else if (patch.neon && *patch.neon) {
            auto effect = shape.neon.value_or(NeonEffect{});
            effect.color = (*patch.neon)->color;
            effect.autoTransparency = 0;
            if (shape.neon == effect) continue;
            shape.neon = effect;
        } else if (!apply_style(shape, patch)) continue;
        changes.indices.push_back(index);
        changes.shapes.push_back(std::move(shape));
    }
    if (!changes.indices.empty()) changes.status = ConsoleStatus::ready;
    else if (!applicable) changes.status = ConsoleStatus::unsupported;
    return changes;
}

const wchar_t* console_status_text(ConsoleStatus status) {
    switch (status) {
    case ConsoleStatus::syntax: return L"명령과 인수를 확인하세요. a 2du · aa w · f rg · fg c rgb rb 50 · i 2 rgb 30 · ig 2 r b · n b · r 20 · rr 50 · s 100 100";
    case ConsoleStatus::alignSyntax: return L"aa 뒤에 간격(h, w), 첫 객체 기준 중심(hc, wc) 또는 맞출 변(l, r, u, d)을 입력하세요.";
    case ConsoleStatus::alignSelection: return L"위치를 맞출 객체나 묶음을 2개 이상 선택하세요.";
    case ConsoleStatus::spacingSelection: return L"간격을 맞출 객체나 묶음을 3개 이상 선택하세요.";
    case ConsoleStatus::tooCrowded: return L"겹치지 않게 간격을 맞출 공간이 부족합니다.";
    case ConsoleStatus::outsideCanvas: return L"정렬 후 위치가 캔버스 좌표 범위를 벗어납니다.";
    case ConsoleStatus::rotation: return L"rr 뒤에 정수 각도, h(상하 반전), w(좌우 반전)를 입력하세요.";
    case ConsoleStatus::radius: return L"모서리 둥글기는 0~10000 사이의 정수 DIP로 입력하세요. r 20";
    case ConsoleStatus::arrowSyntax: return L"출발 변과 도착 변을 붙여 쓰세요. a du · a 2du (u 위, d 아래, l 왼쪽, r 오른쪽)";
    case ConsoleStatus::arrowSelection: return L"출발 도형을 먼저 선택하고 도착 도형을 하나 이상 추가로 선택하세요. 화살표는 제외하세요.";
    case ConsoleStatus::shapeLimit: return L"문서에 추가할 수 있는 도형 수를 초과합니다.";
    case ConsoleStatus::bearingSelection: return L"바깥 원과 그 안의 작은 원을 하나씩 선택하세요. 타원은 사용할 수 없습니다.";
    case ConsoleStatus::treadSelection: return L"트레드를 배치할 원, 타원, 삼각형, 사각형 또는 합친 도형 하나를 선택하세요.";
    case ConsoleStatus::treadSyntax: return L"bt [n 홈형] [개수 3~512] [두께 1~10000 DIP] [틈 1~99%] · 예시 bt n 24 8 8";
    case ConsoleStatus::treadGeometry: return L"외곽 트레드를 만들 수 없습니다. 개수나 두께를 줄이거나 더 큰 도형을 선택하세요.";
    case ConsoleStatus::bearingCount: return L"br 뒤에 3 이상의 정수를 입력하세요. 내원과 작은 원의 지름은 각각 2 DIP 이상이어야 합니다.";
    case ConsoleStatus::duplicate: return L"같은 도형을 두 번 지정할 수 없습니다.";
    case ConsoleStatus::size: return L"도형에 적용 가능한 너비와 높이를 양수 DIP 또는 현재 크기의 비율로 입력하세요. s 100 100 · s 50% 100%";
    case ConsoleStatus::color: return L"색은 n(색 없음), r·g·b 조합 또는 빨강·초록·파랑·투명도 순서로 0~100의 정수를 입력하세요.";
    case ConsoleStatus::transparency: return L"투명도는 0~100 사이의 정수입니다. tr 50 · tr f 50 · tr i 50 · tr n 50";
    case ConsoleStatus::stroke: return L"외곽선 굵기는 0~64 범위로 입력하세요. 1 = 0.25pt · 4 = 1pt";
    case ConsoleStatus::pattern: return L"패턴 이름과 간격(2~128 DIP), 색을 확인하세요. p dots 12 #303030 · p off";
    case ConsoleStatus::textStyle: return L"t 뒤에 글자 크기(1~10000 DIP), 가로(l/w/r), 세로(u/h/d) 중 하나 이상을 입력하세요. t 20 l · t r d";
    case ConsoleStatus::noSelection: return L"콘솔 명령을 적용할 객체를 선택하세요.";
    case ConsoleStatus::locked: return L"선택한 객체에 잠긴 객체가 있습니다.";
    case ConsoleStatus::unsupported: return L"선택한 객체에 적용할 수 없는 명령입니다.";
    case ConsoleStatus::unchanged: return L"변경할 값이 없습니다.";
    default: return L"콘솔 명령을 적용했습니다.";
    }
}

} // namespace fw3::design
