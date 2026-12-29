#pragma once
namespace androidApp {
inline bool valid(const S& pkg){
    return !pkg.empty()&&pkg.size()<=200&&pkg.front()!=L'.'&&pkg.back()!=L'.'&&
        pkg.find(L"..")==S::npos&&pkg.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._")==S::npos;
}
inline S id(const S& pkg){
    S result=L"FW3.Android."+pkg;
    if(result.size()<=128)return result;
    unsigned long long hash=14695981039346656037ULL;
    for(auto c:pkg)hash=(hash^c)*1099511628211ULL;
    return result.substr(0,100)+L"."+std::to_wstring(hash);
}
inline fs::path base(const fs::path& dataRoot){return dataRoot/L"Lab"/L"Apps";}
inline fs::path file(const fs::path& dataRoot,const S& pkg,const wchar_t* suffix){
    return base(dataRoot)/(L"app-"+pkg+suffix);
}
inline S read(const fs::path& path){
    std::ifstream f(path,std::ios::binary);
    wchar_t buf[256]{};
    f.read(reinterpret_cast<char*>(buf),sizeof(buf));
    return S(buf,size_t(f.gcount())/sizeof(wchar_t));
}
}
