#pragma once
#include <windows.h>
#include <string>
#include <string_view>

namespace fw3::json {
inline std::string utf8(std::wstring_view s) {
    int n=WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),nullptr,0,nullptr,nullptr);
    std::string out(n,'\0');
    if(n) WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),out.data(),n,nullptr,nullptr);
    return out;
}
template<class Char>
inline std::basic_string<Char> quoted_text(std::basic_string_view<Char> value) {
    std::basic_string<Char> out;
    out.reserve(value.size() + 2);
    out += '"';
    for (Char ch : value) {
        if (ch == '"' || ch == '\\') out += '\\';
        const auto code = static_cast<unsigned>(ch);
        if (code < 32) {
            constexpr char hex[] = "0123456789abcdef";
            out += '\\';
            out += 'u';
            out += '0';
            out += '0';
            out += hex[code >> 4];
            out += hex[code & 15];
        } else out += ch;
    }
    out += '"';
    return out;
}

inline std::string quote(std::wstring_view s) {
    return quoted_text<char>(utf8(s));
}
}
