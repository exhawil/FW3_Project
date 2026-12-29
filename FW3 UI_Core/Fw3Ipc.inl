#include "Fw3Ipc.hpp"
#include <mutex>
#include <commctrl.h>
#include <array>
#include <vector>
#include <cstring>

namespace fw3::ipc {
namespace {
UINT dispatch_message() {
    static const UINT value=RegisterWindowMessageW(L"FW3.UI.IPC.Dispatch.1");
    return value;
}
bool same_login(HANDLE pipe) {
    ULONG session{};
    DWORD ownSession{};
    if(!GetNamedPipeClientSessionId(pipe,&session)||
       !ProcessIdToSessionId(GetCurrentProcessId(),&ownSession)||session!=ownSession) return false;
    HANDLE a{},b{};
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&a)) return false;
    Handle self(a,CloseHandle);
    if(!ImpersonateNamedPipeClient(pipe)) return false;
    const BOOL opened=OpenThreadToken(GetCurrentThread(),TOKEN_QUERY,TRUE,&b);
    if(!RevertToSelf()) std::terminate();
    if(!opened) return false;
    Handle peer(b,CloseHandle);
    TOKEN_STATISTICS left{},right{};
    DWORD n{};
    if(!GetTokenInformation(a,TokenStatistics,&left,sizeof(left),&n)||
       !GetTokenInformation(b,TokenStatistics,&right,sizeof(right),&n)||
       left.AuthenticationId.HighPart!=right.AuthenticationId.HighPart||
       left.AuthenticationId.LowPart!=right.AuthenticationId.LowPart) return false;
    // Reject callers running at a different integrity level, including split UAC tokens.
    alignas(TOKEN_USER) BYTE x[sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE],y[sizeof(x)];
    for(auto kind:{TokenUser,TokenIntegrityLevel}) {
        if(!GetTokenInformation(a,kind,x,sizeof(x),&n)||!GetTokenInformation(b,kind,y,sizeof(y),&n)||
           !EqualSid(reinterpret_cast<SID_AND_ATTRIBUTES*>(x)->Sid,
                     reinterpret_cast<SID_AND_ATTRIBUTES*>(y)->Sid)) return false;
    }
    return true;
}
struct Request {
    Handle peer{CreateEventW(nullptr,TRUE,FALSE,nullptr),CloseHandle};
    Handle ready{CreateEventW(nullptr,TRUE,FALSE,nullptr),CloseHandle};
    std::array<char,limit> input;
    std::string_view command;
    Reply reply;
};
// The client sends one acknowledgement after reading the response. Start
// that read before UI dispatch so a disconnect wakes the worker immediately.
struct Acknowledgement {
    HANDLE pipe;
    OVERLAPPED io{};
    char value{};
    bool pending{};

    bool begin(HANDLE event) noexcept {
        io.hEvent=event;
        ResetEvent(event);
        pending=!ReadFile(pipe,&value,1,nullptr,&io) && GetLastError()==ERROR_IO_PENDING;
        return pending;
    }
    ~Acknowledgement() {
        if(!pending) return;
        if(!HasOverlappedIoCompleted(&io)) CancelIoEx(pipe,&io);
        DWORD ignored{};
        GetOverlappedResult(pipe,&io,&ignored,TRUE);
    }
};
struct Server {
    HWND window{};
    Handle pipe{nullptr,CloseHandle},stop{CreateEventW(nullptr,TRUE,FALSE,nullptr),CloseHandle};
    Handle event{CreateEventW(nullptr,TRUE,FALSE,nullptr),CloseHandle};
    OVERLAPPED connect{};
    PTP_WAIT wait{};
    std::mutex lock;
    std::shared_ptr<Request> pending;
    Handler handler{};
    void* context{};
    const char* commands="";
    bool dispatching{};

    ~Server() {
        if(!wait) return;
        SetEvent(stop.get());
        {
            std::lock_guard guard(lock);
            SetThreadpoolWait(wait,nullptr,nullptr);
        }
        WaitForThreadpoolWaitCallbacks(wait,TRUE);
        CloseThreadpoolWait(wait);
        CancelIoEx(pipe.get(),&connect);
        DWORD ignored{};
        GetOverlappedResult(pipe.get(),&connect,&ignored,TRUE);
    }
    bool listen() {
        ResetEvent(event.get());
        connect={};
        connect.hEvent=event.get();
        if(!ConnectNamedPipe(pipe.get(),&connect)) {
            const auto code=GetLastError();
            if(code==ERROR_PIPE_CONNECTED) SetEvent(event.get());
            else if(code!=ERROR_IO_PENDING) return false;
        }
        SetThreadpoolWait(wait,event.get(),nullptr);
        return true;
    }
    static void CALLBACK connected(PTP_CALLBACK_INSTANCE,void* context,PTP_WAIT,TP_WAIT_RESULT) noexcept {
        auto& s=*static_cast<Server*>(context);
        try { s.exchange(); } catch(...) { /* disconnected, malformed or idle peer */ }
        std::lock_guard guard(s.lock);
        s.pending.reset();
        DisconnectNamedPipe(s.pipe.get());
        if(WaitForSingleObject(s.stop.get(),0)==WAIT_TIMEOUT) s.listen();
    }
    void exchange() {
        // Read directly into the request. Only expose bytes actually received.
        auto request=std::make_shared_for_overwrite<Request>();
        if(!request->peer||!request->ready) return;
        OVERLAPPED io{};
        io.hEvent=request->peer.get();
        HANDLE p=pipe.get();
        const auto n=complete(p,io,ReadFile(p,request->input.data(),limit,nullptr,&io),2000,stop.get());
        if(!n||!same_login(p)) return;
        request->command={request->input.data(),n};
        if(request->command.find('\0')!=std::string::npos||
           !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,request->command.data(),int(n),nullptr,0)) return;
        Acknowledgement ack{p};
        if(!ack.begin(request->peer.get())) return;
        {
            std::lock_guard guard(lock);
            pending=request;
        }
        // No client pointer, HWND message argument or command ID is ever dereferenced.
        if(!PostMessageW(window,dispatch_message(),0,0)) return;
        HANDLE signals[]{stop.get(),request->peer.get(),request->ready.get()};
        if(WaitForMultipleObjects(3,signals,FALSE,8000)!=WAIT_OBJECT_0+2) return;
        const auto& result=request->reply.json;
        if(result.empty()||result.size()>limit) return;
        // UI dispatch has finished. Its event is free for the outbound write.
        io={}; io.hEvent=request->ready.get();
        ResetEvent(io.hEvent);
        complete(p,io,WriteFile(p,result.data(),DWORD(result.size()),nullptr,&io),2000,stop.get());
        WaitForMultipleObjects(2,signals,FALSE,2000);
    }
    void dispatch() {
        std::shared_ptr<Request> request;
        {
            std::lock_guard guard(lock);
            if(!pending) return;
            request.swap(pending);
        }
        if(WaitForSingleObject(request->peer.get(),0)!=WAIT_TIMEOUT) return;
        const bool nested=dispatching;
        dispatching=true;
        auto& out=request->reply;
        const auto& cmd=request->command;
        try {
            // A nested message loop must not re-enter an outstanding handler.
            if(nested) out.json=R"({"error":"session busy"})";
            else if(cmd=="capabilities") {
                out.json=std::string("{\"protocol\":1,\"commands\":[\"info\",\"windows\",\"status\",\"activate\",\"subscribe\"")
                    +commands+"]}";
            } else if(cmd=="info"||cmd=="status"||cmd=="windows") {
                wchar_t title[512]{},path[MAX_PATH]{};
                GetWindowTextW(window,title,512);
                GetModuleFileNameW(nullptr,path,MAX_PATH);
                const auto base=wcsrchr(path,L'\\');
                out.json="{\"protocol\":1,\"pid\":"+std::to_string(GetCurrentProcessId())+
                    ",\"hwnd\":"+std::to_string(UINT_PTR(window))+",\"app\":"+quote(base?base+1:path)+
                    ",\"title\":"+quote(title)+",\"visible\":"+(IsWindowVisible(window)?"true":"false")+
                    ",\"minimized\":"+(IsIconic(window)?"true":"false")+
                    ",\"enabled\":"+(IsWindowEnabled(window)?"true":"false")+
                    ",\"foreground\":"+(GetForegroundWindow()==window?"true":"false")+"}";
            } else if(cmd=="activate"&&IsWindowVisible(window)&&IsWindowEnabled(window)) {
                if(IsIconic(window)) ShowWindow(window,SW_RESTORE);
                out.json=SetForegroundWindow(window)?"{\"ok\":true}":"{\"error\":\"foreground denied\"}";
            } else if(handler&&IsWindowEnabled(window)) handler(context,cmd,out);
            if(out.json.empty()) out.json="{\"error\":\"unsupported or unavailable command\"}";
        } catch(...) { out.json="{\"error\":\"invalid request or application error\"}"; }
        dispatching=nested;
        SetEvent(request->ready.get());
    }
};
using Owner=std::shared_ptr<Server>;
LRESULT CALLBACK route(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
    auto owner=reinterpret_cast<Owner*>(data);
    if(msg==dispatch_message()) {
        auto keep=*owner;
        keep->dispatch();
        return 0;
    }
    if(msg==WM_NCDESTROY) {
        RemovePropW(w,marker);
        RemoveWindowSubclass(w,route,id);
        delete owner;
    }
    return DefSubclassProc(w,msg,wp,lp);
}
}
void prepare(HWND w) noexcept {
    if(!w||GetAncestor(w,GA_ROOT)!=w||!dispatch_message()) return;
    DWORD_PTR existing{};
    if(GetWindowSubclass(w,route,1,&existing)) return;
    try {
        auto owner=std::make_unique<Owner>(std::make_shared<Server>());
        auto& s=**owner;
        s.window=w;
        if(!s.stop||!s.event) return;
        auto p=CreateNamedPipeW(endpoint(GetCurrentProcessId(),w).c_str(),
            PIPE_ACCESS_DUPLEX|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_REJECT_REMOTE_CLIENTS,1,4096,4096,1000,nullptr);
        if(p==INVALID_HANDLE_VALUE) return;
        s.pipe.reset(p);
        s.wait=CreateThreadpoolWait(Server::connected,&s,nullptr);
        if(!s.wait||!s.listen()||!SetWindowSubclass(w,route,1,DWORD_PTR(owner.get()))) return;
        owner.release();
        SetPropW(w,marker,HANDLE(UINT_PTR(1)));
    } catch(...) { /* IPC availability must not prevent opening a window. */ }
}
void extend(HWND w,void* context,const char* commands,Handler handler) noexcept {
    DWORD_PTR data{};
    if(!GetWindowSubclass(w,route,1,&data)) return;
    auto& server=**reinterpret_cast<Owner*>(data);
    server.context=context;
    server.commands=commands;
    server.handler=handler;
}
}
