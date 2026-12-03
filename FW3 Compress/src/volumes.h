#pragma once
#include <filesystem>
#include <string>
#include <cwctype>

namespace volumes {
namespace fs=std::filesystem;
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
    return ext==L".zip" || ext==L".7z" || ext==L".rar";
}
}
