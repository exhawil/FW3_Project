#pragma once
#include <filesystem>
#include <string>
#include <string_view>
#include <cwctype>
#include <windows.h>

namespace volumes {
namespace fs=std::filesystem;
inline int compare_paths(std::wstring_view a,std::wstring_view b) noexcept {
    if(a.empty() || b.empty())return int(!a.empty())-int(!b.empty());
    const int order=CompareStringOrdinal(a.data(),static_cast<int>(a.size()),b.data(),static_cast<int>(b.size()),TRUE);
    return order?order-CSTR_EQUAL:a.compare(b);
}
struct PathLess {
    using is_transparent=void;
    bool operator()(std::wstring_view a,std::wstring_view b) const noexcept {return compare_paths(a,b)<0;}
};
inline bool path_starts_with(std::wstring_view path,std::wstring_view prefix) noexcept {
    return path.size()>=prefix.size() && compare_paths(path.substr(0,prefix.size()),prefix)==0;
}
inline std::wstring lower(std::wstring text) {
    for(auto& c:text) c=static_cast<wchar_t>(towlower(c));
    return text;
}
inline bool digits(const std::wstring& s) {
    return !s.empty() && s.size()<=8 && s.find_first_not_of(L"0123456789")==s.npos;
}
struct Name {
    fs::path base;
    bool numbered=false, classic=false;
    unsigned width=0;
};
inline Name parse(const fs::path& path) {
    auto ext=lower(path.extension().wstring());
    auto base=path;
    base.replace_extension();
    auto type=lower(base.extension().wstring());
    if(ext.size()>=4 && digits(ext.substr(1)) && (type==L".zip" || type==L".7z"))
        return {base,true,false,static_cast<unsigned>(ext.size()-1)};
    if(ext.size()>=4 && ext[1]==L'z' && digits(ext.substr(2))) {
        base+=L".zip";
        return {base,false,true,static_cast<unsigned>(ext.size()-2)};
    }
    return {path};
}
inline fs::path part(const Name& name,unsigned n) {
    auto s=std::to_wstring(n);
    if(s.size()<name.width) s.insert(0,name.width-s.size(),L'0');
    auto p=name.base;
    if(name.classic) return p.replace_extension(L".z"+s);
    p+=L"."+s;
    return p;
}
inline bool supported(const fs::path& path) {
    auto n=parse(path);
    auto ext=lower(n.base.extension().wstring());
    return ext==L".zip" || ext==L".7z" || ext==L".rar" || ext==L".ast";
}
}
