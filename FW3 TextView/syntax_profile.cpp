#include "syntax_profile.hpp"

#include <algorithm>
#include <cwctype>
#include <string>

namespace fw3::text {
namespace {

#include "syntax_catalog.inc"

bool wildcard(std::wstring_view pattern, std::wstring_view name) {
    size_t p = 0;
    size_t n = 0;
    size_t star = pattern.npos;
    size_t retry = 0;
    while (n < name.size()) {
        if (p < pattern.size() && (pattern[p] == L'?' || pattern[p] == name[n])) {
            ++p;
            ++n;
        } else if (p < pattern.size() && pattern[p] == L'*') {
            star = p++;
            retry = n;
        } else if (star != pattern.npos) {
            p = star + 1;
            n = ++retry;
        } else return false;
    }
    while (p < pattern.size() && pattern[p] == L'*') ++p;
    return p == pattern.size();
}

const SyntaxProfile* match(std::wstring_view name) {
    for (const auto& syntax : catalog) {
        std::wstring_view masks(syntax.masks);
        while (!masks.empty()) {
            const auto end = masks.find(L';');
            if (wildcard(masks.substr(0, end), name)) return &syntax;
            if (end == masks.npos) break;
            masks.remove_prefix(end + 1);
        }
    }
    return nullptr;
}

const SyntaxProfile* shebang(std::wstring_view line) {
    line.remove_prefix(2);
    while (!line.empty()) {
        const auto first = line.find_first_not_of(L" \t");
        if (first == line.npos) break;
        line.remove_prefix(first);
        const auto end = line.find_first_of(L" \t");
        auto token = line.substr(0, end);
        const auto slash = token.find_last_of(L"/\\");
        if (slash != token.npos) token.remove_prefix(slash + 1);
        if (token.starts_with(L"python") || token.starts_with(L"pypy")) return match(L"source.py");
        if (token == L"pwsh" || token == L"powershell") return match(L"source.ps1");
        if (token == L"node" || token == L"nodejs" || token == L"deno" || token == L"bun") return match(L"source.js");
        if (token == L"bash" || token == L"sh" || token == L"dash" || token == L"zsh" || token == L"ksh")
            return match(L"source.sh");
        if (token.starts_with(L"ruby")) return match(L"source.rb");
        if (token.starts_with(L"perl")) return match(L"source.pl");
        if (token.starts_with(L"lua")) return match(L"source.lua");
        if (token == L"php") return match(L"source.php");
        if (token == L"tclsh" || token == L"wish") return match(L"source.tcl");
        if (end == line.npos) break;
        line.remove_prefix(end + 1);
    }
    return nullptr;
}

} // namespace

std::span<const SyntaxProfile> syntax_profiles() noexcept { return catalog; }

const SyntaxProfile* default_syntax(std::string_view lexer) noexcept {
    if (lexer == "cpp") return match(L"source.cpp");
    const auto profile = std::find_if(std::begin(catalog), std::end(catalog),
                                      [&](const auto& entry) { return lexer == entry.lexer; });
    return profile == std::end(catalog) ? nullptr : profile;
}

const SyntaxProfile* detect_syntax(std::wstring_view filename, std::wstring_view contents) {
    std::wstring lower(filename);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    if (const auto* byName = match(lower)) return byName;
    if (contents.starts_with(L"#!")) {
        const auto end = std::min<size_t>(contents.find_first_of(L"\r\n"), 256);
        return shebang(contents.substr(0, end));
    }
    const auto first = contents.find_first_not_of(L" \t\r\n");
    if (first != contents.npos) {
        const auto prefix = contents.substr(first, 32);
        if (prefix.starts_with(L"<?xml")) return match(L"source.xml");
        if (_wcsnicmp(prefix.data(), L"<!doctype html", std::min<size_t>(prefix.size(), 14)) == 0 &&
            prefix.size() >= 14) return match(L"source.html");
    }
    return nullptr;
}

std::span<const StyleSpec> syntax_styles(std::string_view lexer) noexcept {
    const auto first = std::lower_bound(std::begin(styleCatalog), std::end(styleCatalog), lexer,
        [](const StyleSpec& entry, std::string_view name) { return entry.lexer < name; });
    const auto end = std::find_if(first, std::end(styleCatalog),
        [&](const StyleSpec& entry) { return entry.lexer != lexer; });
    return {first, end};
}

} // namespace fw3::text
