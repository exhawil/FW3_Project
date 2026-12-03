#pragma once

#include "Fw3DocumentUi.hpp"

#include <array>
#include <span>
#include <string_view>

namespace fw3::text {

struct SyntaxProfile {
    const wchar_t* title;
    const char* lexer;
    const wchar_t* masks;
    std::array<const char*, 9> keywords;
    const char* properties;
};

std::span<const SyntaxProfile> syntax_profiles() noexcept;
const SyntaxProfile* detect_syntax(std::wstring_view filename, std::wstring_view contents);
const SyntaxProfile* default_syntax(std::string_view lexer) noexcept;

struct StyleSpec {
    std::string_view lexer;
    unsigned index;
    ui::SyntaxColor color;
    bool bold;
    bool italic;
};

std::span<const StyleSpec> syntax_styles(std::string_view lexer) noexcept;

} // namespace fw3::text
