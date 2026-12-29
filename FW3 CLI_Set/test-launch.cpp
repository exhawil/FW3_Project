#include "../FW3 UI_Core/Fw3AppLaunch.hpp"
#include "../FW3 UI_Core/Fw3Ipc.hpp"
#include <cstdio>
#include <cstdlib>

int wmain(int argc, wchar_t** argv) {
    namespace app = fw3::app;
    using fw3::ipc::Handle;
    const auto self = app::executable();
    if (argc > 1) {
        if (argc != 4 || *argv[2] || std::wstring_view(argv[3]) != L"한 글\"\\") return 10;
        // A separate inheritable event must not leak into this process.
        SetEvent(reinterpret_cast<HANDLE>(std::wcstoull(argv[1],nullptr,10)));
        wchar_t value[32]{};
        if (!GetEnvironmentVariableW(L"FW3_CHILD_TEST",value,32) || std::wstring_view(value) != L"테스트") return 11;
        if (std::filesystem::current_path() != self.parent_path()) return 12;
        DWORD bytes{};
        if (!WriteFile(GetStdHandle(STD_ERROR_HANDLE),"ok",2,&bytes,nullptr) || bytes != 2) return 13;
        return 37;
    }
    if (fw3::ipc::quote(L"a\t\n\"\\") != "\"a\\u0009\\u000a\\\"\\\\\"") return 1;
    if (fw3::json::quoted_text<wchar_t>(L"한글\t\n\"\\") != L"\"한글\\u0009\\u000a\\\"\\\\\"") return 14;
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    Handle event(CreateEventW(&sa,TRUE,FALSE,nullptr),CloseHandle);
    HANDLE rd{},wr{};
    if (!event || !CreatePipe(&rd,&wr,&sa,0)) return 2;
    Handle reader(rd,CloseHandle), writer(wr,CloseHandle);
    Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr),CloseHandle);
    if (input.get()==INVALID_HANDLE_VALUE) return 3;
    const auto command = app::quote(self.native()) + L" " + std::to_wstring(UINT_PTR(event.get())) +
                         L" " + app::quote(L"") + L" " + app::quote(L"한 글\"\\");
    wchar_t environment[] = L"FW3_CHILD_TEST=테스트\0";
    PROCESS_INFORMATION pi{};
    if (!app::launch_cli_command(self,command,input.get(),wr,wr,pi,CREATE_NO_WINDOW,
                                 self.parent_path().c_str(),environment)) return 4;
    CloseHandle(pi.hThread);
    Handle process(pi.hProcess,CloseHandle);
    writer.reset();
    DWORD status{};
    if (WaitForSingleObject(process.get(),5000)!=WAIT_OBJECT_0 || !GetExitCodeProcess(process.get(),&status)) return 5;
    if (status!=37) return static_cast<int>(status ? status : 6);
    if (WaitForSingleObject(event.get(),0)!=WAIT_TIMEOUT) return 7;
    char bytes[2]{};
    DWORD count{};
    if (!ReadFile(rd,bytes,2,&count,nullptr) || std::string_view(bytes,count)!="ok") return 8;
    std::puts("Launch integration passed");
}
