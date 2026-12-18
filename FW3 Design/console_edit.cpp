#include "console_edit.hpp"
#include "connectors.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <winrt/base.h>

namespace fw3::design {
namespace {
using Token = std::wstring_view;

std::optional<int> integer(Token token) {
    if (token.empty()) return {};
    int value = 0;
    for (const auto ch : token) {
        if (ch < L'0' || ch > L'9' || value > maxGap / 10) return {};
        value = value * 10 + (ch - L'0');
    }
    return value;
}

std::optional<std::uint32_t> color(Token token, int transparency) {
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
    std::uint32_t argb = ((100 - transparency) * 255 + 50) / 100;
    for (const auto count : counts)
        argb = (argb << 8) | static_cast<std::uint32_t>(std::lround(255.0 * count / peak));
    return argb;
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

ConsoleStatus parse_style(std::vector<Token>& args, StylePatch& patch) {
    const auto cmd = args.front();
    if (cmd == L"r") {
        if (args.size() != 2) return ConsoleStatus::radius;
        patch.radius = integer(args[1]);
        if (!patch.radius || *patch.radius > maxGap) return ConsoleStatus::radius;
        return ConsoleStatus::ready;
    }
    const bool stroke = cmd == L"i" || cmd == L"ig";
    const bool gradient = cmd == L"fg" || cmd == L"ig";
    if (!stroke && !gradient && cmd != L"f" && cmd != L"n") return ConsoleStatus::syntax;
    size_t first = 1;
    if (stroke && first < args.size() && args[first].front() >= L'0' && args[first].front() <= L'9') {
        const auto width = integer(args[first++]);
        if (!width || *width < 1 || *width > maxStrokeWidth) return ConsoleStatus::stroke;
        patch.strokeWidth.emplace(*width);
        if (!gradient && first == args.size()) return ConsoleStatus::ready;
    }

    int transparency = 0;
    if (args.size() > first + (gradient ? 2 : 1)) {
        auto last = args.back();
        if (last.ends_with(L'%')) last.remove_suffix(1);
        if (const auto value = integer(last)) {
            if (*value > 100) return ConsoleStatus::transparency;
            transparency = *value;
            args.pop_back();
        }
    }
    // A lone r is red unless two more colors follow it.
    auto direction = GradientDirection::leftToRight;
    if (gradient && args.size() == first + 3) {
        const auto token = args[first++];
        if (token == L"r") direction = GradientDirection::rightToLeft;
        else if (token == L"c") direction = GradientDirection::centerOut;
        else if (token == L"o") direction = GradientDirection::outsideIn;
        else if (token != L"l") return ConsoleStatus::syntax;
    }
    if (args.size() != first + (gradient ? 2 : 1)) return ConsoleStatus::syntax;
    const auto start = color(args[first], transparency);
    if (!start) return ConsoleStatus::color;
    if (cmd == L"n") {
        NeonEffect effect;
        effect.color = start;
        patch.neon.emplace(effect);
    } else {
        (stroke ? patch.stroke : patch.fill).emplace(start);
        if (gradient) {
            const auto end = color(args[first + 1], transparency);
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
    const int width = spec.empty() ? 1 : integer(spec).value_or(0);
    if (width < 1 || width > maxStrokeWidth) return {ConsoleStatus::stroke};
    if (order.size() < 2) return {ConsoleStatus::arrowSelection};
    if (doc.shapes.size() + order.size() - 1 > maxShapes) return {ConsoleStatus::shapeLimit};

    // History uses layer order. The first click determines the source independently.
    ConsoleChanges changes{ConsoleStatus::ready};
    changes.indices = std::move(sorted);
    changes.shapes.reserve(order.size());
    changes.arrows.reserve(order.size() - 1);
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
        auto& arrow = changes.arrows.emplace_back(make_connector({}, {}));
        arrow.strokeWidth = width;
        set_connector_end(arrow, 0, {}, source, *start);
        set_connector_end(arrow, 1, {}, target(index), *end);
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
    if (args.front() == L"a") {
        if (args.size() != 2) return {ConsoleStatus::arrowSyntax};
        return prepare_arrows(doc, selection, std::move(sorted), args[1]);
    }
    const bool sizing = args.front() == L"s";
    Dimension width, height;
    StylePatch patch;
    if (sizing) {
        if (args.size() != 3 || !parse_dimension(args[1], width) || !parse_dimension(args[2], height))
            return {ConsoleStatus::size};
    } else {
        const auto status = parse_style(args, patch);
        if (status != ConsoleStatus::ready) return {status};
    }
    if (selection.empty()) return {ConsoleStatus::noSelection};
    ConsoleChanges changes{ConsoleStatus::unchanged};
    bool applicable = false;
    for (const int index : sorted) {
        auto shape = doc.shapes[index];
        if (shape.locked) return {ConsoleStatus::locked};
        if ((sizing && shape.connector) || (patch.fill && !has_fill(shape.kind)) ||
            (patch.radius && !has_rounding(shape.kind)) || (patch.neon && !supports_neon(shape.kind))) continue;
        applicable = true;
        if (sizing) {
            const auto frame = frame_bounds(shape);
            const double w = frame.right - frame.left, h = frame.bottom - frame.top;
            const double targetW = width.resolve(w), targetH = height.resolve(h);
            if (targetW == w && targetH == h) continue;
            if ((targetW != w && (targetW == 0 || !resize(shape, false, targetW - w))) ||
                (targetH != h && (targetH == 0 || !resize(shape, true, targetH - h))))
                return {ConsoleStatus::size};
        } else if (patch.neon) {
            auto effect = shape.neon.value_or(NeonEffect{});
            effect.color = (*patch.neon)->color;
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
    case ConsoleStatus::syntax: return L"명령과 인수를 확인하세요. a 2du · f rg · fg c rgb rb 50 · i 2 rgb 30 · ig 2 r b · n b · r 20 · s 100 100";
    case ConsoleStatus::radius: return L"모서리 둥글기는 0~10000 사이의 정수 DIP로 입력하세요. r 20";
    case ConsoleStatus::arrowSyntax: return L"출발 변과 도착 변을 붙여 쓰세요. a du · a 2du (u 위, d 아래, l 왼쪽, r 오른쪽)";
    case ConsoleStatus::arrowSelection: return L"출발 도형을 먼저 선택하고 도착 도형을 하나 이상 추가로 선택하세요. 화살표는 제외하세요.";
    case ConsoleStatus::shapeLimit: return L"화살표를 추가하면 문서의 도형 수 제한을 초과합니다.";
    case ConsoleStatus::duplicate: return L"같은 도형을 두 번 지정할 수 없습니다.";
    case ConsoleStatus::size: return L"도형에 적용 가능한 너비와 높이를 양수 DIP 또는 현재 크기의 비율로 입력하세요. s 100 100 · s 50% 100%";
    case ConsoleStatus::color: return L"색상은 r, g, b를 반복해 입력하세요. 예시  rrggbbb";
    case ConsoleStatus::transparency: return L"투명도는 0~100 사이의 정수로 입력하세요.";
    case ConsoleStatus::stroke: return L"외곽선 굵기는 1~64 사이의 정수 DIP로 입력하세요.";
    case ConsoleStatus::noSelection: return L"콘솔 명령을 적용할 객체를 선택하세요.";
    case ConsoleStatus::locked: return L"선택한 객체에 잠긴 객체가 있습니다.";
    case ConsoleStatus::unsupported: return L"선택한 객체에 적용할 수 없는 명령입니다.";
    case ConsoleStatus::unchanged: return L"변경할 값이 없습니다.";
    default: return L"콘솔 명령을 적용했습니다.";
    }
}

} // namespace fw3::design
