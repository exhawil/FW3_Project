#pragma once
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

inline std::filesystem::path checked_archive_path(std::wstring name) {
    std::replace(name.begin(),name.end(),L'/',L'\\');
    if(name.empty() || name.front()==L'\\')throw std::runtime_error("Unsafe ZIP path");
    if(name.back()==L'\\')name.pop_back();
    const std::wstring_view path(name);
    size_t start=0;
    for(;;) {
        const auto end=path.find(L'\\',start);
        const auto part=path.substr(start,end==path.npos?path.npos:end-start);
        if(part.empty() || part.back()==L'.' || part.back()==L' ' ||
            part.find_first_of(L"<>:\"|?*")!=part.npos)
            throw std::runtime_error("Unsafe ZIP path");
        for(auto ch:part)if(ch<32)throw std::runtime_error("Unsafe ZIP path");

        const auto base=part.substr(0,part.find(L'.'));
        if(base.size()==3 || base.size()==4) {
            wchar_t lowercase[3];
            for(size_t i=0;i<3;++i)lowercase[i]=static_cast<wchar_t>(towlower(base[i]));
            const std::wstring_view prefix(lowercase,3);
            if((base.size()==3 && (prefix==L"con" || prefix==L"prn" || prefix==L"aux" || prefix==L"nul")) ||
                (base.size()==4 && (prefix==L"com" || prefix==L"lpt") && base[3]>=L'1' && base[3]<=L'9'))
                throw std::runtime_error("Reserved Windows filename");
        }
        if(end==path.npos)break;
        start=end+1;
    }
    return std::filesystem::path(std::move(name));
}
