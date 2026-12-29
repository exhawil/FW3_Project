#pragma once
#include "Fw3Ipc.hpp"
#include <algorithm>
#include <vector>
#include <utility>

namespace fw3::ipc {
struct Target { HWND window; DWORD pid; };
inline std::vector<Target> targets(DWORD pid=0,HWND window=nullptr) {
    struct Query {
        DWORD pid;
        std::vector<Target> matches;
        void consider(HWND w) {
            if (!GetPropW(w,marker)) return;
            DWORD id{};
            if (GetWindowThreadProcessId(w,&id) && (!pid || pid == id))
                matches.push_back({w,id});
        }
    } query{pid,{}};
    if (window) {
        if (GetAncestor(window,GA_ROOT) == window) query.consider(window);
    } else if (!EnumWindows([](HWND w,LPARAM p) noexcept -> BOOL {
        try { reinterpret_cast<Query*>(p)->consider(w); }
        catch (...) { return FALSE; }
        return TRUE;
    },reinterpret_cast<LPARAM>(&query))) {
        throw std::runtime_error("Cannot enumerate FW3 sessions");
    }
    return std::move(query.matches);
}

inline std::string call(Target t,const std::string& command,Handle* snapshot=nullptr) {
    if(command.empty()||command.size()>limit) throw std::invalid_argument("Invalid command length");
    // The owner must pump its own dispatch message to answer this call.
    if(t.pid==GetCurrentProcessId() && GetWindowThreadProcessId(t.window,nullptr)==GetCurrentThreadId())
        throw std::logic_error("Cannot call an IPC window on its owning thread");
    auto name=endpoint(t.pid,t.window);
    Handle pipe(nullptr,CloseHandle);
    const auto deadline=GetTickCount64()+2500;
    for(;;) {
        auto h=CreateFileW(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
        if(h!=INVALID_HANDLE_VALUE) { pipe.reset(h); break; }
        const auto error = GetLastError();
        const auto now = GetTickCount64();
        if(error!=ERROR_PIPE_BUSY || now>=deadline || !WaitNamedPipeW(name.c_str(),DWORD(deadline-now)))
            throw std::runtime_error("Session unavailable, busy or access denied");
    }
    ULONG pid{};
    DWORD mode=PIPE_READMODE_MESSAGE;
    if(!GetNamedPipeServerProcessId(pipe.get(),&pid)||pid!=t.pid||
       !SetNamedPipeHandleState(pipe.get(),&mode,nullptr,nullptr)) throw std::runtime_error("Invalid endpoint");
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr),CloseHandle);
    if(!event) throw std::runtime_error("Cannot create IPC event");
    OVERLAPPED io{};
    io.hEvent=event.get();
    HANDLE p=pipe.get();
    if(command=="activate") AllowSetForegroundWindow(t.pid);
    complete(p,io,WriteFile(p,command.data(),DWORD(command.size()),nullptr,&io),2000);
    std::string reply(limit,'\0');
    io={}; io.hEvent=event.get();
    reply.resize(complete(p,io,ReadFile(p,reply.data(),limit,nullptr,&io),10000));
    Handle mapping(nullptr,CloseHandle);
    if(snapshot&&reply.starts_with("{\"mapping\":\"")) {
        const auto token=reply.substr(12,38);
        if(token.size()!=38||token.front()!='{'||token.back()!='}') throw std::runtime_error("Invalid snapshot token");
        mapping.reset(OpenFileMappingA(FILE_MAP_READ,FALSE,("Local\\FW3.Canvas."+token).c_str()));
    }
    io={}; io.hEvent=event.get();
    complete(p,io,WriteFile(p,"+",1,nullptr,&io),1000);
    pipe.reset();
    if(reply.empty()||reply.starts_with("{\"error\"")) throw std::runtime_error(reply.empty()?"Empty IPC response":reply);
    if(snapshot) {
        if(!mapping) throw std::runtime_error("Snapshot unavailable");
        *snapshot=std::move(mapping);
    }
    return reply;
}

}
