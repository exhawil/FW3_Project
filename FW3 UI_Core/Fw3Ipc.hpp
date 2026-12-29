#pragma once
#include "Fw3Json.hpp"
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace fw3::ipc {
inline constexpr wchar_t marker[]=L"FW3.UI.IPC.1";
inline constexpr DWORD limit=65536;
using Handle=std::unique_ptr<void,decltype(&CloseHandle)>;
inline std::wstring endpoint(DWORD pid,HWND window) {
    return L"\\\\.\\pipe\\FW3.UI.1."+std::to_wstring(pid)+L"."+std::to_wstring(UINT_PTR(window));
}
using fw3::json::utf8;
using fw3::json::quote;
// Requests are one UTF-8 message. A reply can keep an optional mapping alive
// until the client acknowledges opening it. File paths never cross the pipe.
struct Reply {
    std::string json;
    Handle mapping{nullptr,CloseHandle};
};
using Handler=void(*)(void*,std::string_view,Reply&);
void extend(HWND window,void* context,const char* commands,Handler handler) noexcept;

inline DWORD complete(HANDLE pipe,OVERLAPPED& io,BOOL started,DWORD timeout,HANDLE stop=nullptr) {
    if(!started&&GetLastError()!=ERROR_IO_PENDING) throw std::runtime_error("IPC transport failed");
    HANDLE events[]{io.hEvent,stop};
    if(!started&&WaitForMultipleObjects(stop?2:1,events,FALSE,timeout)!=WAIT_OBJECT_0) {
        CancelIoEx(pipe,&io);
        DWORD ignored{};
        GetOverlappedResult(pipe,&io,&ignored,TRUE);
        throw std::runtime_error("IPC timeout; check state before retrying");
    }
    DWORD bytes{};
    if(!GetOverlappedResult(pipe,&io,&bytes,FALSE)) throw std::runtime_error("IPC transfer failed");
    return bytes;
}
}
