#pragma once
#include <windows.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <winrt/base.h>

namespace user_setup {
inline constexpr wchar_t settings[]=L"Software\\FW3Compress";
inline constexpr wchar_t caps[]=L"Software\\FW3Compress\\Capabilities";
inline constexpr wchar_t backups[]=L"Software\\FW3Compress\\IconBackup";
inline constexpr wchar_t apps[]=L"Software\\RegisteredApplications";
inline constexpr wchar_t choices[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts";
inline constexpr const wchar_t* extensions[]{L".zip",L".7z",L".rar",L".ast",L".001",L".z01",L".z001"};

inline void check(LSTATUS result) {
    if(result!=ERROR_SUCCESS) throw winrt::hresult_error(HRESULT_FROM_WIN32(result));
}

inline bool missing(LSTATUS result) {
    return result==ERROR_FILE_NOT_FOUND || result==ERROR_PATH_NOT_FOUND;
}

struct Key {
    HKEY handle=nullptr;
    ~Key(){if(handle) RegCloseKey(handle);}
    Key()=default;
    Key(const Key&)=delete;
    Key& operator=(const Key&)=delete;
};

struct Value { DWORD type=0; std::vector<BYTE> bytes; };

inline std::optional<Value> read(HKEY root,const std::wstring& path,const wchar_t* name) {
    Key key;
    const auto opened=RegOpenKeyExW(root,path.c_str(),0,KEY_QUERY_VALUE,&key.handle);
    if(missing(opened)) return {};
    check(opened);
    Value value;
    DWORD size=0;
    auto result=RegQueryValueExW(key.handle,name,nullptr,&value.type,nullptr,&size);
    if(missing(result)) return {};
    check(result);
    value.bytes.resize(size);
    if(size) {
        result=RegQueryValueExW(key.handle,name,nullptr,&value.type,value.bytes.data(),&size);
        if(missing(result)) return {};
        check(result);
        value.bytes.resize(size);
    }
    return value;
}

inline std::wstring text(const std::optional<Value>& value) {
    if(!value || (value->type!=REG_SZ && value->type!=REG_EXPAND_SZ)) return {};
    std::wstring out(value->bytes.size()/sizeof(wchar_t),L'\0');
    if(!out.empty()) std::memcpy(out.data(),value->bytes.data(),out.size()*sizeof(wchar_t));
    if(const auto end=out.find(L'\0');end!=std::wstring::npos) out.resize(end);
    return out;
}

inline DWORD number(const std::optional<Value>& value,DWORD fallback=0) {
    DWORD result=fallback;
    if(value && value->type==REG_DWORD && value->bytes.size()==sizeof(result))
        std::memcpy(&result,value->bytes.data(),sizeof(result));
    return result;
}

inline void write(HKEY root,const std::wstring& path,const wchar_t* name,DWORD type,const void* data,DWORD size) {
    Key key;
    check(RegCreateKeyExW(root,path.c_str(),0,nullptr,0,KEY_SET_VALUE,nullptr,&key.handle,nullptr));
    check(RegSetValueExW(key.handle,name,0,type,static_cast<const BYTE*>(data),size));
}

inline void writeText(HKEY root,const std::wstring& path,const wchar_t* name,const std::wstring& value) {
    write(root,path,name,REG_SZ,value.c_str(),static_cast<DWORD>((value.size()+1)*sizeof(wchar_t)));
}

inline void writeNumber(HKEY root,const std::wstring& path,const wchar_t* name,DWORD value) {
    write(root,path,name,REG_DWORD,&value,sizeof(value));
}

inline void eraseValue(HKEY root,const std::wstring& path,const wchar_t* name) {
    Key key;
    const auto opened=RegOpenKeyExW(root,path.c_str(),0,KEY_SET_VALUE,&key.handle);
    if(missing(opened)) return;
    check(opened);
    const auto result=RegDeleteValueW(key.handle,name);
    if(!missing(result)) check(result);
}

inline void eraseTree(HKEY root,const std::wstring& path) {
    const auto result=RegDeleteTreeW(root,path.c_str());
    if(!missing(result)) check(result);
}

inline std::vector<std::wstring> subkeys(HKEY root,const std::wstring& path) {
    Key key;
    const auto opened=RegOpenKeyExW(root,path.c_str(),0,KEY_ENUMERATE_SUB_KEYS,&key.handle);
    if(missing(opened)) return {};
    check(opened);
    std::vector<std::wstring> out;
    for(DWORD i=0;;++i) {
        wchar_t name[256];
        DWORD count=_countof(name);
        const auto result=RegEnumKeyExW(key.handle,i,name,&count,nullptr,nullptr,nullptr,nullptr);
        if(result==ERROR_NO_MORE_ITEMS) return out;
        check(result);
        out.emplace_back(name,count);
    }
}

inline bool equal(const std::wstring& a,const std::wstring& b) {
    return _wcsicmp(a.c_str(),b.c_str())==0;
}

inline std::wstring classes(const std::wstring& relative) { return L"Software\\Classes\\"+relative; }
inline bool segment(const std::wstring& key) {return !key.empty() && key.find_first_of(L"\\/")==std::wstring::npos;}
inline std::wstring iconPath(const std::wstring& dir,const std::wstring& extension) {return dir+L"\\"+(extension==L".ast"?L"zip":extension.substr(1))+L".ico";}
inline std::wstring progId(const std::wstring& extension) {return L"FW3Compress"+extension;}
inline std::wstring extensionBackup(const std::wstring& extension) {return std::wstring(backups)+L"\\"+extension.substr(1);}

inline void overrideIcon(HKEY root,const std::wstring& key,const std::wstring& backup,
                         const std::wstring& icon,const std::wstring& prog={}) {
    if(!read(root,backup,L"Existed")) {
        const auto previous=read(root,key,L"");
        if(previous) write(root,backup,L"Value",previous->type,previous->bytes.data(),static_cast<DWORD>(previous->bytes.size()));
        if(!prog.empty()) writeText(root,backup,L"ProgId",prog);
        writeNumber(root,backup,L"Existed",previous?1:0);
    }
    writeText(root,key,L"",icon);
}

inline void restoreIcon(HKEY root,const std::wstring& key,const std::wstring& backup,
                        const std::wstring& dir) {
    const auto exists=read(root,backup,L"Existed");
    if(!exists) return;
    const auto owned=text(read(root,key,L""));
    if(!equal(owned,iconPath(dir,L".zip")) && !equal(owned,iconPath(dir,L".7z")) &&
       !equal(owned,iconPath(dir,L".rar"))) return;
    if(!number(exists)) {
        eraseValue(root,key,L"");
        return;
    }
    auto previous=read(root,backup,L"Value");
    if(!previous) return;
    // Legacy scripts stored the original string kind separately.
    const auto kind=text(read(root,backup,L"Kind"));
    if(equal(kind,L"ExpandString") && previous->type==REG_SZ) previous->type=REG_EXPAND_SZ;
    write(root,key,L"",previous->type,previous->bytes.data(),static_cast<DWORD>(previous->bytes.size()));
}

inline void verifyDirectory(HKEY root,const std::wstring& dir) {
    const auto current=text(read(root,settings,L"InstallDir"));
    if(!current.empty() && !equal(current,dir))
        throw winrt::hresult_error(E_ACCESSDENIED,L"FW3 Compress is registered in a different directory.");
}

inline void install(HKEY root,const std::wstring& dir) {
    verifyDirectory(root,dir);
    writeText(root,settings,L"InstallDir",dir);
    writeText(root,caps,L"ApplicationName",L"FW3 Compress");
    writeText(root,caps,L"ApplicationDescription",L"FW3 Compress archive viewer");
    writeText(root,apps,L"FW3 Compress",caps);
    eraseTree(root,classes(L"*\\shell\\FW3Split"));
    eraseTree(root,classes(L"Directory\\shell\\FW3Split"));
    eraseValue(root,classes(L".fw3\\OpenWithProgids"),L"FW3Compress.fw3");
    eraseValue(root,std::wstring(caps)+L"\\FileAssociations",L".fw3");
    eraseTree(root,classes(L"FW3Compress.fw3"));
    eraseValue(root,settings,L"GpuChunks");

    const auto knownExtensions=subkeys(root,choices);
    for(size_t i=0;i<_countof(extensions);++i) {
        const std::wstring extension=extensions[i];
        const auto id=progId(i<4?extension:L".zip");
        if(i<4) {
            const auto key=classes(id);
            const auto icon=iconPath(dir,extension);
            writeText(root,key,L"",L"FW3 Compress "+extension.substr(1)+L" archive");
            writeText(root,key+L"\\DefaultIcon",L"",icon);
            writeText(root,key+L"\\shell\\open\\command",L"",L"\""+dir+L"\\FW3Compress.exe\" view \"%1\"");
            const auto backup=extensionBackup(extension);
            overrideIcon(root,classes(extension+L"\\DefaultIcon"),backup,icon);

            const auto base=std::wstring(choices)+L"\\";
            const auto handler=text(read(root,base+extension+L"\\UserChoice",L"ProgId"));
            bool shared=!segment(handler) || equal(handler,id);
            for(const auto& other:knownExtensions) {
                if(shared) break;
                if(!equal(other,extension) && equal(text(read(root,base+other+L"\\UserChoice",L"ProgId")),handler)) shared=true;
            }
            if(!shared) {
                const auto active=backup+L"\\ActiveProgId";
                const auto saved=text(read(root,active,L"ProgId"));
                const auto destination=equal(saved,handler)?active:std::wstring(backups)+L"\\Classes\\"+handler;
                overrideIcon(root,classes(handler+L"\\DefaultIcon"),destination,icon,handler);
            }
        }
        writeText(root,classes(extension+L"\\OpenWithProgids"),id.c_str(),L"");
        writeText(root,std::wstring(caps)+L"\\FileAssociations",extension.c_str(),id);
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);
}

inline void uninstall(HKEY root,const std::wstring& dir) {
    verifyDirectory(root,dir);
    for(size_t i=0;i<_countof(extensions);++i) {
        const std::wstring extension=extensions[i];
        eraseValue(root,classes(extension+L"\\OpenWithProgids"),progId(i<4?extension:L".zip").c_str());
        if(i>=4) continue;
        eraseTree(root,classes(progId(extension)));
        const auto backup=extensionBackup(extension);
        restoreIcon(root,classes(extension+L"\\DefaultIcon"),backup,dir);
        const auto active=backup+L"\\ActiveProgId";
        const auto handler=text(read(root,active,L"ProgId"));
        if(segment(handler)) restoreIcon(root,classes(handler+L"\\DefaultIcon"),active,dir);
    }
    const auto previousClasses=std::wstring(backups)+L"\\Classes";
    for(const auto& entry:subkeys(root,previousClasses)) {
        const auto backup=previousClasses+L"\\"+entry;
        const auto handler=text(read(root,backup,L"ProgId"));
        if(segment(handler)) restoreIcon(root,classes(handler+L"\\DefaultIcon"),backup,dir);
    }
    eraseValue(root,classes(L".fw3\\OpenWithProgids"),L"FW3Compress.fw3");
    eraseTree(root,classes(L"FW3Compress.fw3"));
    eraseValue(root,apps,L"FW3 Compress");
    eraseTree(root,caps);
    eraseTree(root,backups);
    eraseValue(root,settings,L"InstallDir");
    SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);
}

inline void shortcut(const std::wstring& dir,bool create) {
    PWSTR programs=nullptr;
    winrt::check_hresult(SHGetKnownFolderPath(FOLDERID_Programs,create?KF_FLAG_CREATE:KF_FLAG_DONT_VERIFY,nullptr,&programs));
    const auto path=std::wstring(programs)+L"\\FW3 Compress.lnk";
    CoTaskMemFree(programs);
    if(!create && GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES) return;
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    winrt::check_hresult(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)));
    Microsoft::WRL::ComPtr<IPersistFile> file;
    winrt::check_hresult(link.As(&file));
    const auto executable=dir+L"\\FW3Compress.exe";
    if(create) {
        winrt::check_hresult(link->SetPath(executable.c_str()));
        winrt::check_hresult(link->SetWorkingDirectory(dir.c_str()));
        winrt::check_hresult(link->SetIconLocation(executable.c_str(),0));
        winrt::check_hresult(file->Save(path.c_str(),TRUE));
    } else if(SUCCEEDED(file->Load(path.c_str(),STGM_READ))) {
        wchar_t target[32768]{};
        if(SUCCEEDED(link->GetPath(target,_countof(target),nullptr,SLGP_RAWPATH)) && equal(target,executable)) {
            file.Reset();link.Reset();
            if(!DeleteFileW(path.c_str())) {
                const DWORD result=GetLastError();
                if(!missing(result)) check(result);
            }
        }
    }
}
}
