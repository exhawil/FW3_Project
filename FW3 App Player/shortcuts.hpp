#pragma once
#include "app_identity.hpp"
#include <shobjidl.h>
#include <propkey.h>
#include <wrl/client.h>
#include <wincrypt.h>
#pragma comment(lib,"crypt32.lib")
#pragma comment(lib,"propsys.lib")
namespace androidApp {
using Microsoft::WRL::ComPtr;
struct Apartment {
    HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    ~Apartment(){if(SUCCEEDED(hr))CoUninitialize();}
};
inline fs::path gui(){
    wchar_t path[32768]{};
    GetModuleFileNameW(nullptr,path,32768);
    return fs::path(path).parent_path()/L"FW3AppPlayer.exe";
}
inline S label(const std::string& value,const S& fallback){
    S text(value.size(),0);
    text.resize(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),text.data(),int(text.size())));
    for(auto& c:text)if(c<32||wcschr(L"\\/:*?\"<>|",c)||(c>=0x202a&&c<=0x202e)||(c>=0x2066&&c<=0x2069))c=L'_';
    if(text.size()>70)text.resize(70);
    while(!text.empty()&&(text.back()==L'.'||text.back()==L' '||IS_HIGH_SURROGATE(text.back())))text.pop_back();
    if(text.empty())text=fallback.substr(0,70);
    wchar_t mapping[1024]{};
    if(text.front()==L'.'||text.front()==L' '||QueryDosDeviceW(text.substr(0,text.find(L'.')).c_str(),mapping,1024))
        text=L"Android "+text;
    return text;
}
inline void save(const fs::path& path,const S& text){
    std::ofstream f(path,std::ios::binary);
    f.write(reinterpret_cast<const char*>(text.data()),text.size()*sizeof(wchar_t));
    if(!f)fail("앱 정보 저장 실패");
}
inline bool icon(const fs::path& path,const std::string& encoded){
    DWORD size=0;
    if(encoded.size()>150000||!CryptStringToBinaryA(encoded.c_str(),0,CRYPT_STRING_BASE64,nullptr,&size,nullptr,nullptr)||size<24)return false;
    std::vector<BYTE> png(size);
    if(!CryptStringToBinaryA(encoded.c_str(),0,CRYPT_STRING_BASE64,png.data(),&size,nullptr,nullptr)||
       memcmp(png.data(),"\x89PNG\r\n\x1a\n",8))return false;
    BYTE header[22]={0,0,1,0,1,0,128,128,0,0,1,0,32,0,0,0,0,0,22,0,0,0};
    memcpy(header+14,&size,4);
    std::ofstream out(path,std::ios::binary);
    out.write(reinterpret_cast<const char*>(header),sizeof(header));
    out.write(reinterpret_cast<const char*>(png.data()),size);
    return bool(out);
}
inline fs::path folder(bool desktop){
    PWSTR path{};
    if(FAILED(SHGetKnownFolderPath(desktop?FOLDERID_Desktop:FOLDERID_Programs,0,nullptr,&path)))fail("Windows 바로가기 폴더를 찾지 못했습니다.");
    fs::path dir(path);CoTaskMemFree(path);
    if(!desktop)dir/=L"FW3 Android";
    return dir;
}
inline bool ours(const fs::path& path,const S& pkg){
    ComPtr<IShellLinkW> link;ComPtr<IPersistFile> persist;
    wchar_t target[MAX_PATH]{},args[512]{};
    return SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))&&
        SUCCEEDED(link.As(&persist))&&SUCCEEDED(persist->Load(path.c_str(),STGM_READ))&&
        SUCCEEDED(link->GetPath(target,MAX_PATH,nullptr,SLGP_RAWPATH))&&!_wcsicmp(target,gui().c_str())&&
        SUCCEEDED(link->GetArguments(args,512))&&L"--aosp-app "+pkg==args;
}
inline fs::path previous(const fs::path& dir,const S& pkg,bool desktop){
    S name=read(file(root,pkg,desktop?L".desktop":L".menu"));
    if(name.empty()||name.find_first_of(L"/\\:")!=S::npos||!name.ends_with(L".lnk"))return {};
    auto p=dir/name;
    return fs::exists(p)&&ours(p,pkg)?p:fs::path{};
}
inline void shortcut(const S& pkg,bool desktop){
    const auto name=read(file(root,pkg,L".name"));
    if(name.empty()||name.find_first_of(L"/\\:")!=S::npos)fail("앱 목록을 먼저 동기화하세요.");
    auto dir=folder(desktop);fs::create_directories(dir);
    const auto old=previous(dir,pkg,desktop);
    auto path=dir/(name+L".lnk");
    for(unsigned n=1;fs::exists(path)&&!ours(path,pkg);++n){
        if(n>100)fail("바로가기 이름 충돌");
        path=dir/(name+L" (Android "+std::to_wstring(n)+L").lnk");
    }
    ComPtr<IShellLinkW> link;ComPtr<IPersistFile> persist;ComPtr<IPropertyStore> props;
    auto exe=gui(),ico=file(root,pkg,L".ico");
    auto appId=id(pkg);
    PROPVARIANT value{};value.vt=VT_LPWSTR;value.pwszVal=appId.data();
    if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))||
        FAILED(link->SetPath(exe.c_str()))||FAILED(link->SetArguments((L"--aosp-app "+pkg).c_str()))||
        FAILED(link->SetDescription((L"FW3 Android · "+name).c_str()))||
        FAILED(link->SetIconLocation(fs::exists(ico)?ico.c_str():exe.c_str(),0))||
        FAILED(link.As(&props))||FAILED(props->SetValue(PKEY_AppUserModel_ID,value))||FAILED(props->Commit())||
        FAILED(link.As(&persist))||FAILED(persist->Save(path.c_str(),TRUE)))fail("Windows 바로가기 저장 실패");
    save(file(root,pkg,desktop?L".desktop":L".menu"),path.filename().native());
    if(!old.empty()&&_wcsicmp(old.c_str(),path.c_str()))fs::remove(old);
    SHChangeNotify(SHCNE_UPDATEITEM,SHCNF_PATHW,path.c_str(),nullptr);
}
inline void prune(const std::map<S,S>& present){
    if(!fs::exists(base(root)))return;
    for(auto& item:fs::directory_iterator(base(root))){
        const auto stem=item.path().stem().native();
        if(item.path().extension()!=L".name"||!stem.starts_with(L"app-"))continue;
        const S pkg=stem.substr(4);
        if(!valid(pkg)||present.contains(pkg))continue;
        for(bool desktop:{false,true}){
            auto p=previous(folder(desktop),pkg,desktop);
            if(!p.empty())fs::remove(p);
        }
        for(auto ext:{L".menu",L".desktop",L".ico",L".name"})fs::remove(file(root,pkg,ext));
    }
    auto dir=folder(false);
    if(fs::is_directory(dir)&&fs::is_empty(dir))fs::remove(dir);
}
inline void sync(){
    Apartment apartment;
    auto result=device(L"shell \"if sha256sum /data/local/tmp/fw3-wheel.jar | grep -q ^" FW3_WHEEL_HASH L"; then CLASSPATH=/data/local/tmp/fw3-wheel.jar app_process /system/bin com.fw3.lab.Wheel catalog; fi\"",30000);
    std::istringstream rows(result.text);
    std::map<S,S> present;
    fs::create_directories(base(root));
    std::string line;
    while(!result.code&&std::getline(rows,line)){
        if(line.ends_with('\r'))line.pop_back();
        if(line==":complete"){prune(present);return;}
        auto a=line.find('\t'),b=line.find('\t',a+1);
        if(a==line.npos||b==line.npos)continue;
        S pkg(line.begin(),line.begin()+a);
        if(!valid(pkg))continue;
        auto name=label(line.substr(a+1,b-a-1),pkg);
        present[pkg]=name;
        auto ico=file(root,pkg,L".ico");
        icon(ico,line.substr(b+1));
        save(file(root,pkg,L".name"),name);
        shortcut(pkg,false);
        if(!previous(folder(true),pkg,true).empty())shortcut(pkg,true);
    }
    fail("Android 앱 목록 동기화 실패");
}
}
