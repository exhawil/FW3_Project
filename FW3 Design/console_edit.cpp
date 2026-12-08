#include "console_edit.hpp"
#include "connectors.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <variant>

namespace fw3::design {
namespace {

struct Resize { Point size; bool relativeWidth{}, relativeHeight{}; };
struct Rotate { int degrees; };
using Edit = std::variant<Resize, Rotate, std::wstring_view, StylePatch, ConsoleAction>;
using ParseResult = std::variant<Edit, ConsoleStatus>;

bool blank(wchar_t c) { return c == L' ' || c == L'\t'; }
bool separator(wchar_t c) { return blank(c) || c == L','; }

std::wstring_view trim(std::wstring_view text) {
    while (!text.empty() && blank(text.front())) text.remove_prefix(1);
    while (!text.empty() && blank(text.back())) text.remove_suffix(1);
    return text;
}

std::wstring_view word(std::wstring_view& text) {
    while (!text.empty() && separator(text.front())) text.remove_prefix(1);
    const auto space = text.find_first_of(L" \t,");
    const auto result = text.substr(0, space);
    text.remove_prefix(result.size());
    while (!text.empty() && separator(text.front())) text.remove_prefix(1);
    return result;
}

template<class Number>
bool number(std::wstring_view value, Number& result) {
    if (value.starts_with(L'+')) value.remove_prefix(1);
    char ascii[64]{};
    if (value.empty() || value.size() >= sizeof ascii) return false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] > 127) return false;
        ascii[i] = static_cast<char>(value[i]);
    }
    const auto end = ascii + value.size();
    const auto parsed = std::from_chars(ascii, end, result);
    return parsed.ec == std::errc{} && parsed.ptr == end && std::isfinite(result);
}

bool dimension(std::wstring_view token, double& value, bool& relative) {
    relative = token == L"f" || token == L"h" || token.ends_with(L'%');
    if (token == L"f" || token == L"h") {
        value = token == L"f" ? 100 : 50;
        return true;
    }
    if (relative) token.remove_suffix(1);
    return number(token, value) && value > 0;
}

std::optional<std::uint32_t> console_color(std::wstring_view args) {
    const auto first = word(args);
    if (args.empty()) {
        const auto hex = first.starts_with(L'#') ? first.substr(1) : first;
        if (hex.size() != 6 && hex.size() != 8) return {};
        std::string value{"#"};
        for (const auto ch : hex) {
            if (ch > 127) return {};
            value.push_back(static_cast<char>(ch));
        }
        return parse_color(value);
    }
    int r{}, g{}, b{}, a = 255;
    const auto channel = [](std::wstring_view token, int& out) {
        return number(token, out) && out >= 0 && out <= 255;
    };
    if (!channel(first, r) || !channel(word(args), g) || !channel(word(args), b) ||
        (!args.empty() && !channel(word(args), a)) || !args.empty()) return {};
    return std::uint32_t(a) << 24 | std::uint32_t(r) << 16 | std::uint32_t(g) << 8 | std::uint32_t(b);
}

ParseResult parse(std::wstring_view line) {
    const auto command = word(line);
    for (auto i = line.find(L"//"); i != line.npos; i = line.find(L"//", i + 2)) {
        if (i == 0 || blank(line[i - 1]) || (command != L"text" && separator(line[i - 1]))) {
            line = line.substr(0, i);
            break;
        }
    }
    if (command == L"del" || command == L"copy" || command == L"paste") {
        if (!word(line).empty()) return ConsoleStatus::syntax;
        if (command == L"del") return Edit{ConsoleAction::remove};
        return Edit{command == L"copy" ? ConsoleAction::copy : ConsoleAction::paste};
    }
    if (command == L"size") {
        Resize size;
        if (!dimension(word(line), size.size.x, size.relativeWidth) ||
            !dimension(word(line), size.size.y, size.relativeHeight) || !line.empty())
            return ConsoleStatus::size;
        return Edit{size};
    }
    if (command == L"colf" || command == L"coli") {
        const auto value = console_color(line);
        if (!value) return ConsoleStatus::color;
        StylePatch patch;
        (command == L"colf" ? patch.fill : patch.stroke).emplace(*value);
        return Edit{patch};
    }
    if (command == L"text") {
        line = trim(line);
        if (!valid_annotation(line, maxTextLength)) return ConsoleStatus::text;
        return Edit{line};
    }
    if (command == L"rnd" || command == L"rot" || command == L"lineo") {
        int value{};
        const bool oneNumber = number(word(line), value) && line.empty();
        if (command == L"rot") {
            if (!oneNumber) return ConsoleStatus::rotation;
            return Edit{Rotate{value % 360}};
        }
        StylePatch patch;
        if (command == L"rnd") {
            if (!oneNumber || value < 0 || value > maxGap) return ConsoleStatus::radius;
            patch.radius = value;
        } else {
            if (!oneNumber || value < 1 || value > maxStrokeWidth) return ConsoleStatus::stroke;
            patch.strokeWidth.emplace(value);
        }
        return Edit{patch};
    }
    return ConsoleStatus::syntax;
}

ConsoleStatus apply_console_command(Shape& shape, const Edit& edit) {
    if (const auto style = std::get_if<StylePatch>(&edit)) {
        if ((style->fill && !has_fill(shape.kind)) || (style->radius && !has_rounding(shape.kind)))
            return ConsoleStatus::unsupported;
        return apply_style(shape, *style) ? ConsoleStatus::ready : ConsoleStatus::unchanged;
    }
    if (const auto text = std::get_if<std::wstring_view>(&edit)) {
        if (!has_fill(shape.kind)) return ConsoleStatus::unsupported;
        if (shape.text == *text) return ConsoleStatus::unchanged;
        shape.text = *text;
        return ConsoleStatus::ready;
    }
    if (shape.connector && std::ranges::any_of(shape.connector->links, [](const auto& link) { return bool(link.target); }))
        return ConsoleStatus::attached;
    const auto frame = frame_bounds(shape);
    if (const auto rot = std::get_if<Rotate>(&edit)) {
        if (!rot->degrees) return ConsoleStatus::unchanged;
        const Point center{(frame.left + frame.right) / 2, (frame.top + frame.bottom) / 2};
        return rotate_about(shape, center, rot->degrees) ? ConsoleStatus::ready : ConsoleStatus::geometry;
    }
    const auto target = std::get<Resize>(edit).size;
    const Point current{frame.right - frame.left, frame.bottom - frame.top};
    if (current == target) return ConsoleStatus::unchanged;
    if (set_bounds(shape, {frame.left, frame.top}, target)) {
        if (shape.connector && shape.connector->lanes) {
            auto connector = *shape.connector;
            bool horizontal = connector.lanes->startsHorizontal;
            for (auto& offset : connector.lanes->offsets) {
                offset *= horizontal ? target.x / current.x : target.y / current.y;
                horizontal = !horizontal;
            }
            shape.connector = std::make_shared<const Connector>(std::move(connector));
            if (!valid(shape)) return ConsoleStatus::geometry;
        }
        return ConsoleStatus::ready;
    }
    if (shape.kind == Kind::line &&
        (target.x == current.x || resize(shape, false, target.x - current.x)) &&
        (target.y == current.y || resize(shape, true, target.y - current.y))) return ConsoleStatus::ready;
    return ConsoleStatus::geometry;
}
}

ConsoleChanges prepare_console_edit(const Document& doc, std::span<const int> selection, std::wstring_view line) {
    auto parsed = parse(line);
    if (const auto error = std::get_if<ConsoleStatus>(&parsed)) return {*error};
    auto& edit = std::get<Edit>(parsed);
    if (const auto action = std::get_if<ConsoleAction>(&edit)) {
        if (*action != ConsoleAction::paste && selection.empty()) return {ConsoleStatus::noSelection};
        ConsoleChanges changes{ConsoleStatus::ready};
        changes.action = *action;
        if (*action == ConsoleAction::remove) {
            changes.indices = expand_groups(doc, selection);
            if (std::ranges::any_of(changes.indices, [&](int index) { return doc.shapes[index].locked; }))
                return {ConsoleStatus::locked};
        }
        return changes;
    }
    if (selection.empty()) return {ConsoleStatus::noSelection};
    if (auto size = std::get_if<Resize>(&edit); size && (size->relativeWidth || size->relativeHeight)) {
        if (!doc.artboard) return {ConsoleStatus::noArtboard};
        const auto b = *doc.artboard;
        if (size->relativeWidth) size->size.x = std::floor((b.right - b.left) * size->size.x / 100);
        if (size->relativeHeight) size->size.y = std::floor((b.bottom - b.top) * size->size.y / 100);
        if (!std::isfinite(size->size.x) || !std::isfinite(size->size.y) ||
            size->size.x <= 0 || size->size.y <= 0) return {ConsoleStatus::geometry};
    }
    ConsoleChanges changes{ConsoleStatus::unchanged};
    changes.indices.reserve(selection.size());
    changes.shapes.reserve(selection.size());
    bool applicable = false;
    for (int index : selection) {
        auto shape = doc.shapes[index];
        if (shape.locked) return {ConsoleStatus::locked};
        const auto result = apply_console_command(shape, edit);
        if (result == ConsoleStatus::unsupported) continue;
        applicable = true;
        if (result == ConsoleStatus::unchanged) continue;
        if (result != ConsoleStatus::ready) return {result};
        changes.indices.push_back(index);
        changes.shapes.push_back(std::move(shape));
    }
    if (!changes.indices.empty()) changes.status = ConsoleStatus::ready;
    else if (!applicable) changes.status = ConsoleStatus::unsupported;
    return changes;
}

const wchar_t* console_status_text(ConsoleStatus status) {
    switch (status) {
    case ConsoleStatus::syntax: return L"명령어 또는 인수를 확인하세요. size, colf, coli, text, rnd, rot, lineo, del, copy, paste";
    case ConsoleStatus::size: return L"가로와 세로에 양수 DIP, f, h 또는 백분율을 입력하세요.";
    case ConsoleStatus::color: return L"RGB 또는 RGBA를 0~255, 혹은 6·8자리 16진수로 입력하세요.";
    case ConsoleStatus::text: return L"텍스트는 최대 240자까지 입력할 수 있습니다.";
    case ConsoleStatus::radius: return L"모서리값은 0~10000 사이의 정수 DIP로 입력하세요.";
    case ConsoleStatus::rotation: return L"회전 각도를 정수로 입력하세요. 예: rot 90";
    case ConsoleStatus::stroke: return L"외곽선 굵기는 1~64 사이의 정수 DIP로 입력하세요.";
    case ConsoleStatus::noSelection: return L"콘솔 명령을 적용할 객체를 선택하세요.";
    case ConsoleStatus::locked: return L"선택한 객체에 잠긴 객체가 있습니다.";
    case ConsoleStatus::unsupported: return L"선택한 객체에 적용할 수 없는 명령입니다.";
    case ConsoleStatus::geometry: return L"크기 또는 좌표가 편집 가능한 범위를 벗어납니다.";
    case ConsoleStatus::attached: return L"다른 객체에 연결된 화살표의 크기나 회전은 직접 변경할 수 없습니다.";
    case ConsoleStatus::noArtboard: return L"비율로 크기를 지정하려면 먼저 아트보드를 설정하세요.";
    case ConsoleStatus::unchanged: return L"변경할 값이 없습니다.";
    default: return L"콘솔 명령을 적용했습니다.";
    }
}

} // namespace fw3::design
