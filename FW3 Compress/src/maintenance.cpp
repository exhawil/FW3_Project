#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincrypt.h>
#include <restartmanager.h>
#include <appmodel.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include "shell_setup.h"
#include "package_trust.h"
#include "user_setup.h"

using package_trust::verify;

static bool isFile(const std::wstring& path) {
    const auto attr=GetFileAttributesW(path.c_str());
    return attr!=INVALID_FILE_ATTRIBUTES && !(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));
}

static bool hasShellModule(HANDLE process,const std::wstring& dll) {
    std::vector<HMODULE> modules(64);
    DWORD bytes=0;
    for(;;) {
        const auto capacity=static_cast<DWORD>(modules.size()*sizeof(HMODULE));
        if(!K32EnumProcessModules(process,modules.data(),capacity,&bytes)) return false;
        if(bytes<=capacity) break;
        modules.resize(bytes/sizeof(HMODULE));
    }
    wchar_t path[32768];
    for(size_t i=0;i<bytes/sizeof(HMODULE);++i) {
        const auto length=K32GetModuleFileNameExW(process,modules[i],path,_countof(path));
        if(length && length<_countof(path) && _wcsicmp(path,dll.c_str())==0) return true;
    }
    return false;
}

static void closeMenuHost(const std::wstring& dll) {
    if(!isFile(dll)) return;
    wchar_t system[32768];
    const auto length=GetSystemDirectoryW(system,_countof(system));
    if(!length || length>=_countof(system)) verify(ERROR_INVALID_NAME);
    const auto image=std::wstring(system,length)+L"\\dllhost.exe";
    const auto snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(snapshot==INVALID_HANDLE_VALUE) verify(GetLastError());
    const winrt::handle processes{snapshot};
    PROCESSENTRY32W entry{};
    entry.dwSize=sizeof(entry);
    if(!Process32FirstW(processes.get(),&entry)) verify(GetLastError());
    do {
        if(_wcsicmp(entry.szExeFile,L"dllhost.exe")!=0) continue;
        const winrt::handle process{OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ|
            PROCESS_TERMINATE|SYNCHRONIZE,FALSE,entry.th32ProcessID)};
        if(!process) continue;
        wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH+1];
        UINT32 familyLength=_countof(family);
        if(GetPackageFamilyName(process.get(),&familyLength,family)!=ERROR_SUCCESS ||
           _wcsicmp(family,shell_setup::family)!=0) continue;
        wchar_t executable[32768];
        DWORD imageLength=_countof(executable);
        if(!QueryFullProcessImageNameW(process.get(),0,executable,&imageLength) ||
           _wcsicmp(executable,image.c_str())!=0 || !hasShellModule(process.get(),dll)) continue;

        // Keep the same process handle for identity checks and termination.
        if(!TerminateProcess(process.get(),ERROR_SUCCESS)) {
            const auto error=GetLastError();
            if(WaitForSingleObject(process.get(),0)!=WAIT_OBJECT_0) verify(error);
        }
        const auto result=WaitForSingleObject(process.get(),5000);
        if(result!=WAIT_OBJECT_0) verify(result==WAIT_TIMEOUT?ERROR_TIMEOUT:GetLastError());
    } while(Process32NextW(processes.get(),&entry));
    const auto result=GetLastError();
    if(result!=ERROR_NO_MORE_FILES) verify(result);
}

static void waitForShell(const std::wstring& path) {
    if(!isFile(path)) return;
    closeMenuHost(path);
    DWORD session=0;
    wchar_t key[CCH_RM_SESSION_KEY+1]{};
    verify(RmStartSession(&session,0,key));
    struct Session { DWORD handle; ~Session(){RmEndSession(handle);} } guard{session};
    const wchar_t* files[]{path.c_str()};
    verify(RmRegisterResources(session,1,files,0,nullptr,0,nullptr));
    const auto deadline=GetTickCount64()+5000;
    for(;;) {
        UINT needed=0, count=0;
        DWORD reasons=0;
        const auto result=RmGetList(session,&needed,&count,nullptr,&reasons);
        if(result==ERROR_SUCCESS) return;
        if(result!=ERROR_MORE_DATA) verify(result);
        if(GetTickCount64()>=deadline) verify(ERROR_SHARING_VIOLATION);
        Sleep(200);
    }
}



static void maintain(std::wstring_view command,const std::wstring& directory) {
    PWSTR programFiles=nullptr;
    winrt::check_hresult(SHGetKnownFolderPath(FOLDERID_ProgramFiles,0,nullptr,&programFiles));
    const auto expected=std::wstring(programFiles)+L"\\FW3 Compress";
    CoTaskMemFree(programFiles);
    const auto attributes=GetFileAttributesW(directory.c_str());
    if(_wcsicmp(directory.c_str(),expected.c_str())!=0 || (attributes!=INVALID_FILE_ATTRIBUTES &&
        (!(attributes&FILE_ATTRIBUTE_DIRECTORY) || (attributes&FILE_ATTRIBUTE_REPARSE_POINT)))) verify(ERROR_INVALID_NAME);
    const auto dll=directory+L"\\"+shell_setup::dll;
    if(command==L"close-menu-host") {
        closeMenuHost(dll);
    } else if(command==L"unregister" || command==L"verify-registration") {
        shell_setup::deployment::PackageManager manager;
        const auto package=shell_setup::registered(manager,directory);
        if(command==L"unregister") {
            closeMenuHost(dll);
            shell_setup::unregister(manager,package);
            if(shell_setup::registered(manager,directory)) verify(ERROR_INSTALL_FAILURE);
            waitForShell(dll);
        }
        else if(!package) verify(ERROR_NOT_FOUND);
    } else if(command==L"clear") {
        if(GetFileAttributesW(dll.c_str())!=INVALID_FILE_ATTRIBUTES) verify(ERROR_SHARING_VIOLATION);
        const auto status=GetLastError();
        if(status!=ERROR_FILE_NOT_FOUND && status!=ERROR_PATH_NOT_FOUND) verify(status);
        auto path=directory;
        if(GetFileAttributesW(directory.c_str())!=INVALID_FILE_ATTRIBUTES) verify(shell_setup::removeLegacyBackups(directory,path));
    } else if(command==L"register" || command==L"restore") {
        const bool filesPresent=isFile(directory+L"\\"+shell_setup::dll) && isFile(directory+L"\\"+shell_setup::msix);
        if(command==L"restore" && !filesPresent) return;
        if(!filesPresent) verify(ERROR_FILE_NOT_FOUND);
        user_setup::verifyDirectory(HKEY_CURRENT_USER,directory);
        package_trust::verifySignature(directory+L"\\"+shell_setup::msix);
        shell_setup::deployment::PackageManager manager;
        if(!shell_setup::registered(manager,directory)) shell_setup::registerPackage(manager,directory);
        if(!shell_setup::registered(manager,directory)) verify(ERROR_NOT_FOUND);
        user_setup::install(HKEY_CURRENT_USER,directory);
        if(command==L"register") user_setup::shortcut(directory,false);
    } else if(command==L"uninstall") {
        user_setup::verifyDirectory(HKEY_CURRENT_USER,directory);
        shell_setup::deployment::PackageManager manager;
        closeMenuHost(dll);
        shell_setup::unregister(manager,shell_setup::registered(manager,directory));
        user_setup::uninstall(HKEY_CURRENT_USER,directory);
        user_setup::shortcut(directory,false);
    } else if(command==L"trust") package_trust::trust(directory);
    else if(command==L"untrust") package_trust::untrust();
    else verify(ERROR_INVALID_PARAMETER);
}

int WINAPI wWinMain(HINSTANCE,HINSTANCE,LPWSTR,int) {
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv || argc!=3) {if(argv) LocalFree(argv);return ERROR_INVALID_PARAMETER;}
    const std::wstring command=argv[1], argument=argv[2];
    LocalFree(argv);
    wchar_t dir[32768];
    const auto length=GetFullPathNameW(argument.c_str(),_countof(dir),dir,nullptr);
    if(!length || length>=_countof(dir)) return ERROR_INVALID_NAME;
    try {
        winrt::init_apartment();
        maintain(command,std::wstring(dir,length));
        winrt::uninit_apartment();
        return ERROR_SUCCESS;
    } catch(const winrt::hresult_error& error) { return error.code(); }
}
