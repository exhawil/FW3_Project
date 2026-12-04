#pragma once

#include <windows.h>
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace fw3::file_search {
inline std::wstring_view extension(std::wstring_view name) noexcept {
    const auto dot = name.find_last_of(L'.');
    return dot != name.npos && dot + 1 < name.size() ? name.substr(dot) : std::wstring_view{};
}

inline std::wstring query_text(std::wstring_view text) {
    constexpr std::wstring_view spaces = L" \t\r\n";
    const auto start = text.find_first_not_of(spaces);
    if (start == text.npos) return {};
    std::wstring query(text.substr(start,text.find_last_not_of(spaces)-start+1));
    std::replace(query.begin(),query.end(),L'/',L'\\');
    return query;
}

inline std::vector<std::wstring> extensions(std::wstring_view text) {
    constexpr std::wstring_view separators = L",; \t\r\n";
    std::vector<std::wstring> result;
    for (auto pos = text.find_first_not_of(separators); pos != text.npos;) {
        const auto end = text.find_first_of(separators,pos);
        auto ext = text.substr(pos,end == text.npos ? end : end-pos);
        if (ext.starts_with(L"*.")) ext.remove_prefix(1);
        if (ext.starts_with(L'.')) ext.remove_prefix(1);
        if (!ext.empty() && ext != L"*") result.emplace_back(ext);
        if (end == text.npos) break;
        pos = text.find_first_not_of(separators,end);
    }
    return result;
}

inline bool contains(std::wstring_view value,std::wstring_view query,DWORD flags = FIND_FROMSTART) noexcept {
    return query.empty() || (value.size() >= query.size() &&
        FindStringOrdinal(flags,value.data(),static_cast<int>(value.size()),query.data(),
            static_cast<int>(query.size()),TRUE) >= 0);
}

inline bool matches_extension(std::wstring_view name,const std::vector<std::wstring>& extensions) noexcept {
    if (extensions.empty()) return true;
    const auto ext = extension(name);
    return !ext.empty() && std::ranges::any_of(extensions,[&](const auto& wanted) {
        return CompareStringOrdinal(ext.data()+1,static_cast<int>(ext.size()-1),
            wanted.data(),static_cast<int>(wanted.size()),TRUE) == CSTR_EQUAL;
    });
}
}
