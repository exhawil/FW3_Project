#include "file.hpp"
#include <algorithm>
#include <array>
#include <random>
#include <stdexcept>
#include <system_error>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <winternl.h>
#include <mutex>
#include <string_view>
#include <unordered_map>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#elif defined(__APPLE__)
#include <stdio.h>
#endif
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

StagedOutput::StagedOutput(const std::filesystem::path& destination)
    :finalPath(destination) {
    namespace fs=std::filesystem;
    if(!destination.has_filename() || destination.filename()=="." || destination.filename()=="..")
        throw std::invalid_argument("invalid destination");
    // Early rejection saves work. The final rename must also reject a target
    // created between this check and the last write.
    if(fs::exists(fs::symlink_status(finalPath)))
        throw fs::filesystem_error("destination exists",finalPath,
            std::make_error_code(std::errc::file_exists));
    std::random_device random;
    auto name=std::string(".fw3-ast-");
    for(unsigned i=0;i<4;++i) {
        auto bits=random();
        for(unsigned j=0;j<8;++j,bits>>=4)name+="0123456789abcdef"[bits&15];
    }
    temporary=destination.parent_path()/(name+".part");
}

void StagedOutput::publish() {
#ifdef _WIN32
    if(!MoveFileExW(temporary.c_str(),finalPath.c_str(),0))fail("publish");
#elif defined(__linux__) && defined(SYS_renameat2)
    constexpr unsigned noReplace=1; // RENAME_NOREPLACE
    if(::syscall(SYS_renameat2,AT_FDCWD,temporary.c_str(),AT_FDCWD,
                 finalPath.c_str(),noReplace)<0) {
        if(errno==EINVAL || errno==ENOSYS || errno==EOPNOTSUPP)
            throw std::system_error(std::make_error_code(std::errc::operation_not_supported),
                                    "filesystem lacks exclusive rename");
        fail("publish");
    }
#elif defined(__APPLE__)
    if(::renamex_np(temporary.c_str(),finalPath.c_str(),RENAME_EXCL)<0)fail("publish");
#else
    throw std::system_error(std::make_error_code(std::errc::operation_not_supported),
                            "exclusive rename");
#endif
}

#ifdef _WIN32
static bool stampHandle(HANDLE file,Modified time) {
    // MSVC's file clock uses FILETIME ticks since 1601.
#ifdef _MSC_VER
    static_assert(std::ratio_equal_v<Modified::period,std::ratio<1,10000000>>);
    auto ticks=time.time_since_epoch().count();
#else
    using Ticks=std::chrono::duration<std::int64_t,std::ratio<1,10000000>>;
    auto ticks=std::chrono::duration_cast<Ticks>(Modified::clock::to_sys(time).time_since_epoch()).count()
               +116444736000000000LL;
#endif
    FILETIME ft{DWORD(ticks),DWORD(std::uint64_t(ticks)>>32)};
    return SetFileTime(file,nullptr,nullptr,&ft)!=0;
}
#endif

void File::setModified(Modified stamp) const {
#ifdef _WIN32
    if(!stampHandle(handle,stamp))fail("set modification time");
#else
    using namespace std::chrono;
    auto t=Modified::clock::to_sys(stamp).time_since_epoch();
    auto s=floor<seconds>(t);
    timespec times[2]={{0,UTIME_OMIT},{time_t(s.count()),long(duration_cast<nanoseconds>(t-s).count())}};
    if(futimens(handle,times)!=0)fail("set modification time");
#endif
}

struct OutputBatch::State {
#ifdef _WIN32
    struct Request {
        OVERLAPPED position{};
        HANDLE file=INVALID_HANDLE_VALUE;
        DWORD length=0;
        std::optional<Modified> modified;
        bool pending=false;
        void finish() {
            if(file==INVALID_HANDLE_VALUE)return;
            DWORD transferred=0,error=ERROR_SUCCESS;
            if(pending) {
                if(!GetOverlappedResult(file,&position,&transferred,TRUE))error=GetLastError();
                else if(transferred!=length)error=ERROR_WRITE_FAULT;
            }
            if(pending && !error && modified && !stampHandle(file,*modified))error=GetLastError();
            if(!CloseHandle(file) && !error)error=GetLastError();
            file=INVALID_HANDLE_VALUE;
            pending=false;
            if(error)throw std::system_error(int(error),std::system_category(),"complete output");
        }
        void submit(const std::filesystem::path& p,std::span<const std::uint8_t> src,std::optional<Modified> stamp) {
            finish();
            modified=stamp;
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
void OutputBatch::submit(const std::filesystem::path& p,std::span<const std::uint8_t> bytes,
                         std::optional<Modified> modified) {
#ifdef _WIN32
    if(state && !bytes.empty() && bytes.size()<=UINT32_MAX) {
        auto& r=state->requests[state->next++%state->requests.size()];
        r.submit(p,bytes,modified);
        return;
    }
#endif
    File file(p,File::Mode::create);
    file.write(0,bytes);
    if(modified)file.setModified(*modified);
    file.close();
}
void OutputBatch::finish() {
#ifdef _WIN32
    if(state)for(auto& r:state->requests)r.finish();
#endif
}

#ifdef _WIN32
struct InputDirectories::State {
    std::mutex lock;
    bool sealed=false;
    std::unordered_map<std::wstring,HANDLE> parents;
    ~State() {
        for(auto& [key,h]:parents)CloseHandle(h);
    }
    HANDLE get(const std::filesystem::path& parent) {
        if(sealed) {
            const auto& cache=parents;
            auto it=cache.find(parent.native());
            return it==cache.end()?nullptr:it->second;
        }
        std::unique_lock guard(lock);
        if(auto it=parents.find(parent.native());it!=parents.end())return it->second;
        // No eviction while another worker is opening a child.
        if(parents.size()>=capacity)return nullptr;
        guard.unlock();
        auto h=CreateFileW(parent.c_str(),FILE_TRAVERSE,
            FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        if(h==INVALID_HANDLE_VALUE)return nullptr;
        try {
            guard.lock();
            if(parents.size()<capacity) {
                auto [it,inserted]=parents.emplace(parent.native(),h);
                if(!inserted)CloseHandle(h);
                return it->second;
            }
        } catch(...) { CloseHandle(h); throw; }
        CloseHandle(h);
        return nullptr;
    }
};

InputDirectories::InputDirectories(std::span<const std::filesystem::path> preferred)
    :state(std::make_unique<State>()) {
    for(auto& path:preferred)state->get(path);
    state->sealed=!preferred.empty();
}

void* InputDirectories::open(const std::filesystem::path& p) {
    if(!p.has_parent_path() || !p.has_filename() ||
       p.native().find(L'\0')!=std::wstring::npos)return nullptr;
    const auto leaf=p.filename();
    const auto& name=leaf.native();
    // Leave special Win32 names and streams to the normal path parser.
    if(name.size()>255 || name.back()==L'.' || name.back()==L' ' ||
       name.find_first_of(L":/\\")!=std::wstring::npos)return nullptr;
    // Keep DOS device aliases, including names followed by extensions,
    // out of the native relative-name path.
    const auto stem=std::wstring_view(name).substr(0,name.find_first_of(L". "));
    auto starts=[&](const wchar_t* prefix) {
        return CompareStringOrdinal(stem.data(),3,prefix,3,TRUE)==CSTR_EQUAL;
    };
    if((stem.size()==3 && (starts(L"CON")||starts(L"AUX")||starts(L"PRN")||starts(L"NUL"))) ||
       (stem.size()==4 && (starts(L"COM")||starts(L"LPT"))) ||
       ((stem.size()==6 || stem.size()==7) && starts(L"CON")))return nullptr;
    auto parent=state->get(p.parent_path());
    if(!parent)return nullptr;
    UNICODE_STRING relative{};
    RtlInitUnicodeString(&relative,name.c_str());
    OBJECT_ATTRIBUTES attributes{};
    InitializeObjectAttributes(&attributes,&relative,OBJ_CASE_INSENSITIVE,parent,nullptr);
    IO_STATUS_BLOCK io{};
    HANDLE h=nullptr;
    const auto status=NtOpenFile(&h,GENERIC_READ|SYNCHRONIZE,
        &attributes,&io,FILE_SHARE_READ,
        FILE_SYNCHRONOUS_IO_NONALERT|FILE_NON_DIRECTORY_FILE|FILE_OPEN_REPARSE_POINT);
    if(status<0)throw std::system_error(int(RtlNtStatusToDosError(status)),
        std::system_category(),"open input");
    return h;
}
#else
InputDirectories::InputDirectories(std::span<const std::filesystem::path>) {}
#endif
InputDirectories::~InputDirectories()=default;
#ifdef _WIN32
File::File(void* outputHandle) {
    if(!DuplicateHandle(GetCurrentProcess(),outputHandle,GetCurrentProcess(),&handle,0,FALSE,DUPLICATE_SAME_ACCESS))
        fail("duplicate output");
}
#endif

File::File(const std::filesystem::path& p,Mode mode,InputDirectories* directories) {
    const bool create=mode==Mode::create;
#ifdef _WIN32
    if(directories && mode==Mode::read) {
        handle=directories->open(p);
        if(handle)return;
    }
    concurrent=mode==Mode::parallel_read;
    handle=CreateFileW(p.c_str(),create?GENERIC_WRITE:GENERIC_READ,create?0:FILE_SHARE_READ,
        nullptr,create?CREATE_NEW:OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT|(concurrent?FILE_FLAG_OVERLAPPED:0),nullptr);
    if(handle==INVALID_HANDLE_VALUE)fail("open");
#else
    (void)directories;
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
