#include <windows.h>
#include <cstdio>
#include <string>

// Run beside the Release preview. Keep unrelated focus changes, exposure and
// real keyboard input out of the test without switching the user's desktop.
static DWORD verify(const std::wstring& preview,wchar_t* desktop,const wchar_t* mode) {
    STARTUPINFOW start{sizeof(start)};
    start.lpDesktop=desktop;
    start.dwFlags=STARTF_USESHOWWINDOW;
    start.wShowWindow=SW_HIDE;
    PROCESS_INFORMATION child{};
    auto command=L"\""+preview+L"\" "+mode;
    if (!CreateProcessW(preview.c_str(),command.data(),nullptr,nullptr,FALSE,0,
                        nullptr,nullptr,&start,&child)) {
        std::printf("CreateProcess failed %lu\n",GetLastError());
        return 1001;
    }
    CloseHandle(child.hThread);
    DWORD result=1002;
    const auto wait=WaitForSingleObject(child.hProcess,30000);
    if (wait==WAIT_OBJECT_0) {
        if (!GetExitCodeProcess(child.hProcess,&result)) result=1003;
    } else if (wait==WAIT_TIMEOUT && TerminateProcess(child.hProcess,1002)) {
        WaitForSingleObject(child.hProcess,5000);
    }
    CloseHandle(child.hProcess);
    return result;
}

int wmain() {
    wchar_t path[MAX_PATH]{};
    const auto length=GetModuleFileNameW(nullptr,path,MAX_PATH);
    if (!length || length>=MAX_PATH) return 1;
    std::wstring preview(path,length);
    preview.resize(preview.find_last_of(L"\\")+1);
    preview+=L"FW3UiPreview.exe";
    wchar_t name[80]{};
    swprintf_s(name,L"FW3DividerTest_%lu_%llu",GetCurrentProcessId(),GetTickCount64());
    const auto desktop=CreateDesktopW(name,nullptr,nullptr,0,GENERIC_ALL,nullptr);
    if (!desktop) {
        std::printf("CreateDesktop failed %lu\n",GetLastError());
        return 2;
    }
    int failures=0;
    for (int pass=1;pass<=10;++pass) {
        for (const auto mode : {L"--verify-pane-keys",L"--verify-frames"}) {
            const auto code=verify(preview,name,mode);
            std::printf("%d %ls %lu\n",pass,mode,code);
            std::fflush(stdout);
            if (code) ++failures;
            if (code>=1000) {
                CloseDesktop(desktop);
                return 5;
            }
        }
    }
    if (!CloseDesktop(desktop)) return 3;
    return failures ? 4 : 0;
}
