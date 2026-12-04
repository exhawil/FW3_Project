#define NOMINMAX
#include <windows.h>
#include <miniz.h>
#include <libdeflate.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <mutex>
#include <set>
#include <thread>
#include <tuple>
#include <span>
#include <vector>
#include <stdexcept>
#include <string>
#include <map>
#include "progress.h"
#include "volumes.h"
namespace fs = std::filesystem;
using namespace std;
static bool changedOnly=false, recovery=false;
static unsigned compressionLevel=1;
static bool autoTune=true, stagedSelection=false;
static SharedProgress* progress=nullptr;
static bool cancelled(){return progress && InterlockedCompareExchange(&progress->cancelled,0,0)!=0;}
static void advance(uint64_t n){if(progress) InterlockedAdd64(&progress->done,(LONG64)n);}
static void set_total(uint64_t n){if(progress) InterlockedExchange64(&progress->total,(LONG64)min<uint64_t>(n,LLONG_MAX));}
static void set_phase(OperationPhase phase){if(progress)InterlockedExchange(&progress->phase,static_cast<LONG>(phase));}
struct Handle { HANDLE h = INVALID_HANDLE_VALUE; ~Handle(){ if(h && h != INVALID_HANDLE_VALUE) CloseHandle(h); } };
static void fail(const char* s){ throw runtime_error(s); }
#include "output_errors.h"
static void require_password_pipe() {
    const auto input=GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode=0;
    if(!input || input==INVALID_HANDLE_VALUE || GetConsoleMode(input,&mode))fail("--password-stdin requires redirected UTF-8 input");
}
struct PathError : runtime_error {
    wstring detail;
    PathError(const char* reason, const wchar_t* message, const fs::path& path, DWORD code=0)
        : runtime_error(reason), detail(wstring(message)+L"\n"+path.wstring()) {
        outputStorageError.capture(code,&path);
        wchar_t description[512]{};
        if(code && FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr,code,0,description,512,nullptr))
            detail+=wstring(L"\n\n")+description;
    }
};
#include "interrupted_work.h"
enum class Conflict { Ask, Overwrite, Skip, Fail };
static Conflict conflictPolicy=Conflict::Ask;
static vector<pair<fs::path,bool>> results;
using PathNames=set<wstring,volumes::PathLess>;
static PathNames includePaths;
#include "conflict_dialog.h"
static bool choose_overwrite(const wstring& message,bool extracting=false){
 if(conflictPolicy==Conflict::Overwrite)return true;if(conflictPolicy==Conflict::Skip)return false;if(conflictPolicy==Conflict::Fail)fail("Name conflict");
 if(progress && extracting){
    compress_ui::DialogDpi dpi;
    ConflictDialog options{message.c_str()};
    auto result=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(200),nullptr,
                                conflictDialog,reinterpret_cast<LPARAM>(&options));
    if(result==-1)fail("Cannot display conflict dialog");
    if(result==yesToAll)conflictPolicy=Conflict::Overwrite;
    if(result==noToAll)conflictPolicy=Conflict::Skip;
    if(result==IDCANCEL){InterlockedExchange(&progress->cancelled,1);fail("Cancelled");}
    return result==IDYES || result==yesToAll;
 }
 if(progress){int r=MessageBoxW(nullptr,(message+L"\n\n예: 덮어쓰기    아니요: 건너뛰기    취소: 작업 중단").c_str(),L"FW3 Compress - 이름 충돌",MB_YESNOCANCEL|MB_ICONWARNING|MB_SETFOREGROUND);if(r==IDYES)return true;if(r==IDNO)return false;InterlockedExchange(&progress->cancelled,1);fail("Cancelled");}
 DWORD mode=0;HANDLE in=GetStdHandle(STD_INPUT_HANDLE);if(in==INVALID_HANDLE_VALUE||!GetConsoleMode(in,&mode))fail("Name conflict: use --on-conflict overwrite, skip, or fail");
 wcerr<<message;if(extracting)wcerr<<L"\n[A] Overwrite all / [N] Skip all";wcerr<<L"\n[O]verwrite / [S]kip / [C]ancel: "<<flush;wchar_t answer[32]{};DWORD read=0;if(!ReadConsoleW(in,answer,31,&read,nullptr))fail("Cannot read conflict choice");if(extracting && towlower(answer[0])==L'a'){conflictPolicy=Conflict::Overwrite;return true;}if(extracting && towlower(answer[0])==L'n'){conflictPolicy=Conflict::Skip;return false;}if(answer[0]==L'o'||answer[0]==L'O')return true;if(answer[0]==L's'||answer[0]==L'S')return false;fail("Cancelled");return false;
}
static atomic<unsigned long> tempCounter{0};
struct TemporaryOutput {
    fs::path path;
    Handle* handle;
    bool done=false;
    TemporaryOutput(const fs::path& dest,Handle* h):handle(h) {
        const auto parent=dest.parent_path();
        const auto prefix=L".fw3tmp-"+to_wstring(GetCurrentProcessId())+L"-";
        const auto filename=dest.filename().wstring();
        for(int i=0;i<100;i++) {
            const auto candidate=prefix+to_wstring(++tempCounter);
            if(volumes::compare_paths(filename,candidate)==0)continue;
            path=parent/candidate;
            h->h=interruptedWork.create_file(InterruptedWork::Kind::file,path,GENERIC_READ|GENERIC_WRITE,FILE_ATTRIBUTE_NORMAL);
            if(h->h!=INVALID_HANDLE_VALUE)return;
            const DWORD code=GetLastError();
            if(code!=ERROR_FILE_EXISTS && code!=ERROR_ALREADY_EXISTS)
                throw PathError("Cannot create temporary output",L"이 위치에 결과 파일을 만들 수 없습니다.",dest,code);
        }
        fail("Cannot reserve a temporary output name");
    }
    void commit(const fs::path& dest,bool overwrite,bool keepInStaging=false) {
        if(cancelled())fail("Cancelled");
        if(keepInStaging)interruptedWork.track(InterruptedWork::Kind::stagedFile,dest,handle->h);
        CloseHandle(handle->h);
        handle->h=INVALID_HANDLE_VALUE;
        if(!MoveFileExW(path.c_str(),dest.c_str(),overwrite?MOVEFILE_REPLACE_EXISTING:0))
            throw PathError("Cannot finalize output file",L"결과 파일을 저장할 수 없습니다.",dest,GetLastError());
        done=true;
    }
    fs::path commitNumbered(const fs::path& requested) {
    CloseHandle(handle->h);
    handle->h=INVALID_HANDLE_VALUE;
    fs::path candidate=requested;
    const auto base=requested.parent_path()/requested.stem();
    const auto extension=requested.extension().wstring();
    for(uint64_t suffix=1;;++suffix){
        if(cancelled())fail("Cancelled");
        if(MoveFileExW(path.c_str(),candidate.c_str(),0)){
            done=true;
            return candidate;
        }
        DWORD code=GetLastError();
        if(out_of_disk_space(code))
            throw PathError("Cannot finalize ZIP",L"ZIP 파일을 저장할 수 없습니다.",candidate,code);
        if(code!=ERROR_FILE_EXISTS && code!=ERROR_ALREADY_EXISTS &&
           GetFileAttributesW(candidate.c_str())==INVALID_FILE_ATTRIBUTES)
            throw PathError("Cannot finalize ZIP",L"ZIP 파일을 저장할 수 없습니다.",candidate,code);
        candidate=base;
        candidate+=L"_"+to_wstring(suffix)+extension;
    }
}
    ~TemporaryOutput() {
        if(done)return;
        if(handle->h==INVALID_HANDLE_VALUE || !InterruptedWork::discard_open(handle->h))
            interruptedWork.failed_removal();
        if(handle->h!=INVALID_HANDLE_VALUE) {
            CloseHandle(handle->h);
            handle->h=INVALID_HANDLE_VALUE;
        }
    }
};
static wstring wide(const string& s, UINT cp=CP_UTF8) {
 int n=MultiByteToWideChar(cp, cp==CP_UTF8?MB_ERR_INVALID_CHARS:0,s.data(),(int)s.size(),nullptr,0); if(!n && !s.empty()) fail("Invalid filename encoding");
 wstring r(n,L'\0'); if(n) MultiByteToWideChar(cp,cp==CP_UTF8?MB_ERR_INVALID_CHARS:0,s.data(),(int)s.size(),r.data(),n); return r;
}
static string utf8(const wstring& s) { int n=WideCharToMultiByte(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0,nullptr,nullptr); string r(n,'\0'); if(n) WideCharToMultiByte(CP_UTF8,0,s.data(),(int)s.size(),r.data(),n,nullptr,nullptr); return r; }
using volumes::lower;
#include "archive_paths.h"
#include "extraction_preview.h"
static bool included(const fs::path& path) {
    if(includePaths.empty()) return true;
    auto key=path.generic_wstring();
    for(;;) {
        if(includePaths.count(key)) return true;
        auto slash=key.rfind(L'/');
        if(slash==wstring::npos) return false;
        key.resize(slash);
    }
}
static fs::path extraction_root(const fs::path& parent,const fs::path& archive,bool rootFile,const PathNames& roots) {
    if(stagedSelection || (!rootFile && roots.size()==1))return parent;
    const auto stem=archive.stem();
    auto candidate=parent/stem;
    for(unsigned suffix=1;;++suffix) {
        DWORD attr=GetFileAttributesW(candidate.c_str());
        if(attr==INVALID_FILE_ATTRIBUTES || (attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return candidate;
        // "song.opus.zip" beside "song.opus" is an ordinary file conflict.
        if(suffix==1 && roots.size()==1 && rootFile && volumes::compare_paths(*roots.begin(),stem.wstring())==0)return parent;
        candidate=parent/(stem.wstring()+L"_"+to_wstring(suffix));
    }
}
template<class Receive>
static void read_manifest_lines(HANDLE manifest,Receive receive) {
    LARGE_INTEGER start{};
    if(GetFileType(manifest)!=FILE_TYPE_DISK || !SetFilePointerEx(manifest,start,nullptr,FILE_BEGIN))fail("Cannot read selection manifest");
    char buffer[65536];
    string line;
    unsigned count=0;
    auto add=[&] {
        if(!count && line.starts_with("\xEF\xBB\xBF"))line.erase(0,3);
        if(!line.empty() && line.back()=='\r')line.pop_back();
        if(line.empty() || ++count>1000000)fail("Invalid selection manifest");
        const int length=static_cast<int>(line.size());
        const int chars=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,line.data(),length,nullptr,0);
        if(!chars)fail("Invalid UTF-8 selection path");
        wstring path(chars,L'\0');
        if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,line.data(),length,path.data(),chars))fail("Invalid UTF-8 selection path");
        receive(move(path));
        line.clear();
    };
    for(;;) {
        if(cancelled())fail("Cancelled");
        DWORD bytes=0;
        if(!ReadFile(manifest,buffer,sizeof(buffer),&bytes,nullptr))fail("Cannot read selection manifest");
        if(!bytes)break;
        const auto* end=buffer+bytes;
        for(const char* next=buffer;next<end;) {
            const auto* newline=static_cast<const char*>(memchr(next,'\n',end-next));
            const auto* stop=newline?newline:end;
            if(line.size()+size_t(stop-next)>131072)fail("Selection path is too long");
            line.append(next,stop-next);
            if(newline)add();
            next=newline?stop+1:end;
        }
    }
    if(!line.empty())add();
    if(!count)fail("Empty selection manifest");
}

static void read_selection(HANDLE manifest,bool staged) {
    read_manifest_lines(manifest,[](wstring path){includePaths.insert(checked_archive_path(move(path)).generic_wstring());});
    if(staged)stagedSelection=true;
}
class ExtractionDirectories {
    set<fs::path> verified;
public:
    void ensure(const fs::path& path) {
        if(!path.has_relative_path() || verified.contains(path))return;
        vector<fs::path> missing;
        for(auto current=path;current.has_relative_path() && !verified.contains(current);current=current.parent_path())
            missing.push_back(current);
        for(auto it=missing.rbegin();it!=missing.rend();++it) {
            const auto& current=*it;
            DWORD attributes=GetFileAttributesW(current.c_str());
            if(attributes==INVALID_FILE_ATTRIBUTES) {
                if(!CreateDirectoryW(current.c_str(),nullptr)) {
                    const auto code=GetLastError();
                    if(code!=ERROR_ALREADY_EXISTS)
                        throw PathError("Cannot create output directory",L"결과 폴더를 만들 수 없습니다.",current,code);
                }
                attributes=GetFileAttributesW(current.c_str());
            }
            if(attributes==INVALID_FILE_ATTRIBUTES || !(attributes&FILE_ATTRIBUTE_DIRECTORY) ||
                (attributes&FILE_ATTRIBUTE_REPARSE_POINT))fail("Unsafe output directory or reparse point");
            verified.insert(current);
        }
    }
};

class ExtractionSources {
    using Identity=tuple<DWORD,DWORD,DWORD>;
    PathNames paths;
    set<Identity> identities;

    static Identity identity(const fs::path& path) {
        Handle file;
        file.h=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,0,nullptr);
        BY_HANDLE_FILE_INFORMATION info{};
        if(file.h==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(file.h,&info))
            throw PathError("Cannot identify archive or destination",L"파일을 확인할 수 없습니다.",path);
        return {info.dwVolumeSerialNumber,info.nFileIndexHigh,info.nFileIndexLow};
    }

public:
    void add(const fs::path& path) {
        if(paths.insert(fs::absolute(path).lexically_normal().generic_wstring()).second)
            identities.insert(identity(path));
    }
    bool contains(const fs::path& path) const {
        return paths.contains(path.lexically_normal().generic_wstring()) || identities.contains(identity(path));
    }
    bool contains(const PreviewStamp& stamp) const {
        return identities.contains({stamp.volume,stamp.indexHigh,stamp.indexLow});
    }
};

struct Mapping { Handle file, map; const unsigned char* data=nullptr; size_t size=0; ~Mapping(){if(data) UnmapViewOfFile(data);} explicit Mapping(const fs::path& p){
 file.h=CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr); if(file.h==INVALID_HANDLE_VALUE) fail("Cannot open ZIP"); LARGE_INTEGER z{}; if(!GetFileSizeEx(file.h,&z)||z.QuadPart<=0 || (uint64_t)z.QuadPart>SIZE_MAX) fail("Invalid ZIP size"); size=(size_t)z.QuadPart; map.h=CreateFileMappingW(file.h,nullptr,PAGE_READONLY,0,0,nullptr); if(!map.h) fail("Cannot map ZIP"); data=(const unsigned char*)MapViewOfFile(map.h,FILE_MAP_READ,0,0,0); if(!data) fail("Cannot map ZIP"); }
};
// miniz readers own central-directory allocations even when the ZIP is mapped.
struct ZipReader : mz_zip_archive {
    explicit ZipReader(const Mapping& map,mz_uint flags=MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY)
        : mz_zip_archive{} {
        if(!mz_zip_reader_init_mem(this,map.data,map.size,flags))fail("Invalid or unsupported ZIP");
    }
    ZipReader(const ZipReader&)=delete;
    ZipReader& operator=(const ZipReader&)=delete;
    ~ZipReader(){mz_zip_reader_end(this);}
};

static string zip_filename(mz_zip_archive& reader,unsigned index) {
    const auto length=mz_zip_reader_get_filename(&reader,index,nullptr,0);
    if(!length || length>32768)fail("Invalid ZIP filename");
    string name(length,'\0');
    if(mz_zip_reader_get_filename(&reader,index,name.data(),length)!=length)fail("Invalid ZIP filename");
    name.pop_back();
    if(name.find('\0')!=string::npos)fail("Invalid ZIP filename");
    return name;
}

static uint16_t u16(const unsigned char* p){return uint16_t(p[0]|(p[1]<<8));}
static uint32_t u32(const unsigned char* p){return uint32_t(u16(p))|(uint32_t(u16(p+2))<<16);}
#include "zip_times.h"

static wstring try_zip_encoding(const string& bytes,UINT codePage) {
    const int length=static_cast<int>(bytes.size());
    const int count=MultiByteToWideChar(codePage,MB_ERR_INVALID_CHARS,bytes.data(),length,nullptr,0);
    if(!count)return {};
    wstring name(count,L'\0');
    if(!MultiByteToWideChar(codePage,MB_ERR_INVALID_CHARS,bytes.data(),length,name.data(),count) ||
       name.find(L'\0')!=wstring::npos)return {};
    return name;
}

static wstring decode_zip_filename(const Mapping& map,mz_zip_archive& zip,const mz_zip_archive_file_stat& entry) {
    const auto raw=zip_filename(zip,entry.m_file_index);
    if(entry.m_bit_flag&0x800)return wide(raw);

    // Info-ZIP Unicode Path stores UTF-8 with a CRC of the original name.
    const auto base=zip.m_central_directory_file_ofs;
    if(base<=map.size && entry.m_central_dir_ofs<=map.size-base) {
        const size_t pos=static_cast<size_t>(base+entry.m_central_dir_ofs);
        if(map.size-pos>=46) {
            const auto* header=map.data+pos;
            const size_t offset=46u+u16(header+28);
            size_t length=u16(header+30);
            if(offset<=map.size-pos && length<=map.size-pos-offset) {
                const auto* field=header+offset;
                while(length>=4) {
                    const size_t size=u16(field+2);
                    if(size>length-4)break;
                    if(u16(field)==0x7075 && size>5 && field[4]==1 &&
                       u32(field+5)==libdeflate_crc32(0,raw.data(),raw.size())) {
                        auto name=try_zip_encoding(string(reinterpret_cast<const char*>(field+9),size-5),CP_UTF8);
                        if(!name.empty())return name;
                    }
                    field+=size+4;
                    length-=size+4;
                }
            }
        }
    }
    if(auto name=try_zip_encoding(raw,CP_UTF8);!name.empty())return name;

    // Prefer legacy Korean or Japanese only when the decoded name has
    // evidence of that script. Ambiguous or Western names fall back to CP437.
    wstring best;
    size_t bestScore=0;
    for(UINT cp:{949u,20932u,932u}) {
        auto name=try_zip_encoding(raw,cp);
        size_t score=0;
        for(wchar_t c:name) {
            if(cp==949 ? (c>=0xac00 && c<=0xd7a3) :
                        ((c>=0x3041 && c<=0x3096) || (c>=0x30a1 && c<=0x30fa)))++score;
        }
        if(score>=2 && score>bestScore) {
            best=move(name);
            bestScore=score;
        }
    }
    return best.empty()?wide(raw,437):best;
}
template<class Worker>
static void run_file_workers(unsigned requested, size_t jobs, Worker& worker) {
    if (!jobs) return;
    const size_t count=min<size_t>(jobs,clamp(requested,1u,64u));
    vector<thread> pool;
    pool.reserve(count-1);
    try {
        for(size_t i=1;i<count;++i) pool.emplace_back(worker);
    } catch(const system_error&) {
        // The current thread and any started workers can drain the same queue.
    }
    worker();
    for(auto& thread:pool) thread.join();
}
static wstring change_summary(size_t added,size_t different,size_t same) {
    if(!changedOnly)return {};
    wstring text=L"추가 "+to_wstring(added)+L"개 · 내용 다름 "+to_wstring(different)+L"개 · 동일 "+to_wstring(same)+L"개";
    wcout<<text<<L"\n";
    return text+L"\n\n";
}
struct ZipNeedsAdvancedReader {};
struct Entry {
    mz_zip_archive_file_stat st{};
    fs::path path;
    unique_ptr<unsigned char[]> compared;
    uint64_t modified=0;
    size_t offset=0;
    bool overwrite=false,completed=false,identical=false;
};
struct StreamOutput {
    HANDLE file;
    const fs::path& destination;
    uint64_t expected,written=0;

    static size_t append(void* context,mz_uint64 offset,const void* data,size_t size) {
        auto& out=*static_cast<StreamOutput*>(context);
        if(offset!=out.written || size>out.expected-out.written)return 0;
        const auto* source=static_cast<const unsigned char*>(data);
        for(size_t left=size;left;) {
            const auto chunk=static_cast<DWORD>(min<size_t>(left,1u<<20));
            if(cancelled() || !write_output(out.file,source,chunk,&out.destination))return 0;
            source+=chunk;
            left-=chunk;
            out.written+=chunk;
            advance(chunk);
        }
        return size;
    }
};
static uint64_t zip_buffer_budget(uint64_t ceiling) {
    constexpr uint64_t MiB=1024*1024;
    MEMORYSTATUSEX memory{sizeof(memory)};
    if(!GlobalMemoryStatusEx(&memory))return 128*MiB;
    return clamp<uint64_t>(memory.ullAvailPhys/8,32*MiB,ceiling);
}

static void commit_zip_file(TemporaryOutput& tmp,const fs::path& dest,const Entry& entry){
    if(cancelled())fail("Cancelled");
    verify_preview_target(dest);
    restore_modified(tmp.handle->h,entry.modified);
    tmp.commit(dest,entry.overwrite);
}
// Each lane owns one reusable buffer. The writer consumes lanes in archive order.
template<class Prepare, class Consume>
static void ordered_blocks(size_t count, size_t lanes, Prepare prepare, Consume consume) {
    if(lanes==1) {
        for(size_t i=0;i<count;++i){prepare(i,0);consume(i,0);}
        return;
    }
    mutex lock;
    condition_variable changed;
    vector<unsigned char> ready(lanes);
    vector<thread> workers;
    workers.reserve(lanes);
    exception_ptr failure;
    bool stopping=false;
    auto produce=[&](size_t lane) {
        try {
            for(size_t i=lane;i<count;i+=lanes) {
                unique_lock<mutex> guard(lock);
                changed.wait(guard,[&]{return stopping || !ready[lane];});
                if(stopping)return;
                guard.unlock();
                prepare(i,lane);
                guard.lock();
                ready[lane]=1;
                changed.notify_all();
            }
        } catch(...) {
            lock_guard<mutex> guard(lock);
            if(!failure)failure=current_exception();
            stopping=true;
            changed.notify_all();
        }
    };
    try {
        for(size_t j=0;j<lanes;++j)workers.emplace_back(produce,j);
        for(size_t i=0;i<count;++i) {
            size_t j=i%lanes;
            unique_lock<mutex> guard(lock);
            changed.wait(guard,[&]{return stopping || ready[j];});
            if(stopping)break;
            guard.unlock();
            consume(i,j);
            guard.lock();
            ready[j]=0;
            changed.notify_all();
        }
    } catch(...) {
        lock_guard<mutex> guard(lock);
        if(!failure)failure=current_exception();
        stopping=true;
        changed.notify_all();
    }
    for(auto& worker:workers)worker.join();
    if(failure)rethrow_exception(failure);
}

static void extract_streamed(ZipReader& reader,const Entry& entry,const fs::path& dest) {
    Handle file;
    TemporaryOutput tmp(dest,&file);
    StreamOutput stream{file.h,dest,entry.st.m_uncomp_size};
    if(!mz_zip_reader_extract_to_callback(&reader,entry.st.m_file_index,StreamOutput::append,&stream,0) ||
       stream.written!=entry.st.m_uncomp_size)
        fail(cancelled()?"Cancelled":"Streaming extraction failed or CRC mismatch");
    commit_zip_file(tmp,dest,entry);
}

static unique_ptr<unsigned char[]> decode_buffered(const Entry& entry,const unsigned char* input,libdeflate_decompressor* decoder) {
    const auto size=static_cast<size_t>(entry.st.m_uncomp_size);
    unique_ptr<unsigned char[]> output(new unsigned char[max<size_t>(1,size)]);
    size_t actual=0;
    if(libdeflate_deflate_decompress(decoder,input,static_cast<size_t>(entry.st.m_comp_size),
        output.get(),size,&actual)!=LIBDEFLATE_SUCCESS || actual!=size)return nullptr;
    return output;
}

static void extract_buffered(const Entry& entry,const unsigned char* input,const fs::path& dest,
                             libdeflate_decompressor* decoder) {
    size_t size=static_cast<size_t>(entry.st.m_uncomp_size);
    unique_ptr<unsigned char[]> decoded;
    const unsigned char* data=input;
    if(entry.st.m_method==0) {
        if(entry.st.m_comp_size!=size) fail("Invalid stored entry");
    } else if(entry.compared) {
        data=entry.compared.get();
    } else {
        decoded=decode_buffered(entry,input,decoder);
        if(!decoded)fail("Deflate data is corrupt");
        data=decoded.get();
    }
    Handle f;
    TemporaryOutput tmp(dest,&f);
    uint32_t crc=0;
    for(size_t pos=0;pos<size;) {
        const auto amount=static_cast<DWORD>(min<size_t>(size-pos,1u<<20));
        if(cancelled()) fail("Cancelled");
        crc=libdeflate_crc32(crc,data+pos,amount);
        if(!write_output(f.h,data+pos,amount,&dest))fail("Cannot write output file");
        pos+=amount;
        advance(amount);
    }
    if(crc!=entry.st.m_crc32) fail("ZIP CRC mismatch");
    commit_zip_file(tmp,dest,entry);
}
#include "zip_read_workers.h"
struct FileComparison {
    HANDLE file;
    uint64_t pos=0;
    unsigned char buffer[32768];

    static size_t compare(void* context,mz_uint64 offset,const void* data,size_t length) {
        auto& state=*static_cast<FileComparison*>(context);
        if(offset!=state.pos)return 0;
        auto* bytes=static_cast<const unsigned char*>(data);
        for(size_t i=0;i<length;) {
            DWORD got=0,n=static_cast<DWORD>(min(length-i,sizeof(state.buffer)));
            if(cancelled() || !ReadFile(state.file,state.buffer,n,&got,nullptr) || got!=n ||
                memcmp(state.buffer,bytes+i,n))return 0;
            i+=n;
        }
        state.pos+=length;
        return length;
    }
};
static void compare_zip_files(const Mapping& m,const ZipReader& zip,const fs::path& output,
                              const vector<Entry*>& jobs,unsigned threads,uint64_t budget) {
    if(jobs.empty())return;
    constexpr uint64_t MiB=1024*1024;
    const auto cacheBudget=budget/4;
    const auto entryLimit=min<uint64_t>(16*MiB,cacheBudget/2);
    const auto directoryBytes=max<uint64_t>(1,m.size-zip.m_central_directory_file_ofs);
    const auto workers=static_cast<unsigned>(max<uint64_t>(1,min<uint64_t>({threads,8,(budget-cacheBudget)/entryLimit,64*MiB/directoryBytes})));
    atomic<size_t> next{0};
    uint64_t cached=0;
    mutex lock;
    exception_ptr error;
    auto worker=[&] {
        try {
            unique_ptr<ZipReader> streamed;
            unique_ptr<libdeflate_decompressor,decltype(&libdeflate_free_decompressor)> decoder(nullptr,libdeflate_free_decompressor);
            for(size_t i;(i=next.fetch_add(1))<jobs.size() && !cancelled();) {
                auto& entry=*jobs[i];
                const auto dest=output/entry.path;
                Handle file;
                file.h=CreateFileW(dest.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
                BY_HANDLE_FILE_INFORMATION info{};
                const auto size=static_cast<size_t>(entry.st.m_uncomp_size);
                if(file.h==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(file.h,&info) ||
                    (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) ||
                    ((uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow)!=size)continue;
                FileComparison compare{file.h};
                if(entry.st.m_method==8 && size>entryLimit) {
                    if(!streamed)streamed=make_unique<ZipReader>(m);
                    entry.identical=mz_zip_reader_extract_to_callback(streamed.get(),entry.st.m_file_index,
                        FileComparison::compare,&compare,0) && compare.pos==size;
                    continue;
                }
                const auto* bytes=m.data+entry.offset;
                unique_ptr<unsigned char[]> decoded;
                if(entry.st.m_method==8) {
                    if(!decoder)decoder.reset(libdeflate_alloc_decompressor());
                    if(!decoder)fail("Cannot allocate comparison decoder");
                    decoded=decode_buffered(entry,bytes,decoder.get());
                    if(!decoded)continue;
                    bytes=decoded.get();
                }else if(entry.st.m_comp_size!=size) {
                    continue;
                }
                entry.identical=FileComparison::compare(&compare,0,bytes,size)==size &&
                    libdeflate_crc32(0,bytes,size)==entry.st.m_crc32;
                if(!entry.identical && decoded) {
                    lock_guard guard(lock);
                    const auto bytesUsed=max<size_t>(1,size);
                    if(bytesUsed<=cacheBudget-cached){cached+=bytesUsed;entry.compared=move(decoded);}
                }
            }
        }catch(...){lock_guard guard(lock);if(!error)error=current_exception();}
    };
    run_file_workers(workers,jobs.size(),worker);
    if(cancelled())fail("Cancelled");
    if(error)rethrow_exception(error);
}
static size_t zip_data_offset(const Mapping& mapping, const mz_zip_archive_file_stat& entry) {
    const uint64_t header = entry.m_local_header_ofs;
    if (header > mapping.size || mapping.size - header < 30 || u32(mapping.data + header) != 0x04034b50)
        fail("Invalid local ZIP header");
    const auto nameAndExtra = size_t(u16(mapping.data + header + 26)) + u16(mapping.data + header + 28);
    if (nameAndExtra > mapping.size - header - 30) fail("Invalid ZIP data range");
    const auto data = static_cast<size_t>(header) + 30 + nameAndExtra;
    if (entry.m_comp_size > mapping.size - data) fail("Invalid ZIP data range");
    return data;
}
static void extract(const fs::path& zip, fs::path output, unsigned threads,const ExtractionSources& sources,bool aggregate=false){
 Mapping m(zip); ZipReader z(m);
 vector<Entry> entries; PathNames names, roots; bool root_file=false;
 auto count=mz_zip_reader_get_num_files(&z); if(count>1000000) fail("Too many ZIP entries");entries.reserve(count);
 for(unsigned i=0;i<count;i++) { Entry e; if(!mz_zip_reader_file_stat(&z,i,&e.st)) fail("Cannot read ZIP entry");
  e.path=checked_archive_path(decode_zip_filename(m,z,e.st));
  if(!names.insert(e.path.generic_wstring()).second)fail("Duplicate ZIP path");
  auto it=e.path.begin(); auto root=it->wstring(); ++it; roots.insert(move(root)); if(it==e.path.end() && !e.st.m_is_directory) root_file=true;
  if(!e.st.m_is_supported)throw ZipNeedsAdvancedReader{};
  if((e.st.m_version_made_by >> 8)==3 && ((e.st.m_external_attr >> 16)&0170000)==0120000) fail("ZIP symlinks are not supported");
  e.offset=zip_data_offset(m,e.st);
  e.modified=zip_modified(m,z,e.st);
  entries.push_back(move(e));
 }
 if(output.empty()) output=fs::absolute(zip).parent_path(); else output=fs::absolute(output);
 output=extraction_root(output,zip,root_file,roots);
 const auto memoryBudget=zip_buffer_budget(256ull*1024*1024);
 if(previewChanges) {
     PreviewDirectories destinations;
     vector<PreviewItem> planned;
     vector<pair<size_t,Entry*>> existing;
     vector<Entry*> compare;
     for(auto& entry:entries) {
         if(cancelled())fail("Cancelled");
         if(entry.st.m_is_directory || !included(entry.path))continue;
         const auto dest=output/entry.path;
         auto [state,stamp]=destinations.destination(dest);
         if(state==PreviewState::replaced && sources.contains(stamp))state=PreviewState::blocked;
         if(state==PreviewState::replaced && stamp.size==entry.st.m_uncomp_size) {
             existing.emplace_back(planned.size(),&entry);
             compare.push_back(&entry);
         }
         planned.push_back({entry.path,state,stamp});
     }
     compare_zip_files(m,z,output,compare,threads,memoryBudget);
     for(const auto& [index,entry]:existing) {
         if(entry->identical)planned[index].state=PreviewState::identical;
         entry->compared.reset();
     }
     if(!apply_extraction_preview(output,planned))return;
 }
 ExtractionDirectories directories;
 directories.ensure(output);
 map<fs::path,uint64_t> directoryTimes;
 vector<Entry*> pending,comparisons;
 for(auto& e:entries) {
    if(cancelled()) fail("Cancelled");
    if(!included(e.path)) {
        if(aggregate && !e.st.m_is_directory) advance(e.st.m_uncomp_size);
        continue;
    }
    auto dest=output/e.path;
    if(e.st.m_is_directory) {
         directories.ensure(dest);
         if(e.modified && !changedOnly)directoryTimes.emplace(dest,e.modified);
        continue;
    }
     directories.ensure(dest.parent_path());
    DWORD attr=GetFileAttributesW(dest.c_str());
    if(attr!=INVALID_FILE_ATTRIBUTES) {
        if(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) fail("Unsafe output conflict");
        if(sources.contains(dest))fail("Cannot overwrite a source archive");
        e.overwrite=changedOnly || choose_overwrite(dest.wstring(),true);
        if(!e.overwrite) {
            if(aggregate) advance(e.st.m_uncomp_size);
            continue;
        }
    }
     if(changedOnly && e.overwrite)comparisons.push_back(&e);
    pending.push_back(&e);
 }
 if(changedOnly) {
     compare_zip_files(m,z,output,comparisons,threads,memoryBudget);
     const auto same=count_if(comparisons.begin(),comparisons.end(),[](const Entry* e){return e->identical;});
     const auto summary=change_summary(pending.size()-comparisons.size(),comparisons.size()-same,same);
     pending.erase(remove_if(pending.begin(),pending.end(),[&](Entry* e){
         if(!e->identical && (!e->overwrite || choose_overwrite(summary+(output/e->path).wstring(),true)))return false;
         e->compared.reset();
         if(aggregate)advance(e->st.m_uncomp_size);
         return true;
    }),pending.end());
 }
 uint64_t total=0,cached=0;
 for(auto* e:pending) {
     if(UINT64_MAX-total<e->st.m_uncomp_size)fail("ZIP size overflow");
     total+=e->st.m_uncomp_size;
     if(e->compared)cached+=max<uint64_t>(1,e->st.m_uncomp_size);
 }
 const auto budget=memoryBudget-cached;
 if(!aggregate) set_total(total);
 set_phase(OperationPhase::processing);
 sort(pending.begin(),pending.end(),[](const Entry* a,const Entry* b){return a->st.m_uncomp_size>b->st.m_uncomp_size;});
 if(threads>1) {
    atomic<bool> stopCopy{false};
    future<void> copy;
    auto startCopy=[&] {
        if(threads<3 || copy.valid() || none_of(pending.begin(),pending.end(),
            [](const Entry* e){return e->st.m_method==0;}))return;
        try {
            copy=async(launch::async,[&] {
                for(auto* e:pending) {
                    if(stopCopy || cancelled())break;
                    if(e->st.m_method!=0)continue;
                    extract_buffered(*e,m.data+e->offset,output/e->path,nullptr);
                    e->completed=true;
                }
            });
        }catch(const system_error&){} // Regular file workers handle the remaining copies.
    };
    try {
        for(auto* e:pending) {
             if(!e->compared && e->st.m_method==8 && e->st.m_uncomp_size>8u*1024*1024 &&
                 extract_indexed(m,z,*e,output/e->path,min<unsigned>(threads,static_cast<unsigned>(budget/(8u*1024*1024))),startCopy))
                e->completed=true;
        }
    }catch(...) {
        stopCopy=true;
        throw; // The future joins before pending or the archive mapping goes out of scope.
    }
    stopCopy=true;
    if(copy.valid())copy.get();
    pending.erase(remove_if(pending.begin(),pending.end(),[](const Entry* e){return e->completed;}),pending.end());
 }
 atomic<size_t> next{0}; size_t stop=pending.size(); atomic<bool> bad{false}; mutex em; string error;
 // Bound the peak output buffer footprint independently of CPU count.
 mutex budgetMutex; condition_variable budgetCv; uint64_t used=0;
 auto worker=[&] {
    unique_ptr<ZipReader> streamReader;
    unique_ptr<libdeflate_decompressor,decltype(&libdeflate_free_decompressor)> decoder(
        libdeflate_alloc_decompressor(),libdeflate_free_decompressor);
    if(!decoder){bad=true;budgetCv.notify_all();return;}
    while(!bad && !cancelled()) {
        const size_t i=next.fetch_add(1);
        if(i>=stop)break;
        auto& entry=*pending[i];
        const bool compressed=entry.st.m_method!=0 && !entry.compared;
        const bool stream=compressed && entry.st.m_uncomp_size>budget;
        const uint64_t need=compressed && !stream?max<uint64_t>(1,entry.st.m_uncomp_size):0;
        if(need) {
            unique_lock<mutex> lock(budgetMutex);
            while(!bad && !cancelled() && used+need>budget)budgetCv.wait_for(lock,chrono::milliseconds(100));
            if(bad || cancelled())break;
            used+=need;
        }
        try {
            const auto dest=output/entry.path;
            if(stream) {
                if(!streamReader)streamReader=make_unique<ZipReader>(m);
                extract_streamed(*streamReader,entry,dest);
            }
            else extract_buffered(entry,m.data+entry.offset,dest,decoder.get());
            entry.compared.reset();
            entry.completed=true;
        } catch(const exception& ex) {
            lock_guard<mutex> lock(em);
            if(!bad.exchange(true))error=ex.what();
        }
        if(need){lock_guard<mutex> lock(budgetMutex);used-=need;}
        if(need || bad)budgetCv.notify_all();
    }
 };
 unsigned workers=threads;
 if(autoTune && pending.size()>=512 && all_of(pending.begin(),pending.end(),[](const Entry* e){return e->st.m_uncomp_size<=65536;})) {
    sort(pending.begin(),pending.end(),[](const Entry* a,const Entry* b){return a->offset<b->offset;});
    double fastest=0;
    for(unsigned n:{1u,2u,4u,8u}) {
        if(n>threads || bad || cancelled())break;
        size_t first=next.load();stop=first+64;
        auto begin=chrono::steady_clock::now();
        run_file_workers(n,64,worker);
        double elapsed=chrono::duration<double>(chrono::steady_clock::now()-begin).count();
        next.store(stop);
        if(!fastest || elapsed<fastest){fastest=elapsed;workers=n;}
    }
    stop=pending.size();
 }
 run_file_workers(workers,pending.size()-min(next.load(),pending.size()),worker); if(cancelled())fail("Cancelled");if(bad) fail(error.empty()?"Extraction failed":error.c_str());
 if(!aggregate)set_phase(OperationPhase::finalizing);
 restore_directory_times(directoryTimes);
 size_t completed=0;fs::path one;for(auto& e:entries)if(e.completed){completed++;one=output/e.path;}if(includePaths.size()==1&&fs::is_directory(output/fs::path(*includePaths.begin()))){results.emplace_back(output/fs::path(*includePaths.begin()),true);}else if(completed||entries.empty()){if(roots.size()==1&&!root_file)results.emplace_back(output/(*roots.begin()),true);else if(completed==1)results.emplace_back(one,false);else results.emplace_back(output,true);}else if(!entries.empty()&&all_of(entries.begin(),entries.end(),[](const Entry& e){return e.st.m_is_directory;})){if(roots.size()==1)results.emplace_back(output/(*roots.begin()),true);else results.emplace_back(output,true);}
 wcout<<L"Extracted to: "<<output.wstring()<<L"\n";
}
struct ZipOutput {
    HANDLE file;
    const fs::path& destination;
    vector<unsigned char> buffer = vector<unsigned char>(128*1024);
    uint64_t start=0;
    size_t used=0;

    bool writeAt(uint64_t offset,const void* source,size_t length) {
        LARGE_INTEGER position;
        position.QuadPart=offset;
        if(!SetFilePointerEx(file,position,nullptr,FILE_BEGIN)) return false;
        auto bytes=static_cast<const unsigned char*>(source);
        while(length) {
            const auto chunk=static_cast<DWORD>(min<size_t>(length,1u<<20));
            if(cancelled() || !write_output(file,bytes,chunk,&destination))return false;
            length-=chunk;
            bytes+=chunk;
        }
        return true;
    }

    bool flush() {
        if(used && !writeAt(start,buffer.data(),used)) return false;
        used=0;
        return true;
    }

    static size_t write(void* context,mz_uint64 offset,const void* data,size_t size) {
        auto& out=*static_cast<ZipOutput*>(context);
        if(cancelled()) return 0;
        if(out.used && (offset!=out.start+out.used || size>out.buffer.size()-out.used)) {
            if(!out.flush()) return 0;
        }
        if(size>=out.buffer.size()) return out.writeAt(offset,data,size)?size:0;
        if(!out.used) out.start=offset;
        if(size) memcpy(out.buffer.data()+out.used,data,size);
        out.used+=size;
        return size;
    }
};
constexpr size_t probeBytes=32*1024;
constexpr uint64_t probeMinimum=1024*1024;

template<class BlockAt>
static bool prefer_store(uint64_t size,libdeflate_compressor* compressor,BlockAt blockAt) {
    if(size<probeMinimum)return false;
    // Limited output capacity makes a nonzero return mean at least 1% savings.
    unsigned char sampleOutput[probeBytes-probeBytes/100-1];
    constexpr unsigned intervals=6;
    for(unsigned i=0;i<=intervals;++i) {
        if(cancelled())fail("Cancelled");
        uint64_t span=size-probeBytes;
        uint64_t offset=span/intervals*i+(span%intervals)*i/intervals;
        if(libdeflate_deflate_compress(compressor,blockAt(offset),probeBytes,sampleOutput,sizeof(sampleOutput)))
            return false;
    }
    return true;
}

static bool prefer_store_file(HANDLE file,uint64_t size,libdeflate_compressor* compressor) {
    unsigned char block[probeBytes];
    return prefer_store(size,compressor,[&](uint64_t offset) {
        LARGE_INTEGER pos;pos.QuadPart=offset;
        DWORD got=0;
        if(!SetFilePointerEx(file,pos,nullptr,FILE_BEGIN) || !ReadFile(file,block,probeBytes,&got,nullptr) || got!=probeBytes)
            fail("Cannot sample input file");
        return block;
    });
}
#include "parallel_zip.h"
#include "incremental_zip.h"
#include "compression_inputs.h"
static void write_zip_directories(mz_zip_archive& z,const vector<ZipDirectory>& directories) {
 for(const auto& directory:directories) {
     ZipTimestamp date(directory.modified);
     if(!mz_zip_writer_add_mem_ex_v2(&z,directory.name.c_str(),nullptr,0,nullptr,0,0,0,0,&date.dos,
         date.bytes(),date.size,date.bytes(),date.size))fail("ZIP write failed");
 }
}

static void write_zip_files(vector<parallel_zip::Input>& files,mz_zip_archive& z,ZipOutput& writer,unsigned threads) {
 const auto budget=zip_buffer_budget(448ull*1024*1024);
 parallel_zip::process(files,z,writer,threads,budget);
 atomic<size_t> next{0}; atomic<bool> bad{false}; mutex lock, budgetLock; condition_variable cv; uint64_t used=0; string error;fs::path failedInput;
 auto worker=[&](){auto* compressor=libdeflate_alloc_compressor(compressionLevel); if(!compressor){bad=true;cv.notify_all();return;} while(!bad&&!cancelled()){size_t i=next.fetch_add(1);if(i>=files.size())break;uint64_t need=0;bool reserved=false;try{const auto& input=files[i];
    const auto size=input.size;
    Handle f;
    parallel_zip::open_input(input,f);
    need=parallel_zip::buffered_bytes(static_cast<size_t>(size));{unique_lock<mutex> l(budgetLock);while(!bad&&!cancelled()&&used+need>budget)cv.wait_for(l,chrono::milliseconds(100));if(bad||cancelled())break;used+=need;reserved=true;}
    const auto length=static_cast<size_t>(size);
    unique_ptr<unsigned char[]> data(new unsigned char[max<size_t>(length,1)]);
    DWORD bytes=0;
    if(size && (!ReadFile(f.h,data.get(),static_cast<DWORD>(size),&bytes,nullptr) || bytes!=size))fail("Cannot read input");
    bool store=compressionLevel==0 || length==0 || prefer_store(size,compressor,[&](uint64_t offset){return data.get()+offset;});
    unique_ptr<unsigned char[]> packed;
    size_t n=0;
    if(!store) {
        const size_t capacity=libdeflate_deflate_compress_bound(compressor,length);
        packed.reset(new unsigned char[capacity]);
        n=libdeflate_deflate_compress(compressor,data.get(),length,packed.get(),capacity);
        if(!n)fail("Compression failed");
        store=n>=length;
    }
    const auto crc=libdeflate_crc32(0,data.get(),length);
    {
        lock_guard<mutex> l(lock);
         ZipTimestamp date(input.modified);
         bool ok=mz_zip_writer_add_mem_ex_v2(&z,input.name.c_str(),store?data.get():packed.get(),store?length:n,
             nullptr,0,store?MZ_ZIP_FLAG_PRECOMPUTED_STORE_CRC:1|MZ_ZIP_FLAG_COMPRESSED_DATA,store?0:length,crc,&date.dos,
             date.bytes(),date.size,date.bytes(),date.size);
        if(!ok)fail(cancelled()?"Cancelled":"ZIP write failed");
    }
    advance(size);
 }
 catch(const exception& ex){lock_guard<mutex> l(lock);if(!bad.exchange(true)){error=ex.what();failedInput=files[i].path;}} if(reserved){lock_guard<mutex> l(budgetLock);used-=need;}cv.notify_all();}libdeflate_free_compressor(compressor);};
 run_file_workers(threads,files.size(),worker);if(cancelled())fail("Cancelled");if(bad){if(!failedInput.empty())throw PathError(error.c_str(),(L"압축 중 오류: "+wide(error,CP_ACP)).c_str(),failedInput);fail("Compression failed");}
}

static void compress(const vector<fs::path>& original,fs::path dest,unsigned threads,bool incremental,bool excludeCommon){
 if(original.empty())fail("Input missing");
 vector<fs::path> inputs;
 map<wstring,size_t,volumes::PathLess> names;
 for(const auto& selected:original) {
     const auto input=normalize_compression_input(selected);
     if(!fs::exists(input))throw PathError("Input missing",L"입력 항목을 찾을 수 없습니다.",input);
     const auto name=input.filename().wstring();
     if(name.empty())fail("Invalid input name");
     const auto [it,added]=names.emplace(name,inputs.size());
     if(added)inputs.push_back(input);
     else if(choose_overwrite(L"압축 파일 안의 최상위 이름이 중복됩니다:\n"+inputs[it->second].wstring()+
         L"\n"+input.wstring()+L"\n\n덮어쓰면 두 번째 항목만 압축합니다."))inputs[it->second]=input;
 }
 fs::path outputParent;
 for(const auto& input:inputs)if(fs::is_directory(input)) {
     if(outputParent.empty())outputParent=fs::weakly_canonical(fs::absolute(dest).parent_path());
     if(output_inside_input(input,outputParent))fail("Output ZIP cannot be inside an input folder");
 }
 using InputFile=parallel_zip::Input;
 vector<InputFile> files;
 vector<ZipDirectory> directories;
 vector<CompressionInput> collected;
 CommonInputs common;
 for(const auto& input:inputs) {
     collect_compression_inputs(input,input.filename(),collected,common,excludeCommon);
 }
 filter_compression_inputs(collected,common,excludeCommon);
 uint64_t total=0;
 for(auto& item:collected) {
    const auto& info=item.info;
    auto name=utf8(item.relative.generic_wstring());
     const auto modified=file_ticks(info.ftLastWriteTime);
    if(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) {
        name+='/';
         directories.push_back({move(name),modified});
        continue;
    }
    if(info.dwFileAttributes&FILE_ATTRIBUTE_DEVICE) fail("Unsupported input");
    uint64_t size=(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
    if(UINT64_MAX-total<size) fail("Input size overflow");
    total+=size;
     files.push_back({move(item.source),move(name),size,modified});
 }
 collected.clear();
 set_total(total);
 Handle updateLock;
 if(incremental) {
    fs::path lockPath=dest;lockPath+=L".fw3update";
    updateLock.h=CreateFileW(lockPath.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    if(updateLock.h==INVALID_HANDLE_VALUE)fail("Cannot reserve ZIP for incremental update");
 }
 const bool updating=incremental && fs::exists(dest);
 unique_ptr<Mapping> previous;
 unique_ptr<ZipReader> previousZip;
 PreviousZipMatch previousMatch;
 UsnCache journal;vector<parallel_zip::Input> snapshot;
 if(updating) {
    const DWORD attr=GetFileAttributesW(dest.c_str());
    if(attr==INVALID_FILE_ATTRIBUTES || attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))fail("Invalid incremental base");
    for(const auto& f:files)if(fs::equivalent(f.path,dest))fail("Cannot replace a ZIP selected as input");
    previous=make_unique<Mapping>(dest);
     previousZip=make_unique<ZipReader>(*previous,0);
 }
 if(incremental){snapshot=files;journal.prepare(dest,snapshot,previous.get());}
 if(updating) {
     previousMatch=compare_previous_zip(*previous,*previousZip,files,directories,threads,journal);
     if(previousMatch.unchanged) {
         results.emplace_back(fs::absolute(dest),false);
         wcout<<L"Unchanged: "<<dest.wstring()<<L"\n";
         return;
     }
 }
 set_phase(OperationPhase::processing);
 Handle out;
 TemporaryOutput tmp(dest,&out);
 ZipOutput writer{out.h,dest};
 mz_zip_archive z{};
 z.m_pWrite=ZipOutput::write;
 z.m_pIO_opaque=&writer;
 if(!mz_zip_writer_init_v2(&z,0,MZ_ZIP_FLAG_WRITE_ZIP64))fail("Cannot create ZIP");
 struct End{mz_zip_archive* z;~End(){mz_zip_writer_end(z);}} end{&z};
 write_zip_directories(z,directories);
 if(updating)reuse_previous_zip(*previousZip,z,files,previousMatch.members);
 write_zip_files(files,z,writer,threads);
 set_phase(OperationPhase::finalizing);
 if(!mz_zip_writer_finalize_archive(&z) || !writer.flush())fail("ZIP finalize failed");
 if(incremental)journal.save(out.h,z.m_archive_size,snapshot);
 if(cancelled())fail("Cancelled");
 if(updating) {
     backup_previous_zip(dest);
     if(cancelled())fail("Cancelled");
     const auto [state,stamp]=preview_file(dest);
     if(state!=PreviewState::replaced)fail("Cannot verify the existing ZIP before replacement");
     previousZip.reset();
     previous.reset();
     const auto [current,observed]=preview_file(dest);
     if(current!=PreviewState::replaced || observed!=stamp)fail("ZIP changed during incremental update");
     tmp.commit(dest,true);
 }else if(incremental)tmp.commit(dest,false);
 else dest=tmp.commitNumbered(dest);
 results.emplace_back(fs::absolute(dest),false);
 wcout<<L"Created: "<<dest.wstring()<<L"\n";
}
struct ListingRow{wstring name;uint64_t size;bool directory;uint64_t packed;int64_t modified;uint64_t modifiedTicks=0;};
#include "advanced_archive.h"
#include "split_writer.h"
#include "zip_update.h"
#include "zip_protect.h"
#include "image_stream.h"
static vector<ListingRow> list_archive(const fs::path& path,bool interactive,bool passwordFromStdin) {
    if(advanced::needed(path))return advanced::Reader(path,interactive,passwordFromStdin).rows;
    Mapping map(path);
    ZipReader reader(map);
    const auto count=mz_zip_reader_get_num_files(&reader);
    if(count>1000000)fail("Too many archive entries");
    vector<ListingRow> rows;
    rows.reserve(count);
    for(unsigned i=0;i<count;++i) {
        mz_zip_archive_file_stat entry{};
        if(!mz_zip_reader_file_stat(&reader,i,&entry))fail("Cannot read ZIP entry");
        const auto modified=zip_modified(map,reader,entry);
        rows.push_back({decode_zip_filename(map,reader,entry),
            entry.m_uncomp_size,entry.m_is_directory!=0,entry.m_comp_size,modified?unix_seconds(modified):0,modified});
    }
    return rows;
}
static void write_json_string(string_view value) {
    constexpr char hex[]="0123456789abcdef";
    cout.put('"');
    for(const unsigned char byte:value) {
        if(byte=='"' || byte=='\\')cout.put('\\').put(static_cast<char>(byte));
        else if(byte<32)cout<<"\\u00"<<hex[byte>>4]<<hex[byte&15];
        else cout.put(static_cast<char>(byte));
    }
    cout.put('"');
}

static void write_json_listing(const vector<ListingRow>& rows) {
    cout.put('[');
    bool first=true;
    for(const auto& row:rows) {
        if(!first)cout.put(',');
        first=false;
        cout<<"{\"path\":";
        write_json_string(utf8(row.name));
        cout<<",\"directory\":"<<(row.directory?"true":"false")<<",\"size\":"<<row.size<<",\"packedSize\":";
        if(row.packed==UINT64_MAX)cout<<"null";
        else cout<<row.packed;
        cout<<",\"modifiedUtc\":";
        FILETIME time{DWORD(row.modifiedTicks),DWORD(row.modifiedTicks>>32)};
        SYSTEMTIME utc{};
        if(row.modifiedTicks && FileTimeToSystemTime(&time,&utc)) {
            char date[40]{};
            sprintf_s(date,"%04u-%02u-%02uT%02u:%02u:%02u.%07uZ",unsigned(utc.wYear),unsigned(utc.wMonth),
                unsigned(utc.wDay),unsigned(utc.wHour),unsigned(utc.wMinute),unsigned(utc.wSecond),
                unsigned(row.modifiedTicks%ticksPerSecond));
            write_json_string(date);
        }else cout<<"null";
        cout.put('}');
    }
    cout<<"]\n";
    if(!cout)fail("Cannot write JSON listing");
}
static void write_listing(HANDLE h,const vector<ListingRow>& rows,bool details) {
    array<unsigned char,65536> buffer;
    DWORD used=0;
    auto flush=[&] {
        DWORD written=0;
        if(!WriteFile(h,buffer.data(),used,&written,nullptr) || written!=used)fail("Cannot write archive listing");
        used=0;
    };
    auto put=[&](const void* data,DWORD bytes) {
        if(bytes>buffer.size()-used)flush();
        memcpy(buffer.data()+used,data,bytes);
        used+=bytes;
    };
    uint32_t count=static_cast<uint32_t>(rows.size());
    put(&count,4);
    for(const auto& row:rows) {
        if(row.name.size()>32767)fail("Filename too long");
        uint32_t length=static_cast<uint32_t>(row.name.size()),directory=row.directory?1:0;
        put(&length,4);
        put(row.name.data(),length*2);
        put(&row.size,8);
        put(&directory,4);
        if(details){put(&row.packed,8);put(&row.modified,8);}
    }
    if(used)flush();
    CloseHandle(h);
}
static void write_results(HANDLE h){DWORD w=0;uint32_t count=(uint32_t)results.size();if(!WriteFile(h,&count,sizeof(count),&w,nullptr)||w!=sizeof(count))fail("Cannot write result metadata");for(auto& item:results){auto path=fs::absolute(item.first).wstring();if(path.size()>32767)fail("Result path too long");uint32_t len=(uint32_t)path.size(),kind=item.second?1:0;if(!WriteFile(h,&kind,4,&w,nullptr)||w!=4||!WriteFile(h,&len,4,&w,nullptr)||w!=4||!WriteFile(h,path.data(),len*2,&w,nullptr)||w!=len*2)fail("Cannot write result metadata");}CloseHandle(h);}
static uint64_t archive_size(const fs::path& path) {
    Mapping map(path);
    ZipReader reader(map);
    uint64_t total=0;
    for(unsigned i=0;i<mz_zip_reader_get_num_files(&reader);++i) {
        mz_zip_archive_file_stat entry{};
        if(!mz_zip_reader_file_stat(&reader,i,&entry) || UINT64_MAX-total<entry.m_uncomp_size)
            fail("Invalid ZIP size");
        if(!entry.m_is_directory)total+=entry.m_uncomp_size;
    }
    return total;
}

static size_t verify_zip(const fs::path& path) {
    Mapping mapping(path);
    ZipReader zip(mapping,0);
    const auto count=mz_zip_reader_get_num_files(&zip);
    if(count>1000000)fail("Too many ZIP entries");
    uint64_t total=0;
    for(unsigned i=0;i<count;++i) {
        if(cancelled())fail("Cancelled");
        mz_zip_archive_file_stat item{};
        if(!mz_zip_reader_file_stat(&zip,i,&item))fail("Invalid ZIP entry");
        if(!item.m_is_supported)throw ZipNeedsAdvancedReader{};
        if(UINT64_MAX-total<item.m_uncomp_size)fail("ZIP size overflow");
        total+=item.m_uncomp_size;
    }
    set_total(total);
    set_phase(OperationPhase::processing);
    for(unsigned i=0;i<count;++i) {
        if(cancelled())fail("Cancelled");
        mz_zip_archive_file_stat item{};
        if(!mz_zip_reader_file_stat(&zip,i,&item))fail("Invalid ZIP entry");
        zip_data_offset(mapping,item);
        const auto* local=mapping.data+item.m_local_header_ofs;
        uint64_t done=0;
        auto consume=[](void* context,mz_uint64 offset,const void*,size_t bytes)->size_t {
            auto& done=*static_cast<uint64_t*>(context);
            if(cancelled() || offset!=done)return 0;
            done+=bytes;
            advance(bytes);
            return bytes;
        };
        if(u16(local+8)!=item.m_method || (!(u16(local+6)&8) && u32(local+14)!=item.m_crc32) ||
            !mz_zip_reader_extract_to_callback(&zip,i,consume,&done,0) || done!=item.m_uncomp_size ||
            (!done && item.m_crc32)) {
            if(cancelled())fail("Cancelled");
            throw PathError("Archive integrity check failed",L"압축 파일의 데이터가 손상되었습니다.",
                decode_zip_filename(mapping,zip,item));
        }
    }
    return count;
}

static void verify_archive(const fs::path& path,bool passwordFromStdin) {
    size_t count=0;
    if(advanced::needed(path))count=advanced::verify(path,passwordFromStdin);
    else try{count=verify_zip(path);}catch(const ZipNeedsAdvancedReader&){count=advanced::verify(path,passwordFromStdin);}
    cout<<"Test passed: "<<utf8(path.wstring())<<" ("<<count<<" entries)\n";
}
static int show_help(ostream& out,int result) {
    out<<"FW3 Compress\n"
        "Usage: fw3 compress <file-or-folder>... [--output <archive>] [--threads <n|auto>] [--level <0-9>]\n"
        "                     [--incremental] [--exclude-common] [--volume-size <bytes> [--recovery]]\n"
        "       fw3 extract <archive>... [--output <dir>] [--threads <n|auto>] [--include <path>] [--include-file <UTF-8 file>]\n"
        "                   [--changed-only | --preview-changes] [--password-stdin] [--on-conflict <ask|overwrite|skip|fail>]\n"
        "       fw3 list <archive> [--json] [--password-stdin]\n"
        "       fw3 test <archive> [--password-stdin]\n"
        "       fw3 update <zip> [--within <member-folder>] [--add <file-or-folder>]... [--remove <member>]...\n"
        "       fw3 protect <zip> --password-stdin\n"
        "       fw3 repair <recovery-file>\n"
        "       fw3 cleanup-interrupted\n"
        "       fw3 --help\n";
    return result;
}

int wmain(int argc,wchar_t** argv) {
    HANDLE listingError=nullptr;
    try {
        if(argc==3 && wstring_view(argv[1])==L"image-stream")return image_stream::run(argv[2]);
        if(argc==2 && wstring_view(argv[1])==L"--help")return show_help(cout,0);
        if(argc==2 && wstring_view(argv[1])==L"cleanup-interrupted") {
            InterruptedWork::recover();
            return 0;
        }
        if(argc<3)return show_help(cerr,1);
        const wstring_view cmd=argv[1];
        vector<fs::path> inputs;
        fs::path output;
        HANDLE resultHandle=nullptr;
        unsigned threads=clamp(thread::hardware_concurrency(),1u,64u);
        uint64_t volumeSize=0;
        bool incremental=false,pathsOnly=false,passwordFromStdin=false,excludeCommon=false,json=false;
        vector<fs::path> addInputs,removals;
        vector<ZipChange> additions;
        fs::path within;
        Handle updateManifest;
        wstring_view updateRevision;
        struct SelectionArg {wstring_view option;const wchar_t* value;};
        vector<SelectionArg> selection;
        for(int i=2;i<argc;++i) {
            const wstring_view a=argv[i];
            if(pathsOnly || !a.starts_with(L"--")){inputs.emplace_back(a);continue;}
            if(a==L"--")pathsOnly=true;
            else if((a==L"--include-file" || a==L"--drag-selection" || a==L"--include-handle") && cmd==L"extract" && i+1<argc)
                selection.push_back({a,argv[++i]});
            else if(a==L"--changed-only")changedOnly=true;
            else if(a==L"--preview-changes" && cmd==L"extract")previewChanges=true;
            else if(a==L"--recovery")recovery=true;
            else if(a==L"--incremental")incremental=true;
            else if(a==L"--exclude-common" && cmd==L"compress")excludeCommon=true;
            else if(a==L"--json" && cmd==L"list")json=true;
            else if(a==L"--password-stdin" && (cmd==L"test" || cmd==L"protect" || cmd==L"extract" || cmd==L"list"))passwordFromStdin=true;
            else if(a==L"--add" && cmd==L"update" && i+1<argc)addInputs.emplace_back(argv[++i]);
            else if(a==L"--remove" && cmd==L"update" && i+1<argc)removals.push_back(zip_member(argv[++i]));
            else if(a==L"--within" && cmd==L"update" && i+1<argc)within=zip_member(argv[++i]);
            else if(a==L"--update-handle" && cmd==L"update" && i+1<argc && updateManifest.h==INVALID_HANDLE_VALUE)
                updateManifest.h=reinterpret_cast<HANDLE>(static_cast<uintptr_t>(stoull(argv[++i])));
            else if(a==L"--update-revision" && (cmd==L"update" || cmd==L"protect") && i+1<argc)
                updateRevision=argv[++i];
            else if(a==L"--level" && cmd==L"compress" && i+1<argc) {
                const wstring_view value=argv[++i];
                if(value.size()!=1 || value[0]<L'0' || value[0]>L'9')fail("Compression level must be 0 through 9");
                compressionLevel=value[0]-L'0';
            }else if(a==L"--volume-size" && i+1<argc) {
                const wstring size=argv[++i];
                if(size.empty() || size.find_first_not_of(L"0123456789")!=wstring::npos ||
                    !(volumeSize=stoull(size)) || volumeSize>INT64_MAX)fail("Invalid volume size in bytes");
            }else if(a==L"--include" && i+1<argc) {
                includePaths.insert(checked_archive_path(argv[++i]).generic_wstring());
            }else if(a==L"--on-conflict" && i+1<argc) {
                const wstring_view policy=argv[++i];
                if(policy==L"ask")conflictPolicy=Conflict::Ask;
                else if(policy==L"overwrite")conflictPolicy=Conflict::Overwrite;
                else if(policy==L"skip")conflictPolicy=Conflict::Skip;
                else if(policy==L"fail")conflictPolicy=Conflict::Fail;
                else fail("Invalid conflict policy");
            }else if(a==L"--output" && i+1<argc)output=argv[++i];
            else if(a==L"--result-handle" && i+1<argc)resultHandle=reinterpret_cast<HANDLE>(static_cast<uintptr_t>(stoull(argv[++i])));
            else if(a==L"--ipc-handle" && i+1<argc) {
                Handle mapping;
                mapping.h=reinterpret_cast<HANDLE>(static_cast<uintptr_t>(stoull(argv[++i])));
                progress=static_cast<SharedProgress*>(MapViewOfFile(mapping.h,FILE_MAP_ALL_ACCESS,0,0,sizeof(SharedProgress)));
                if(!progress)fail("Invalid progress mapping");
            }else if(a==L"--threads" && i+1<argc) {
                const wstring value=argv[++i];
                if(value==L"auto")continue;
                if(value.empty() || value.find_first_not_of(L"0123456789")!=wstring::npos)fail("Invalid thread count");
                const auto n=stoul(value);
                if(!n || n>64)fail("Invalid thread count");
                autoTune=false;
                threads=n;
            }else fail("Invalid option");
        }

        if(cmd==L"list-details")listingError=resultHandle;
        if(inputs.empty())fail("Input missing");
        if(previewChanges && inputs.size()!=1)fail("Preview requires exactly one archive");
        if(passwordFromStdin)require_password_pipe();
        if(cmd==L"compress" || cmd==L"update" || cmd==L"protect" || cmd==L"repair" ||
           (cmd==L"extract" && (!previewChanges || progress)))InterruptedWork::recover();
        for(const auto& item:selection) {
            Handle manifest;
            if(item.option==L"--include-handle")
                manifest.h=reinterpret_cast<HANDLE>(static_cast<uintptr_t>(stoull(item.value)));
            else {
                manifest.h=CreateFileW(item.value,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
                    FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
                if(manifest.h==INVALID_HANDLE_VALUE)fail("Cannot open selection manifest");
            }
            read_selection(manifest.h,item.option==L"--drag-selection");
        }
        if(cmd==L"list" || cmd==L"list-details") {
            if(inputs.size()!=1)fail("List requires exactly one archive");
            const auto rows=list_archive(inputs[0],cmd==L"list-details" && resultHandle,passwordFromStdin);
            if(resultHandle) {
                write_listing(resultHandle,rows,cmd==L"list-details");
                resultHandle=nullptr;
            }else if(json)write_json_listing(rows);
            else for(const auto& row:rows)cout<<utf8(row.name)<<"\t"<<row.size<<"\n";
        }else if(cmd==L"repair") {
            if(inputs.size()!=1)fail("Select one recovery file");
            rescue::repair(inputs.front());
        }else if(cmd==L"test") {
            if(inputs.size()!=1)fail("Test requires exactly one archive");
            verify_archive(inputs.front(),passwordFromStdin);
        }else if(cmd==L"update") {
            if(inputs.size()!=1)fail("Update requires exactly one ZIP");
            for(auto& input:addInputs)additions.push_back({move(input),within});
            if(updateManifest.h!=INVALID_HANDLE_VALUE)read_manifest_lines(updateManifest.h,[&](wstring line) {
                if(line.starts_with(L"D\t"))removals.push_back(zip_member(line.substr(2)));
                else if(line.starts_with(L"A\t")) {
                    const auto delimiter=line.find(L'\t',2);
                    if(delimiter==wstring::npos || delimiter+1==line.size())fail("Invalid ZIP update manifest");
                    additions.push_back({line.substr(delimiter+1),delimiter==2?fs::path{}:zip_member(line.substr(2,delimiter-2))});
                }else fail("Invalid ZIP update manifest");
            });
            update_zip(inputs.front(),additions,removals,threads,updateRevision);
        }else if(cmd==L"protect") {
            if(inputs.size()!=1)fail("Protect requires exactly one ZIP");
            protect_zip(inputs.front(),passwordFromStdin,updateRevision);
        }else if(cmd==L"extract") {
            struct Job {fs::path path;unique_ptr<advanced::Reader> reader;};
            vector<Job> jobs;
            PathNames seen;
            ExtractionSources sources;
            for(const auto& path:inputs) {
                if(cancelled())fail("Cancelled");
                Job job{path};
                if(advanced::needed(path)) {
                    auto base=volumes::parse(fs::absolute(path)).base;
                    if(!seen.insert(base.wstring()).second)continue;
                    job.reader=make_unique<advanced::Reader>(path,progress!=nullptr,passwordFromStdin);
                    for(const auto& part:job.reader->parts.paths)sources.add(part);
                }else sources.add(path);
                jobs.push_back(move(job));
            }
            const bool aggregate=jobs.size()>1;
            if(aggregate) {
                uint64_t total=0;
                auto add=[&](uint64_t n){if(UINT64_MAX-total<n)fail("Archive size overflow");total+=n;};
                for(const auto& job:jobs) {
                    if(job.reader){for(const auto& row:job.reader->rows)if(!row.directory)add(row.size);}
                    else add(archive_size(job.path));
                }
                set_total(total);
            }
            for(auto& job:jobs) {
                if(cancelled())fail("Cancelled");
                if(job.reader)advanced::unpack(*job.reader,output,sources,aggregate);
                else try{extract(job.path,output,threads,sources,aggregate);}
                catch(const ZipNeedsAdvancedReader&){advanced::Reader reader(job.path,progress!=nullptr,passwordFromStdin);advanced::unpack(reader,output,sources,aggregate);}
            }
        }else if(cmd==L"compress") {
            if(output.empty()){
                output=inputs[0];
                const auto name=output.filename();
                if(name.empty() || name==L"." || name==L"..")output=normalize_compression_input(output);
                output+=L".zip";
            }
            const auto extension=lower(output.extension().wstring());
            if(volumeSize || extension==L".7z") {
                if(incremental)fail("Incremental compression requires a regular ZIP");
                compress_with_seven(inputs,output,volumeSize,threads,excludeCommon);
            }else {
                if(extension!=L".zip")fail("Choose a ZIP or 7z output");
                compress(inputs,output,threads,incremental,excludeCommon);
            }
        }else fail("Unknown command");
        set_phase(OperationPhase::finalizing);
        if(resultHandle)write_results(resultHandle);
        set_phase(OperationPhase::complete);
        return 0;
    }catch(const advanced::UserCancelled&) {
        if(!progress && !listingError) {
            cerr<<"FW3 error: Archive password required; use --password-stdin\n";
            return 1;
        }
        return 2;
    }catch(const exception& e) {
        wstring detail;
        const auto* fsError=dynamic_cast<const fs::filesystem_error*>(&e);
        if(fsError && fsError->code().category()==std::system_category())
            outputStorageError.capture(static_cast<DWORD>(fsError->code().value()),&fsError->path1());
        if(outputStorageError.code) {
            detail=outputStorageError.code==ERROR_DISK_QUOTA_EXCEEDED?
                L"디스크 저장 할당량을 초과했습니다. 여유 공간을 확보한 뒤 다시 시도해 주세요.":
                L"결과를 저장할 디스크 공간이 부족합니다. 여유 공간을 확보한 뒤 다시 시도해 주세요.";
            if(!outputStorageError.path.empty())detail+=L"\n"+outputStorageError.path;
        }else if(auto pathError=dynamic_cast<const PathError*>(&e))detail=pathError->detail;
        else if(fsError) {
            detail=wide(fsError->code().message(),CP_ACP);
            if(!fsError->path1().empty())detail+=L"\n"+fsError->path1().wstring();
        }else detail=wide(e.what(),CP_ACP);
        if(listingError) {
            LARGE_INTEGER zero{};
            DWORD bytes=0,length=static_cast<DWORD>(min<size_t>(detail.size(),4096));
            if(SetFilePointerEx(listingError,zero,nullptr,FILE_BEGIN)) {
                WriteFile(listingError,&length,4,&bytes,nullptr);
                WriteFile(listingError,detail.data(),length*2,&bytes,nullptr);
            }
        }
        if(progress)wcsncpy_s(progress->error,detail.c_str(),_TRUNCATE);
        if(outputStorageError.code) {
            cerr<<(outputStorageError.code==ERROR_DISK_QUOTA_EXCEEDED?
                "FW3 error: Disk quota exceeded while writing the output":"FW3 error: Not enough disk space to write the output");
            if(!outputStorageError.path.empty())cerr<<": "<<utf8(outputStorageError.path);
            cerr<<" (Windows error "<<outputStorageError.code<<")\n";
        }else {
            cerr<<"FW3 error: "<<e.what()<<"\n";
            if(dynamic_cast<const PathError*>(&e))cerr<<utf8(detail)<<"\n";
        }
        return cancelled()?2:1;
    }
}
