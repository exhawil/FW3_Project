#include "deployment.hpp"
#include "packages.hpp"
#include <thread>
namespace fw3::deploy {
using namespace packages;
namespace {
Handle active{nullptr,CloseHandle};
Handle idle{nullptr,CloseHandle};
std::jthread listener;
void listen(std::stop_token stop,fs::path data) {
    const auto path=data/L"배포";
    std::error_code ec;
    fs::create_directories(path,ec);
    if(ec) return;
    Handle dir(CreateFileW(path.c_str(),FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OVERLAPPED|FILE_FLAG_OPEN_REPARSE_POINT,nullptr),CloseHandle);
    Handle quit(CreateEventW(nullptr,TRUE,FALSE,nullptr),CloseHandle),ready(CreateEventW(nullptr,TRUE,FALSE,nullptr),CloseHandle);
    if(dir.get()==INVALID_HANDLE_VALUE || !quit || !ready) return;
    std::stop_callback abort(stop,[&]{SetEvent(quit.get());});
    alignas(DWORD) BYTE buffer[8192];
    OVERLAPPED op{};
    op.hEvent=ready.get();
    auto arm=[&]{
        ResetEvent(op.hEvent);
        return ReadDirectoryChangesW(dir.get(),buffer,sizeof buffer,FALSE,FILE_NOTIFY_CHANGE_FILE_NAME|
            FILE_NOTIFY_CHANGE_LAST_WRITE|FILE_NOTIFY_CHANGE_SIZE,nullptr,&op,nullptr);
    };
    if(!arm()) return;
    HANDLE waits[]{quit.get(),ready.get(),idle.get()};
    bool dirty=false,deferred=false;
    for(;;) {
        // Coalesce writes only while an MSI is being copied. Idle waits have no deadline.
        auto rc=WaitForMultipleObjects(deferred?3:2,waits,FALSE,dirty?650:INFINITE);
        if(rc==WAIT_OBJECT_0+2) { deferred=false;dirty=true;continue; }
        if(rc==WAIT_TIMEOUT) {
            dirty=false;
            deferred=busy_session();
            if(!deferred) {
                auto result=run(data,Action::automatic);
                deferred=!result.ok && busy_session();
                if(!deferred && !result.ok) OutputDebugStringW(result.message.c_str());
            }
            continue;
        }
        DWORD count{};
        if(rc!=WAIT_OBJECT_0+1 || !GetOverlappedResult(dir.get(),&op,&count,FALSE)) break;
        if(!count) dirty=true;
        for(DWORD pos=0;pos<count;) {
            auto& e=*reinterpret_cast<FILE_NOTIFY_INFORMATION*>(buffer+pos);
            if(e.Action==FILE_ACTION_ADDED || e.Action==FILE_ACTION_MODIFIED || e.Action==FILE_ACTION_RENAMED_NEW_NAME) {
                const std::wstring_view file(e.FileName,e.FileNameLength/sizeof(wchar_t));
                if(file.size()>=4 && !_wcsnicmp(file.data()+file.size()-4,L".msi",4)) dirty=true;
            }
            if(!e.NextEntryOffset) break;
            pos+=e.NextEntryOffset;
        }
        if(!arm()) return;
    }
    CancelIoEx(dir.get(),&op);
    DWORD count{};
    GetOverlappedResult(dir.get(),&op,&count,TRUE);
}
}
bool watching(const fs::path& data) {
    std::error_code ec;
    return has_key(data) && fs::is_regular_file(data/L"deploy-watch",ec);
}
void monitor(const fs::path& data) {
    if(!idle) idle.reset(CreateEventW(nullptr,TRUE,!active,L"Global\\FW3.Transfer.Idle"));
    if(watching(data) && idle) listener=std::jthread([data](std::stop_token stop){
        try { listen(stop,data); } catch(const std::exception&) {}
    });
    else listener.request_stop();
}
void watch(const fs::path& data,bool enabled) {
    if(enabled) {
        require(has_key(data),"denied");
        save(data/L"deploy-watch",Bytes{1});
    } else fs::remove(data/L"deploy-watch");
    monitor(data);
}
void activity(bool busy) {
    if(busy && !active) {
        active.reset(CreateEventW(nullptr,TRUE,TRUE,L"Global\\FW3.Transfer.Busy"));
        if(active) SetEvent(active.get());
    }
    if(!busy && active) { ResetEvent(active.get());active.reset(); }
    if(idle) { if(busy) ResetEvent(idle.get());else SetEvent(idle.get()); }
}
}
