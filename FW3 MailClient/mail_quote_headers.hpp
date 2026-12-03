#pragma once

#include <windows.h>
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace mail::quote {
enum class Field { from, sent, to, cc, subject, unknown };

inline std::wstring_view trim(std::wstring_view text) {
    constexpr auto spaces = L" \t\u00a0";
    const auto first = text.find_first_not_of(spaces);
    if (first == text.npos) return {};
    return text.substr(first,text.find_last_not_of(spaces) - first + 1);
}

inline bool equals(std::wstring_view value, std::wstring_view expected) {
    return value.size() == expected.size() && CompareStringOrdinal(value.data(),static_cast<int>(value.size()),
        expected.data(),static_cast<int>(expected.size()),TRUE) == CSTR_EQUAL;
}

struct Line {
    std::wstring_view raw;
    std::wstring_view content;
    size_t depth{};
    bool indented{};
};

inline Line read_line(std::wstring_view raw) {
    auto rest = raw;
    size_t depth = 0;
    for (;;) {
        const auto start = rest.find_first_not_of(L" \t\u00a0");
        if (start == rest.npos || rest[start] != L'>') break;
        rest.remove_prefix(start + 1);
        if (rest.starts_with(L" ")) rest.remove_prefix(1);
        ++depth;
    }
    return {raw,trim(rest),depth,rest.starts_with(L" ") || rest.starts_with(L"\t") || rest.starts_with(L"\u00a0")};
}

inline Field identify(std::wstring_view text) {
    const auto colon = text.find_first_of(L":：");
    if (colon == text.npos) return Field::unknown;
    const auto name = trim(text.substr(0,colon));
    if (equals(name,L"From") || name == L"보낸 사람" || name == L"발신인") return Field::from;
    if (equals(name,L"Sent") || equals(name,L"Date") || name == L"보낸 날짜" || name == L"보낸 시간") return Field::sent;
    if (equals(name,L"To") || name == L"받는 사람" || name == L"받은 사람" || name == L"수신인") return Field::to;
    if (equals(name,L"Cc") || name == L"참조" || name == L"참조인") return Field::cc;
    if (equals(name,L"Subject") || name == L"제목") return Field::subject;
    return Field::unknown;
}

using Header = std::array<std::wstring,static_cast<size_t>(Field::unknown)>;

inline size_t read_header(const std::vector<Line>& lines, size_t first, Header& values) {
    if (identify(lines[first].content) != Field::from) return first;
    std::array<bool,std::tuple_size_v<Header>> present{};
    auto end = first;
    auto field = Field::unknown;
    for (; end < lines.size() && lines[end].depth == lines[first].depth && !lines[end].content.empty(); ++end) {
        const auto& line = lines[end];
        if (line.raw.find(L'\ufffc') != line.raw.npos) break;
        const auto next = identify(line.content);
        if (next != Field::unknown) {
            const auto index = static_cast<size_t>(next);
            if (present[index]) break;
            present[index] = true;
            field = next;
            values[index] = trim(line.content.substr(line.content.find_first_of(L":：") + 1));
        } else if (line.indented && field != Field::unknown) {
            auto& value = values[static_cast<size_t>(field)];
            if (!value.empty()) value += L' ';
            value += line.content;
        } else break;
    }
    const auto has = [&](Field item) { return present[static_cast<size_t>(item)]; };
    const bool enough = (has(Field::sent) && (has(Field::to) || has(Field::cc) || has(Field::subject))) ||
                        (has(Field::to) && has(Field::subject));
    return enough ? end : first;
}

inline std::vector<Line> split_lines(std::wstring_view text) {
    std::vector<Line> lines;
    for (std::wstring_view rest(text); !rest.empty();) {
        const auto end = rest.find_first_of(L"\r\n");
        lines.push_back(read_line(rest.substr(0,end)));
        if (end == rest.npos) break;
        rest.remove_prefix(end + (rest.substr(end).starts_with(L"\r\n") ? 2 : 1));
        if (rest.empty()) lines.emplace_back();
    }
    return lines;
}
}
