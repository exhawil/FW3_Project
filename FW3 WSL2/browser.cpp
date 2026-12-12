#include "runtime.hpp"
#include <algorithm>
#include <shellapi.h>
#include <propsys.h>
#include <propkey.h>
#include <wrl.h>

namespace {
// A property belongs to the HWND, so it survives a launcher restart but
// disappears when Edge destroys the window (including HWND reuse).
constexpr auto marker=L"FW3.WSL2.ComfyUI.8188";
using Windows=std::vector<HWND>;
Windows edgeWindows() {
    Windows windows;
    EnumWindows([](HWND h,LPARAM arg)->BOOL {
        wchar_t cls[64]{};
        if(!GetWindow(h,GW_OWNER) && GetClassName(h,cls,64) && !wcscmp(cls,L"Chrome_WidgetWin_1"))
            reinterpret_cast<Windows*>(arg)->push_back(h);
        return TRUE;
    },reinterpret_cast<LPARAM>(&windows));
    return windows;
}
bool appWindow(HWND h) {
    Microsoft::WRL::ComPtr<IPropertyStore> store;
    if(FAILED(SHGetPropertyStoreForWindow(h,IID_PPV_ARGS(&store)))) return false;
    PROPVARIANT value{};
    bool app=SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID,&value)) &&
        value.vt==VT_LPWSTR && value.pwszVal &&
        std::wstring_view(value.pwszVal).starts_with(L"MSEdge.127.0.0.1_/");
    PropVariantClear(&value);
    return app;
}
struct Apartment {
    HRESULT result=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    ~Apartment(){if(SUCCEEDED(result)) CoUninitialize();}
};
}

bool openComfyWindow() {
    Apartment apartment;
    auto previous=edgeWindows();
    for(HWND h:previous) {
        if(GetPropW(h,marker) && appWindow(h)) {
            if(IsIconic(h)) ShowWindowAsync(h,SW_RESTORE);
            SetForegroundWindow(h);
            return true;
        }
    }
    bool launched=false;
    for(int folder:{CSIDL_PROGRAM_FILESX86,CSIDL_PROGRAM_FILES,CSIDL_LOCAL_APPDATA}) {
        wchar_t dir[MAX_PATH]{};
        if(FAILED(SHGetFolderPathW(nullptr,folder,nullptr,0,dir))) continue;
        Text edge=Text(dir)+L"\\Microsoft\\Edge\\Application\\msedge.exe";
        if(GetFileAttributesW(edge.c_str())==INVALID_FILE_ATTRIBUTES) continue;
        if(reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr,L"open",edge.c_str(),
                (L"--app="+Text(url)).c_str(),nullptr,SW_SHOWNORMAL))>32) {launched=true;break;}
    }
    if(!launched) return false;
    // Edge can hand the launch to a running process. Never kill that process
    // or identify a window by page title alone.
    for(int attempt=0;attempt<120;++attempt) {
        for(HWND h:edgeWindows()) {
            if(!IsWindowVisible(h) || std::find(previous.begin(),previous.end(),h)!=previous.end()) continue;
            wchar_t title[1024]{};
            GetWindowTextW(h,title,1024);
            if(!wcsstr(title,L"ComfyUI") && !wcsstr(title,L"127.0.0.1:8188")) continue;
            if(appWindow(h) && SetPropW(h,marker,reinterpret_cast<HANDLE>(1))) return true;
        }
        Sleep(100);
    }
    return false;
}
void closeComfyWindows() {
    Apartment apartment;
    for(HWND h:edgeWindows())
        if(GetPropW(h,marker) && appWindow(h)) PostMessageW(h,WM_CLOSE,0,0);
}
