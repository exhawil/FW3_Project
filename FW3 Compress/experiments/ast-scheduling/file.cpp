#include "file.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>
#include <system_error>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fw3::ast::io {
namespace {
[[noreturn]] void fail(const char* op) {
#ifdef _WIN32
    throw std::system_error(int(GetLastError()),std::system_category(),op);
#else
    throw std::system_error(errno,std::generic_category(),op);
#endif
}
}

struct OutputBatch::State {
#ifdef _WIN32
    struct Request {
        OVERLAPPED position{};
        HANDLE file=INVALID_HANDLE_VALUE;
        DWORD length=0;
        bool pending=false;
        void finish() {
            if(file==INVALID_HANDLE_VALUE)return;
            DWORD transferred=0,error=ERROR_SUCCESS;
            if(pending) {
                if(!GetOverlappedResult(file,&position,&transferred,TRUE))error=GetLastError();
                else if(transferred!=length)error=ERROR_WRITE_FAULT;
            }
            if(!CloseHandle(file) && !error)error=GetLastError();
            file=INVALID_HANDLE_VALUE;
            pending=false;
            if(error)throw std::system_error(int(error),std::system_category(),"complete output");
        }
        void submit(const std::filesystem::path& p,std::span<const std::uint8_t> src) {
            finish();
            position={};
            length=DWORD(src.size());
            file=CreateFileW(p.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
                FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_OVERLAPPED,nullptr);
            if(file==INVALID_HANDLE_VALUE)fail("create output");
            // A dedicated file handle per outstanding request also acts as
            // its wait object. No event allocation or completion thread.
            if(!WriteFile(file,src.data(),length,nullptr,&position) &&
               GetLastError()!=ERROR_IO_PENDING)fail("submit output");
            pending=true;
        }
        ~Request() {try {finish();} catch(...) {}}
    };
    std::array<Request,4> requests;
    std::size_t next=0;
#endif
};

OutputBatch::OutputBatch(bool concurrent) {
#ifdef _WIN32
    if(concurrent)state=std::make_unique<State>();
#else
    (void)concurrent;
#endif
}
OutputBatch::~OutputBatch()=default;
void OutputBatch::submit(const std::filesystem::path& p,std::span<const std::uint8_t> bytes) {
#ifdef _WIN32
    if(state && !bytes.empty() && bytes.size()<=UINT32_MAX) {
        auto& r=state->requests[state->next++%state->requests.size()];
        r.submit(p,bytes);
        return;
    }
#endif
    File file(p,File::Mode::create);
    file.write(0,bytes);
    file.close();
}
void OutputBatch::finish() {
#ifdef _WIN32
    if(state)for(auto& r:state->requests)r.finish();
#endif
}

File::File(const std::filesystem::path& p,Mode mode) {
    const bool create=mode==Mode::create;
#ifdef _WIN32
    concurrent=mode==Mode::parallel_read;
    handle=CreateFileW(p.c_str(),create?GENERIC_WRITE:GENERIC_READ,create?0:FILE_SHARE_READ,
        nullptr,create?CREATE_NEW:OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT|(concurrent?FILE_FLAG_OVERLAPPED:0),nullptr);
    if(handle==INVALID_HANDLE_VALUE)fail("open");
#else
    handle=::open(p.c_str(),O_CLOEXEC|O_NOFOLLOW|(create?O_CREAT|O_EXCL|O_WRONLY:O_RDONLY),0600);
    if(handle<0)fail("open");
#endif
}

File::~File() {
    try {close();} catch(...) {}
}

void File::close() {
#ifdef _WIN32
    const auto h=handle;
    handle=nullptr;
    if(h && !CloseHandle(h))fail("close");
#else
    const auto fd=handle;
    handle=-1;
    if(fd>=0 && ::close(fd)<0)fail("close");
#endif
}

std::uint64_t File::size() const {
#ifdef _WIN32
    LARGE_INTEGER size{};
    if(!GetFileSizeEx(handle,&size))fail("size");
    return size.QuadPart;
#else
    struct stat st{};
    if(fstat(handle,&st))fail("size");
    return st.st_size;
#endif
}

// Explicit offsets remove the shared seek cursor. No unbuffered alignment
// restrictions, no dependence on the caller's thread count.
template<bool Write,bool Concurrent=false,class Handle,class Bytes>
static void transfer(Handle h,std::uint64_t pos,Bytes buf) {
#ifdef _WIN32
    // A shared synchronous handle serializes reads even with explicit offsets.
    // The event must belong to this transfer, not to the shared archive.
    struct Event {
        HANDLE value=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        ~Event(){if(value)CloseHandle(value);}
    };
#endif
    while(!buf.empty()) {
        const auto n=std::min<std::size_t>(buf.size(),1u<<30);
#ifdef _WIN32
        OVERLAPPED at{};
        at.Offset=DWORD(pos);
        at.OffsetHigh=DWORD(pos>>32);
        DWORD done=0;
        if constexpr(Write) {
            if(!WriteFile(h,buf.data(),DWORD(n),&done,&at))fail("write");
        } else if constexpr(Concurrent) {
            Event event;
            if(!event.value)fail("create read event");
            at.hEvent=event.value;
            if(!ReadFile(h,buf.data(),DWORD(n),nullptr,&at) &&
               GetLastError()!=ERROR_IO_PENDING)fail("submit read");
            if(!GetOverlappedResult(h,&at,&done,TRUE))fail("complete read");
        } else if(!ReadFile(h,buf.data(),DWORD(n),&done,&at))fail("read");
#else
        ssize_t done;
        if constexpr(Write)done=pwrite(h,buf.data(),n,pos);
        else done=pread(h,buf.data(),n,pos);
        if(done<0) {
            if(errno==EINTR)continue;
            fail(Write?"write":"read");
        }
#endif
        if(!done)throw std::runtime_error("short transfer");
        buf=buf.subspan(done);
        pos+=done;
    }
}
void File::read(std::uint64_t pos,std::span<std::uint8_t> buf) const {
#ifdef _WIN32
    if(concurrent)return transfer<false,true>(handle,pos,buf);
#endif
    transfer<false>(handle,pos,buf);
}
void File::write(std::uint64_t pos,std::span<const std::uint8_t> buf) const {transfer<true>(handle,pos,buf);}
}
