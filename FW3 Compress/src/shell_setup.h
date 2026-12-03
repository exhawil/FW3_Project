#pragma once
#include <windows.h>
#include <shlwapi.h>
#include <string>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Management.Deployment.h>

namespace shell_setup {
namespace deployment=winrt::Windows::Management::Deployment;
using winrt::Windows::ApplicationModel::Package;
inline constexpr wchar_t family[]=L"FW3Compress.ContextMenu_f10zn317dmsn4";
inline constexpr wchar_t dll[]=L"FW3Shell.dll";
inline constexpr wchar_t msix[]=L"FW3ContextMenu.msix";

inline DWORD deleteWhenIdle(const std::wstring& path) {
    const auto deadline=GetTickCount64()+5000;
    for(;;) {
        if(DeleteFileW(path.c_str())) return ERROR_SUCCESS;
        const DWORD error=GetLastError();
        if(error==ERROR_FILE_NOT_FOUND) return ERROR_SUCCESS;
        if((error!=ERROR_ACCESS_DENIED && error!=ERROR_SHARING_VIOLATION) || GetTickCount64()>=deadline) return error;
        Sleep(100);
    }
}

inline bool legacyShellBackup(const wchar_t* name) {
    constexpr wchar_t prefix[]=L"FW3Shell.dll.fw3old-";
    if(_wcsnicmp(name,prefix,_countof(prefix)-1)!=0) return false;
    auto p=name+_countof(prefix)-1;
    const auto digits=[](const wchar_t*& position) {
        const auto start=position;
        while(*position>=L'0' && *position<=L'9') ++position;
        return start!=position;
    };
    return digits(p) && *p++==L'-' && digits(p) && !*p;
}

inline DWORD removeLegacyBackups(const std::wstring& dir,std::wstring& path) {
    WIN32_FIND_DATAW data{};
    const auto search=FindFirstFileW((dir+L"\\FW3Shell.dll.fw3old-*").c_str(),&data);
    if(search==INVALID_HANDLE_VALUE) {
        const DWORD error=GetLastError();
        return error==ERROR_FILE_NOT_FOUND?ERROR_SUCCESS:error;
    }
    DWORD result=ERROR_SUCCESS;
    do {
        if(!legacyShellBackup(data.cFileName) ||
           data.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        path=dir+L"\\"+data.cFileName;
        result=deleteWhenIdle(path);
        if(result!=ERROR_SUCCESS) break;
    } while(FindNextFileW(search,&data));
    if(result==ERROR_SUCCESS && GetLastError()!=ERROR_NO_MORE_FILES) result=GetLastError();
    FindClose(search);
    return result;
}

inline Package registered(const deployment::PackageManager& manager,const std::wstring& dir) {
    for(const auto& package:manager.FindPackagesForUserWithPackageTypes(L"",family,deployment::PackageTypes::Main)) {
        const auto location=package.EffectiveExternalPath();
        if(_wcsicmp(location.c_str(),dir.c_str())!=0)
            throw winrt::hresult_error(E_ACCESSDENIED,L"The existing FW3 menu belongs to a different installation directory.");
        return package;
    }
    return nullptr;
}

inline void check(const deployment::DeploymentResult& result) {
    const auto error=result.ExtendedErrorCode();
    if(error<0) throw winrt::hresult_error(error,result.ErrorText());
}

inline void unregister(const deployment::PackageManager& manager,const Package& package) {
    if(package) check(manager.RemovePackageAsync(package.Id().FullName()).get());
}

inline winrt::Windows::Foundation::Uri fileUri(const std::wstring& path) {
    wchar_t url[4096];
    DWORD size=_countof(url);
    winrt::check_hresult(UrlCreateFromPathW(path.c_str(),url,&size,0));
    return winrt::Windows::Foundation::Uri(url);
}

inline void registerPackage(const deployment::PackageManager& manager,const std::wstring& dir) {
    deployment::AddPackageOptions options;
    options.ExternalLocationUri(fileUri(dir));
    check(manager.AddPackageByUriAsync(fileUri(dir+L"\\"+msix),options).get());
}
}
