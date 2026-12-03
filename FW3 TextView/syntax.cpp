#include "document.hpp"

#include <algorithm>
#include <cwctype>

namespace fw3::text {
namespace {

bool word(wchar_t c) {
    return c == L'_' || c == L'$' || std::iswalnum(c);
}

bool keyword(std::wstring_view token) {
    constexpr std::wstring_view words[]{
        L"abstract", L"as", L"async", L"auto", L"await", L"begin", L"bool", L"break", L"case",
        L"catch", L"char", L"class", L"const", L"continue", L"def", L"default", L"defer", L"delete",
        L"do", L"double", L"elif", L"else", L"end", L"enum", L"export", L"extends", L"false",
        L"final", L"finally", L"float", L"fn", L"for", L"foreach", L"from", L"func", L"function",
        L"if", L"impl", L"import", L"in", L"include", L"int", L"interface", L"let", L"long",
        L"match", L"mod", L"namespace", L"new", L"nil", L"noexcept", L"None", L"none", L"null",
        L"nullptr", L"override", L"package", L"private", L"protected", L"pub", L"public", L"raise",
        L"return", L"SELECT", L"select", L"short", L"signed", L"sizeof", L"static", L"struct",
        L"super", L"switch", L"template", L"this", L"throw", L"trait", L"true", L"try", L"type",
        L"typedef", L"union", L"unsigned", L"use", L"using", L"val", L"var", L"virtual", L"void",
        L"WHERE", L"where", L"while", L"with", L"yield"
    };
    return std::find(std::begin(words), std::end(words), token) != std::end(words);
}

size_t quoted_end(std::wstring_view line, size_t start) {
    const auto quote = line[start];
    for (size_t i = start + 1; i < line.size(); ++i) {
        if (line[i] == quote) return i + 1;
        if (line[i] == L'\\' && i + 1 < line.size()) ++i;
    }
    return line.size();
}

bool hash_comment(std::wstring_view ext) {
    return ext == L".py" || ext == L".pyw" || ext == L".rb" || ext == L".pl" || ext == L".sh" ||
           ext == L".bash" || ext == L".zsh" || ext == L".fish" || ext == L".ps1" || ext == L".psm1" ||
           ext == L".psd1" || ext == L".cmake" || ext == L".ninja" || ext == L".r" || ext.empty();
}

std::vector<Range> markup(std::wstring_view line) {
    std::vector<Range> ranges;
    for (size_t i = 0; i < line.size();) {
        if (line.substr(i).starts_with(L"<!--")) {
            const auto close = line.find(L"-->", i + 4);
            const auto end = close == line.npos ? line.size() : close + 3;
            ranges.push_back({i, end - i, muted});
            i = end;
            continue;
        }
        if (line[i] == L'<') {
            auto end = i + 1;
            while (end < line.size() && line[end] != L'>' && !std::iswspace(line[end])) ++end;
            ranges.push_back({i, end - i, accent});
            i = end;
            while (i < line.size() && line[i] != L'>') {
                if (line[i] == L'"' || line[i] == L'\'') {
                    const auto after = quoted_end(line, i);
                    ranges.push_back({i, after - i, positive});
                    i = after;
                } else ++i;
            }
            if (i < line.size()) ranges.push_back({i++, 1, accent});
            continue;
        }
        ++i;
    }
    return ranges;
}

} // namespace

std::vector<Range> syntax(Format format, std::wstring_view ext, std::wstring_view line) {
    if (line.empty()) return {};
    if (format == Format::markup) return markup(line);
    if (format == Format::diff) {
        if (line.starts_with(L"+++") || line.starts_with(L"---") || line.starts_with(L"@@") ||
            line.starts_with(L"diff ") || line.starts_with(L"index ")) return {{0, line.size(), accent | bold}};
        if (line.front() == L'+') return {{0, line.size(), positive}};
        if (line.front() == L'-') return {{0, line.size(), error}};
        return {};
    }
    if (format == Format::log) {
        if (line.find(L"ERROR") != line.npos || line.find(L"FATAL") != line.npos) return {{0, line.size(), error}};
        if (line.find(L"WARN") != line.npos) return {{0, line.size(), accent}};
        if (line.find(L"DEBUG") != line.npos || line.find(L"TRACE") != line.npos) return {{0, line.size(), muted}};
        return {};
    }
    if (format == Format::markdown) {
        const auto first = line.find_first_not_of(L" \t");
        if (first != line.npos && (line[first] == L'#' || line.substr(first).starts_with(L"\x60\x60\x60")))
            return {{first, line.size() - first, accent}};
        return {};
    }
    if (format != Format::config && format != Format::json && format != Format::code) return {};
    const auto first = line.find_first_not_of(L" \t");
    if (first == line.npos) return {};
    if (format == Format::config) {
        if (line[first] == L';' || line[first] == L'#') return {{first, line.size() - first, muted}};
        if (line[first] == L'[' && line.find(L']', first) != line.npos) return {{first, line.size() - first, accent | bold}};
    }
    std::vector<Range> ranges;
    for (size_t i = first; i < line.size();) {
        const auto c = line[i];
        const auto rest = line.substr(i);
        if ((format == Format::code && ((c == L'#' && hash_comment(ext)) || rest.starts_with(L"//") ||
             ((ext == L".sql" || ext == L".lua") && rest.starts_with(L"--")))) ||
            (format == Format::json && rest.starts_with(L"//")) ||
            (format == Format::config && c == L'#' && i > first && std::iswspace(line[i - 1]))) {
            ranges.push_back({i, rest.size(), muted});
            break;
        }
        if ((format == Format::code || format == Format::json) && rest.starts_with(L"/*")) {
            const auto close = line.find(L"*/", i + 2);
            const auto end = close == line.npos ? line.size() : close + 2;
            ranges.push_back({i, end - i, muted});
            i = end;
            continue;
        }
        if (c == L'"' || (c == L'\'' && format != Format::json)) {
            const auto end = quoted_end(line, i);
            const auto next = line.find_first_not_of(L" \t", end);
            const auto ink = format == Format::json && next != line.npos && line[next] == L':' ? accent : positive;
            ranges.push_back({i, end - i, ink});
            i = end;
            continue;
        }
        if (word(c)) {
            auto end = i + 1;
            while (end < line.size() && word(line[end])) ++end;
            const auto token = line.substr(i, end - i);
            const auto next = line.find_first_not_of(L" \t", end);
            if (format == Format::config && next != line.npos && (line[next] == L':' || line[next] == L'='))
                ranges.push_back({i, end - i, accent});
            else if ((c >= L'0' && c <= L'9') || keyword(token))
                ranges.push_back({i, end - i, accent});
            i = end;
            continue;
        }
        ++i;
    }
    return ranges;
}

} // namespace fw3::text
