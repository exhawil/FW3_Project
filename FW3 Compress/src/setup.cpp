#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>
#include "shell_setup.h"
#include "package_trust.h"
#include "user_setup.h"

static bool matchesResource(const std::wstring& path,const BYTE* data,DWORD size) {
    const auto file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                                nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if(file==INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER length{};
    bool same=GetFileSizeEx(file,&length) && length.QuadPart==size;
    BYTE buffer[16384];
    for(DWORD offset=0;same && offset<size;) {
        const auto count=std::min<DWORD>(size-offset,sizeof(buffer));
        DWORD bytes=0;
        same=ReadFile(file,buffer,count,&bytes,nullptr) && bytes==count && std::memcmp(buffer,data+offset,count)==0;
        offset+=count;
    }
    CloseHandle(file);
    return same;
}

static DWORD writeBytes(const std::wstring& path,const BYTE* data,DWORD size) {
    if(matchesResource(path,data,size)) return ERROR_SUCCESS;

    const auto suffix=L"-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    const auto temp=path+L".fw3tmp"+suffix;
    const auto file=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return GetLastError();
    DWORD written=0;
    const bool wrote=WriteFile(file,data,size,&written,nullptr)!=FALSE;
    const auto writeError=wrote?(written==size?ERROR_SUCCESS:ERROR_WRITE_FAULT):GetLastError();
    CloseHandle(file);
    if(writeError!=ERROR_SUCCESS) {
        DeleteFileW(temp.c_str());
        return writeError;
    }

    if(MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING)) return ERROR_SUCCESS;
    const DWORD error=GetLastError();
    DeleteFileW(temp.c_str());
    return error;
}

static DWORD writeResource(int id,const std::wstring& path) {
    const auto resource=FindResourceW(nullptr,MAKEINTRESOURCEW(id),RT_RCDATA);
    if(!resource) return GetLastError();
    const auto loaded=LoadResource(nullptr,resource);
    const auto size=SizeofResource(nullptr,resource);
    const auto data=static_cast<const BYTE*>(LockResource(loaded));
    if(!data || !size) return ERROR_RESOURCE_DATA_NOT_FOUND;
    return writeBytes(path,data,size);
}

struct InstalledFile {
    std::wstring path;
    std::vector<BYTE> bytes;
    bool existed=false;

    DWORD read() {
        const auto file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(file==INVALID_HANDLE_VALUE) {
            const DWORD error=GetLastError();
            return error==ERROR_FILE_NOT_FOUND?ERROR_SUCCESS:error;
        }
        struct File { HANDLE handle; ~File(){CloseHandle(handle);} } guard{file};
        BY_HANDLE_FILE_INFORMATION info{};
        if(!GetFileInformationByHandle(file,&info)) return GetLastError();
        if(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) return ERROR_INVALID_DATA;
        if(info.nFileSizeHigh || info.nFileSizeLow>10000000) return ERROR_FILE_TOO_LARGE;
        bytes.resize(info.nFileSizeLow);
        DWORD read=0;
        if(!bytes.empty() && !ReadFile(file,bytes.data(),info.nFileSizeLow,&read,nullptr)) return GetLastError();
        if(read!=info.nFileSizeLow) return ERROR_READ_FAULT;
        existed=true;
        return ERROR_SUCCESS;
    }
};


static void showWriteError(const std::wstring& path,DWORD error) {
    wchar_t detail[512]{};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,error,0,detail,_countof(detail),nullptr);
    auto message=L"설치 파일을 갱신할 수 없습니다.\n"+path+L"\n\n오류 "+std::to_wstring(error)+L"\n"+detail;
    MessageBoxW(nullptr,message.c_str(),L"FW3 Compress 설치",MB_OK|MB_ICONERROR);
}

static bool replaceShell(const std::wstring& dir) {
    shell_setup::deployment::PackageManager manager;
    const auto old=shell_setup::registered(manager,dir);
    InstalledFile previous{dir+L"\\"+shell_setup::dll};
    if(const auto result=previous.read()) {showWriteError(previous.path,result);return false;}
    shell_setup::unregister(manager,old);
    std::wstring path=dir;
    DWORD error=shell_setup::removeLegacyBackups(dir,path);
    if(!error) {path=previous.path;error=shell_setup::deleteWhenIdle(path);}
    const bool deleted=!error;
    if(!error) error=writeResource(7,previous.path);
    if(!error) return true;

    const auto restore=deleted && previous.existed ?
        writeBytes(previous.path,previous.bytes.data(),static_cast<DWORD>(previous.bytes.size())) : ERROR_SUCCESS;
    showWriteError(path,error);
    if(restore) showWriteError(previous.path,restore);
    else if(old) shell_setup::registerPackage(manager,dir);
    return false;
}
static int run(bool verifyOnly){
 const wchar_t* names[]={L"fw3.exe",L"FW3Compress.exe",L"FW3ContextMenu.msix",L"FW3-local-dev.cer",L"zip.ico",L"7z.ico",L"FW3Shell.dll",L"7z.dll",L"7-Zip-LICENSE.txt",L"rar.ico",L"AST-LICENSE.txt",L"FW3Ast.dll"};
 if(verifyOnly){for(int i=1;i<=_countof(names);i++){auto r=FindResourceW(nullptr,MAKEINTRESOURCEW(i),RT_RCDATA);if(!r||!SizeofResource(nullptr,r))return 10+i;}return 0;}
 PWSTR local=nullptr;if(FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFiles,0,nullptr,&local)))return 1;std::wstring dir=std::wstring(local)+L"\\FW3 Compress";CoTaskMemFree(local);DWORD attr=GetFileAttributesW(dir.c_str());if(attr!=INVALID_FILE_ATTRIBUTES){wchar_t installed[32768];DWORD n=sizeof(installed);bool known=RegGetValueW(HKEY_CURRENT_USER,L"Software\\FW3Compress",L"InstallDir",RRF_RT_REG_SZ,nullptr,installed,&n)==ERROR_SUCCESS&&_wcsicmp(installed,dir.c_str())==0;if(!known||!(attr&FILE_ATTRIBUTE_DIRECTORY)||(attr&FILE_ATTRIBUTE_REPARSE_POINT)){MessageBoxW(nullptr,L"기존 설치 폴더를 확인할 수 없어 파일을 보호하기 위해 중단합니다.",L"FW3 Compress 설치",MB_OK|MB_ICONERROR);return 1;}}else if(SHCreateDirectoryExW(nullptr,dir.c_str(),nullptr)!=ERROR_SUCCESS){MessageBoxW(nullptr,L"설치 폴더를 만들 수 없습니다.",L"FW3 Compress 설치",MB_OK|MB_ICONERROR);return 1;}
 constexpr int shellIndex=6;
 auto installFile=[&](int index) {
     const auto path=dir+L"\\"+names[index];
     const DWORD result=writeResource(index+1,path);
     if(result!=ERROR_SUCCESS) showWriteError(path,result);
     return result==ERROR_SUCCESS;
 };
 for(int i=0;i<_countof(names);i++) if(i!=shellIndex && !installFile(i)) return 1;
 package_trust::trust(dir);
 package_trust::verifySignature(dir+L"\\"+shell_setup::msix);
 if(!replaceShell(dir)) return 1;
 shell_setup::deployment::PackageManager manager;
 shell_setup::registerPackage(manager,dir);
 if(!shell_setup::registered(manager,dir)) return 1;
 user_setup::install(HKEY_CURRENT_USER,dir);
 user_setup::shortcut(dir,true);
 for(const auto* name:{L"install.ps1",L"uninstall.ps1",L"install.log"}) {
     const auto path=dir+L"\\"+name;
     if(const DWORD error=shell_setup::deleteWhenIdle(path)) {showWriteError(path,error);return 1;}
 }
 MessageBoxW(nullptr,L"FW3 Compress와 Windows 11 우클릭 메뉴를 설치했습니다. 메뉴가 표시되지 않으면 탐색기를 다시 시작하거나 다시 로그인하세요.",
            L"FW3 Compress 설치",MB_OK|MB_ICONINFORMATION);
 return 0;
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,LPWSTR,int) {
    try {
        winrt::init_apartment();
        const auto result=run(false);
        winrt::uninit_apartment();
        return result;
    } catch(const winrt::hresult_error& error) {
        MessageBoxW(nullptr,error.message().c_str(),L"FW3 Compress 설치",MB_OK|MB_ICONERROR);
        return 1;
    }
}
#ifdef FW3_SETUP_TEST
int wmain(){return run(true);}
#endif
