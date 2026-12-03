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
#include <vector>
#include <stdexcept>
#include <string>
#include <map>
#include "progress.h"
namespace fs = std::filesystem;
using namespace std;
static bool changedOnly=false, recovery=false;
static unsigned compressionLevel=1;
static bool autoTune=true, stagedSelection=false;
static SharedProgress* progress=nullptr;
static bool cancelled(){return progress && InterlockedCompareExchange(&progress->cancelled,0,0)!=0;}
static void advance(uint64_t n){if(progress) InterlockedAdd64(&progress->done,(LONG64)n);}
static void set_total(uint64_t n){if(progress) InterlockedExchange64(&progress->total,(LONG64)min<uint64_t>(n,LLONG_MAX));}
struct Handle { HANDLE h = INVALID_HANDLE_VALUE; ~Handle(){ if(h && h != INVALID_HANDLE_VALUE) CloseHandle(h); } };
static void fail(const char* s){ throw runtime_error(s); }
struct PathError : runtime_error {
    wstring detail;
    PathError(const char* reason, const wchar_t* message, const fs::path& path, DWORD code=0)
        : runtime_error(reason), detail(wstring(message)+L"\n"+path.wstring()) {
        wchar_t description[512]{};
        if(code && FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr,code,0,description,512,nullptr))
            detail+=wstring(L"\n\n")+description;
    }
};
enum class Conflict { Ask, Overwrite, Skip, Fail };
static Conflict conflictPolicy=Conflict::Ask;
static vector<pair<fs::path,bool>> results;
static set<wstring> includePaths;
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
struct TemporaryOutput {fs::path path;Handle* handle;bool done=false;TemporaryOutput(const fs::path& dest,Handle* h):handle(h){for(int i=0;i<100;i++){path=dest;path+=L".fw3tmp-"+to_wstring(GetCurrentProcessId())+L"-"+to_wstring(++tempCounter);h->h=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(h->h!=INVALID_HANDLE_VALUE)return;DWORD code=GetLastError();if(code!=ERROR_FILE_EXISTS && code!=ERROR_ALREADY_EXISTS)throw PathError("Cannot create temporary output",L"이 위치에 결과 파일을 만들 수 없습니다.",dest,code);}fail("Cannot create temporary output");}void commit(const fs::path& dest,bool overwrite){CloseHandle(handle->h);handle->h=INVALID_HANDLE_VALUE;if(!MoveFileExW(path.c_str(),dest.c_str(),overwrite?MOVEFILE_REPLACE_EXISTING:0))throw PathError("Cannot finalize output file",L"결과 파일을 저장할 수 없습니다.",dest,GetLastError());done=true;}fs::path commitNumbered(const fs::path& requested) {
    CloseHandle(handle->h);
    handle->h=INVALID_HANDLE_VALUE;
    fs::path candidate=requested;
    const auto base=requested.parent_path()/requested.stem();
    const auto extension=requested.extension().wstring();
    for(uint64_t suffix=1;;++suffix){
        if(MoveFileExW(path.c_str(),candidate.c_str(),0)){
            done=true;
            return candidate;
        }
        DWORD code=GetLastError();
        if(code!=ERROR_FILE_EXISTS && code!=ERROR_ALREADY_EXISTS &&
           GetFileAttributesW(candidate.c_str())==INVALID_FILE_ATTRIBUTES)
            throw PathError("Cannot finalize ZIP",L"ZIP 파일을 저장할 수 없습니다.",candidate,code);
        candidate=base;
        candidate+=L"_"+to_wstring(suffix)+extension;
    }
}
~TemporaryOutput(){if(!done){if(handle->h!=INVALID_HANDLE_VALUE){CloseHandle(handle->h);handle->h=INVALID_HANDLE_VALUE;}DeleteFileW(path.c_str());}}};
static wstring wide(const string& s, UINT cp=CP_UTF8) {
 int n=MultiByteToWideChar(cp, cp==CP_UTF8?MB_ERR_INVALID_CHARS:0,s.data(),(int)s.size(),nullptr,0); if(!n && !s.empty()) fail("Invalid filename encoding");
 wstring r(n,L'\0'); if(n) MultiByteToWideChar(cp,cp==CP_UTF8?MB_ERR_INVALID_CHARS:0,s.data(),(int)s.size(),r.data(),n); return r;
}
static string utf8(const wstring& s) { int n=WideCharToMultiByte(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0,nullptr,nullptr); string r(n,'\0'); if(n) WideCharToMultiByte(CP_UTF8,0,s.data(),(int)s.size(),r.data(),n,nullptr,nullptr); return r; }
#include "volumes.h"
using volumes::lower;
#include "archive_paths.h"
static bool included(const fs::path& path) {
    if(includePaths.empty()) return true;
    auto key=lower(path.generic_wstring());
    for(;;) {
        if(includePaths.count(key)) return true;
        auto slash=key.rfind(L'/');
        if(slash==wstring::npos) return false;
        key.resize(slash);
    }
}
static fs::path extraction_root(const fs::path& parent,const fs::path& archive,bool rootFile,const set<wstring>& roots) {
    if(stagedSelection || (!rootFile && roots.size()==1))return parent;
    const auto stem=archive.stem();
    auto candidate=parent/stem;
    for(unsigned suffix=1;;++suffix) {
        DWORD attr=GetFileAttributesW(candidate.c_str());
        if(attr==INVALID_FILE_ATTRIBUTES || (attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return candidate;
        // "song.opus.zip" beside "song.opus" is an ordinary file conflict.
        if(suffix==1 && roots.size()==1 && rootFile && lower(*roots.begin())==lower(stem.wstring()))return parent;
        candidate=parent/(stem.wstring()+L"_"+to_wstring(suffix));
    }
}
static void read_drag_selection(const fs::path& manifest) {
    ifstream in(manifest,ios::binary);
    if(!in)fail("Cannot read drag selection");
    string line;
    while(getline(in,line)) {
        if(line.empty() || line.size()>131068 || includePaths.size()>=1000000)fail("Invalid drag selection");
        includePaths.insert(lower(checked_archive_path(wide(line)).generic_wstring()));
    }
    if(!in.eof() || includePaths.empty())fail("Empty or incomplete drag selection");
    stagedSelection=true;
}
static void ensure_dir(const fs::path& p){
 if(p.empty()) return; fs::path cur=p.root_path();
 for(auto& c:p.relative_path()) { cur/=c; DWORD a=GetFileAttributesW(cur.c_str()); if(a==INVALID_FILE_ATTRIBUTES) { if(!CreateDirectoryW(cur.c_str(),nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS) fail("Cannot create output directory"); a=GetFileAttributesW(cur.c_str()); }
  if(a==INVALID_FILE_ATTRIBUTES || !(a&FILE_ATTRIBUTE_DIRECTORY) || (a&FILE_ATTRIBUTE_REPARSE_POINT)) fail("Unsafe output directory or reparse point"); }
}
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
struct EncryptedZip {};
struct Entry { mz_zip_archive_file_stat st{}; fs::path path; size_t offset=0; bool overwrite=false,completed=false; };
struct StreamOutput { HANDLE file; uint64_t written=0; };
static size_t stream_output(void* opaque,mz_uint64,const void* data,size_t size){auto& s=*(StreamOutput*)opaque;size_t pos=0;while(pos<size){if(cancelled())return 0;DWORD n=0,chunk=(DWORD)min<size_t>(size-pos,1u<<20);if(!WriteFile(s.file,(const char*)data+pos,chunk,&n,nullptr)||n!=chunk)return 0;pos+=n;s.written+=n;advance(n);}return size;}
static uint64_t buffered_entry_limit(uint64_t poolBudget) {
    constexpr uint64_t MiB=1024*1024;
    MEMORYSTATUSEX memory{sizeof(memory)};
    return GlobalMemoryStatusEx(&memory) && memory.ullAvailPhys/4>=poolBudget ? 256*MiB : 64*MiB;
}

static void commit_zip_file(TemporaryOutput& tmp,const fs::path& dest,const Entry& entry){
    if(cancelled())fail("Cancelled");
    const auto stamp=entry.st.m_time;
    if(stamp>0 && uint64_t(stamp)<=UINT64_MAX/10000000-11644473600ull){
        const uint64_t ticks=(uint64_t(stamp)+11644473600ull)*10000000ull;
        FILETIME modified{DWORD(ticks),DWORD(ticks>>32)};
        if(!SetFileTime(tmp.handle->h,nullptr,nullptr,&modified))fail("Cannot restore ZIP modification time");
    }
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

static void extract_streamed(const Mapping& map,const Entry& entry,const fs::path& dest) {
    Handle file;
    TemporaryOutput tmp(dest,&file);
    ZipReader reader(map);
    StreamOutput stream{file.h};
    if(!mz_zip_reader_extract_to_callback(&reader,entry.st.m_file_index,stream_output,&stream,0) ||
       stream.written!=entry.st.m_uncomp_size)
        fail(cancelled()?"Cancelled":"Streaming extraction failed or CRC mismatch");
    commit_zip_file(tmp,dest,entry);
}

static void extract_buffered(const Entry& entry,const unsigned char* input,const fs::path& dest,
                             libdeflate_decompressor* decoder) {
    size_t size=static_cast<size_t>(entry.st.m_uncomp_size);
    unique_ptr<unsigned char[]> decoded;
    const unsigned char* data=input;
    if(entry.st.m_method==0) {
        if(entry.st.m_comp_size!=size) fail("Invalid stored entry");
    } else {
        decoded.reset(new unsigned char[max<size_t>(1,size)]);
        size_t actual=0;
        if(libdeflate_deflate_decompress(decoder,input,static_cast<size_t>(entry.st.m_comp_size),
            decoded.get(),size,&actual)!=LIBDEFLATE_SUCCESS || actual!=size) fail("Deflate data is corrupt");
        data=decoded.get();
    }
    Handle f;
    TemporaryOutput tmp(dest,&f);
    uint32_t crc=0;
    for(size_t pos=0;pos<size;) {
        DWORD written=0,amount=static_cast<DWORD>(min<size_t>(size-pos,1u<<20));
        if(cancelled()) fail("Cancelled");
        crc=libdeflate_crc32(crc,data+pos,amount);
        if(!WriteFile(f.h,data+pos,amount,&written,nullptr) || written!=amount) fail("Cannot write output file");
        pos+=written;
        advance(written);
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
static bool equal_zip_file(mz_zip_archive& zip,const Entry& e,const fs::path& path) {
    Handle file;file.h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    LARGE_INTEGER size{};
    if(file.h==INVALID_HANDLE_VALUE || !GetFileSizeEx(file.h,&size) || uint64_t(size.QuadPart)!=e.st.m_uncomp_size)return false;
    FileComparison state{file.h};
    return mz_zip_reader_extract_to_callback(&zip,e.st.m_file_index,FileComparison::compare,&state,0) && state.pos==e.st.m_uncomp_size;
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
static void extract(const fs::path& zip, fs::path output, unsigned threads,bool aggregate=false){
 Mapping m(zip); ZipReader z(m);
 vector<Entry> entries; set<wstring> names, roots; bool root_file=false;
 auto count=mz_zip_reader_get_num_files(&z); if(count>1000000) fail("Too many ZIP entries");entries.reserve(count);
 for(unsigned i=0;i<count;i++) { Entry e; if(!mz_zip_reader_file_stat(&z,i,&e.st)) fail("Cannot read ZIP entry");
  e.path=checked_archive_path(decode_zip_filename(m,z,e.st));
  auto key=lower(e.path.generic_wstring()); if(!names.insert(key).second) fail("Duplicate ZIP path");
  auto it=e.path.begin(); auto root=lower(it->wstring()); ++it; roots.insert(root); if(it==e.path.end() && !e.st.m_is_directory) root_file=true;
  if(e.st.m_is_encrypted)throw EncryptedZip{}; if(e.st.m_method!=0 && e.st.m_method!=8) fail("Unsupported ZIP encryption or method");
  if((e.st.m_version_made_by >> 8)==3 && ((e.st.m_external_attr >> 16)&0170000)==0120000) fail("ZIP symlinks are not supported");
  e.offset=zip_data_offset(m,e.st);
  entries.push_back(move(e));
 }
 if(output.empty()) output=fs::absolute(zip).parent_path(); else output=fs::absolute(output);
 output=extraction_root(output,zip,root_file,roots);
 ensure_dir(output);
 vector<Entry*> pending;size_t same=0,different=0;
 uint64_t total=0;
 for(auto& e:entries) {
    if(cancelled()) fail("Cancelled");
    if(!included(e.path)) {
        if(aggregate && !e.st.m_is_directory) advance(e.st.m_uncomp_size);
        continue;
    }
    auto dest=output/e.path;
    if(e.st.m_is_directory) {
        ensure_dir(dest);
        continue;
    }
    ensure_dir(dest.parent_path());
    DWORD attr=GetFileAttributesW(dest.c_str());
    if(attr!=INVALID_FILE_ATTRIBUTES) {
        if(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) fail("Unsafe output conflict");
        if(fs::equivalent(dest,zip)) fail("Cannot overwrite the source archive");
        if(changedOnly && equal_zip_file(z,e,dest)){++same;if(aggregate)advance(e.st.m_uncomp_size);continue;}
        e.overwrite=changedOnly || choose_overwrite(dest.wstring(),true);
        if(changedOnly)++different;
        if(!e.overwrite) {
            if(aggregate) advance(e.st.m_uncomp_size);
            continue;
        }
    }
    if(UINT64_MAX-total<e.st.m_uncomp_size) fail("ZIP size overflow");
    total+=e.st.m_uncomp_size;
    pending.push_back(&e);
 }
 if(changedOnly) {
    const auto summary=change_summary(pending.size()-different,different,same);
    pending.erase(remove_if(pending.begin(),pending.end(),[&](const Entry* e){
        if(!e->overwrite || choose_overwrite(summary+(output/e->path).wstring(),true))return false;
        total-=e->st.m_uncomp_size;if(aggregate)advance(e->st.m_uncomp_size);return true;
    }),pending.end());
 }
 if(!aggregate) set_total(total);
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
            if(e->st.m_method==8 && e->st.m_uncomp_size>8u*1024*1024 &&
                extract_indexed(m,z,*e,output/e->path,threads,startCopy))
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
 mutex budgetMutex; condition_variable budgetCv; uint64_t used=0; constexpr uint64_t budget=512ull*1024*1024;
 const auto bufferedLimit=buffered_entry_limit(budget);
 auto worker=[&] {
    unique_ptr<libdeflate_decompressor,decltype(&libdeflate_free_decompressor)> decoder(
        libdeflate_alloc_decompressor(),libdeflate_free_decompressor);
    if(!decoder){bad=true;budgetCv.notify_all();return;}
    while(!bad && !cancelled()) {
        const size_t i=next.fetch_add(1);
        if(i>=stop)break;
        auto& entry=*pending[i];
        const bool compressed=entry.st.m_method!=0;
        const bool stream=compressed && entry.st.m_uncomp_size>bufferedLimit;
        const uint64_t need=compressed && !stream?max<uint64_t>(1,entry.st.m_uncomp_size):0;
        if(need) {
            unique_lock<mutex> lock(budgetMutex);
            while(!bad && !cancelled() && used+need>budget)budgetCv.wait_for(lock,chrono::milliseconds(100));
            if(bad || cancelled())break;
            used+=need;
        }
        try {
            const auto dest=output/entry.path;
            if(stream)extract_streamed(m,entry,dest);
            else extract_buffered(entry,m.data+entry.offset,dest,decoder.get());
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
 size_t completed=0;fs::path one;for(auto& e:entries)if(e.completed){completed++;one=output/e.path;}if(includePaths.size()==1&&fs::is_directory(output/fs::path(*includePaths.begin()))){results.emplace_back(output/fs::path(*includePaths.begin()),true);}else if(completed||entries.empty()){if(roots.size()==1&&!root_file)results.emplace_back(output/(*roots.begin()),true);else if(completed==1)results.emplace_back(one,false);else results.emplace_back(output,true);}else if(!entries.empty()&&all_of(entries.begin(),entries.end(),[](const Entry& e){return e.st.m_is_directory;})){if(roots.size()==1)results.emplace_back(output/(*roots.begin()),true);else results.emplace_back(output,true);}
 wcout<<L"Extracted to: "<<output.wstring()<<L"\n";
}
struct ZipOutput {
    HANDLE file;
    vector<unsigned char> buffer = vector<unsigned char>(128*1024);
    uint64_t start=0;
    size_t used=0;

    bool writeAt(uint64_t offset,const void* source,size_t length) {
        LARGE_INTEGER position;
        position.QuadPart=offset;
        if(!SetFilePointerEx(file,position,nullptr,FILE_BEGIN)) return false;
        auto bytes=static_cast<const unsigned char*>(source);
        while(length) {
            DWORD written=0,chunk=static_cast<DWORD>(min<size_t>(length,1u<<20));
            if(cancelled() || !WriteFile(file,bytes,chunk,&written,nullptr) || written!=chunk) return false;
            length-=written;
            bytes+=written;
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
static void compress(const vector<fs::path>& original,fs::path dest,unsigned threads,bool incremental){
 if(original.empty())fail("Input missing");vector<fs::path> inputs;map<wstring,size_t> names;for(const auto& input:original){if(!fs::exists(input))throw PathError("Input missing",L"입력 항목을 찾을 수 없습니다.",input);auto name=lower(fs::absolute(input).lexically_normal().filename().wstring());if(name.empty())fail("Invalid input name");auto found=names.find(name);if(found!=names.end()){if(choose_overwrite(L"압축 파일 안의 최상위 이름이 중복됩니다:\n"+inputs[found->second].wstring()+L"\n"+input.wstring()+L"\n\n덮어쓰면 두 번째 항목만 압축합니다."))inputs[found->second]=input;continue;}names[name]=inputs.size();inputs.push_back(input);}
 for(const auto& input:inputs)if(fs::is_directory(input)){auto dir=lower(fs::weakly_canonical(input).wstring());auto target=lower(fs::weakly_canonical(fs::absolute(dest).parent_path()).wstring());if(target==dir || (target.size()>dir.size() && target.compare(0,dir.size(),dir)==0 && (target[dir.size()]==L'\\'||target[dir.size()]==L'/')))fail("Output ZIP cannot be inside an input folder");}Handle out;TemporaryOutput tmp(dest,&out);ZipOutput writer{out.h};mz_zip_archive z{};z.m_pWrite=ZipOutput::write;z.m_pIO_opaque=&writer;if(!mz_zip_writer_init_v2(&z,0,MZ_ZIP_FLAG_WRITE_ZIP64)) fail("Cannot create ZIP");
 struct End{mz_zip_archive* z;~End(){mz_zip_writer_end(z);}} end{&z};
 using InputFile=parallel_zip::Input;
 vector<InputFile> files;
 uint64_t total=0;
 auto add=[&](const fs::path& path,const fs::path& relative) {
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&info))
        throw PathError("Cannot access input",L"입력 항목을 확인할 수 없습니다.",path,GetLastError());
    if(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)
        throw PathError("Unsupported reparse point",L"이 링크 또는 재분석 지점은 압축할 수 없습니다.",path);
    auto name=utf8(relative.generic_wstring());
    if(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) {
        name+='/';
        if(!mz_zip_writer_add_mem(&z,name.c_str(),nullptr,0,0)) fail("ZIP write failed");
        return true;
    }
    if(info.dwFileAttributes&FILE_ATTRIBUTE_DEVICE) fail("Unsupported input");
    uint64_t size=(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
    if(UINT64_MAX-total<size) fail("Input size overflow");
    total+=size;
    files.push_back({path,move(name),size});
    return false;
 };
 for(const auto& input:inputs) {
    auto root=fs::absolute(input).lexically_normal();
    if(add(root,root.filename())) for(const auto& entry:fs::recursive_directory_iterator(root)) {
        if(cancelled()) fail("Cancelled");
        add(entry.path(),root.filename()/entry.path().lexically_relative(root));
    }
 }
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
 UsnCache journal;vector<parallel_zip::Input> snapshot;
 if(updating) {
    const DWORD attr=GetFileAttributesW(dest.c_str());
    if(attr==INVALID_FILE_ATTRIBUTES || attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))fail("Invalid incremental base");
    for(const auto& f:files)if(fs::equivalent(f.path,dest))fail("Cannot replace a ZIP selected as input");
    previous=make_unique<Mapping>(dest);
 }
 if(incremental){snapshot=files;journal.prepare(dest,snapshot,previous.get());}
 if(updating)reuse_previous_zip(*previous,z,files,threads,journal);
 parallel_zip::process(files,z,writer,threads);
 atomic<size_t> next{0}; atomic<bool> bad{false}; mutex lock, budgetLock; condition_variable cv; uint64_t used=0; constexpr uint64_t budget=1100ull*1024*1024; string error;fs::path failedInput;
 auto worker=[&](){auto* compressor=libdeflate_alloc_compressor(compressionLevel); if(!compressor){bad=true;cv.notify_all();return;} while(!bad&&!cancelled()){size_t i=next.fetch_add(1);if(i>=files.size())break;uint64_t need=0;bool reserved=false;try{const auto& input=files[i];
    const auto size=input.size;
    Handle f;
    parallel_zip::open_input(input,f);
    need=size+libdeflate_deflate_compress_bound(compressor,(size_t)size)+1;{unique_lock<mutex> l(budgetLock);while(!bad&&!cancelled()&&used+need>budget)cv.wait_for(l,chrono::milliseconds(100));if(bad||cancelled())break;used+=need;reserved=true;}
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
    auto crc=store?0:libdeflate_crc32(0,data.get(),length);
    {
        lock_guard<mutex> l(lock);
        bool ok=store?mz_zip_writer_add_mem(&z,input.name.c_str(),data.get(),length,0):
            mz_zip_writer_add_mem_ex(&z,input.name.c_str(),packed.get(),n,nullptr,0,
                1|MZ_ZIP_FLAG_COMPRESSED_DATA,length,crc);
        if(!ok)fail(cancelled()?"Cancelled":"ZIP write failed");
    }
    advance(size);
 }
 catch(const exception& ex){lock_guard<mutex> l(lock);if(!bad.exchange(true)){error=ex.what();failedInput=files[i].path;}} if(reserved){lock_guard<mutex> l(budgetLock);used-=need;}cv.notify_all();}libdeflate_free_compressor(compressor);};
 run_file_workers(threads,files.size(),worker);if(cancelled())fail("Cancelled");if(bad){if(!failedInput.empty())throw PathError(error.c_str(),(L"압축 중 오류: "+wide(error,CP_ACP)).c_str(),failedInput);fail("Compression failed");}
 if(!mz_zip_writer_finalize_archive(&z) || !writer.flush()) fail("ZIP finalize failed");if(incremental)journal.save(out.h,z.m_archive_size,snapshot);if(cancelled())fail("Cancelled");if(updating){backup_previous_zip(dest);previous.reset();tmp.commit(dest,true);}
 else if(incremental)tmp.commit(dest,false);
 else dest=tmp.commitNumbered(dest);results.emplace_back(fs::absolute(dest),false);wcout<<L"Created: "<<dest.wstring()<<L"\n";
}
struct ListingRow{wstring name;uint64_t size;bool directory;uint64_t packed;int64_t modified;};
#include "advanced_archive.h"
#include "split_writer.h"
#include "image_stream.h"
static vector<ListingRow> list_archive(const fs::path& path) {
    if(advanced::needed(path))return advanced::Reader(path).rows;
    Mapping map(path);
    ZipReader reader(map);
    const auto count=mz_zip_reader_get_num_files(&reader);
    if(count>1000000)fail("Too many archive entries");
    vector<ListingRow> rows;
    rows.reserve(count);
    for(unsigned i=0;i<count;++i) {
        mz_zip_archive_file_stat entry{};
        if(!mz_zip_reader_file_stat(&reader,i,&entry))fail("Cannot read ZIP entry");
        rows.push_back({decode_zip_filename(map,reader,entry),
            entry.m_uncomp_size,entry.m_is_directory!=0,entry.m_comp_size,entry.m_time});
    }
    return rows;
}
static void write_listing(HANDLE h,const vector<ListingRow>& rows,bool details){DWORD w=0;uint32_t count=(uint32_t)rows.size();auto put=[&](const void* p,DWORD n){if(!WriteFile(h,p,n,&w,nullptr)||w!=n)fail("Cannot write archive listing");};put(&count,4);for(auto& row:rows){if(row.name.size()>32767)fail("Filename too long");uint32_t len=(uint32_t)row.name.size(),dir=row.directory?1:0;put(&len,4);put(row.name.data(),len*2);put(&row.size,8);put(&dir,4);if(details){put(&row.packed,8);put(&row.modified,8);}}CloseHandle(h);}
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
int wmain(int argc,wchar_t** argv){HANDLE listingError=nullptr;try {
    if(argc==3 && wstring_view(argv[1])==L"image-stream")return image_stream::run(argv[2]);
    if(argc<3){cerr<<"FW3 Compress\nUsage: fw3 extract <zip>... [--output <dir>] [--threads <n|auto>]\n       fw3 compress <file-or-folder>... [--output <zip>] [--threads <n|auto>] [--level <0-9>]\n";return 1;} wstring cmd=argv[1];vector<fs::path> inputs;fs::path output;HANDLE resultHandle=nullptr;unsigned threads=max(1u,thread::hardware_concurrency());uint64_t volumeSize=0;bool incremental=false,pathsOnly=false;for(int i=2;i<argc;i++){wstring a=argv[i];if(!pathsOnly&&a==L"--"){pathsOnly=true;continue;}if(!pathsOnly && a==L"--drag-selection" && i+1<argc){read_drag_selection(argv[++i]);}else if(!pathsOnly && a==L"--changed-only"){changedOnly=true;}else if(!pathsOnly && a==L"--recovery"){recovery=true;}else if(!pathsOnly && a==L"--incremental"){incremental=true;}else if(!pathsOnly && a==L"--level" && cmd==L"compress" && i+1<argc){
        wstring value=argv[++i];
        if(value.size()!=1 || value[0]<L'0' || value[0]>L'9')fail("Compression level must be 0 through 9");
        compressionLevel=value[0]-L'0';
    }else if(!pathsOnly && a==L"--volume-size" && i+1<argc){wstring size=argv[++i];if(size.empty() || size.find_first_not_of(L"0123456789")!=wstring::npos || !(volumeSize=stoull(size)) || volumeSize>INT64_MAX)fail("Invalid volume size in bytes");}else if(!pathsOnly&&a==L"--include"&&i+1<argc){includePaths.insert(lower(checked_archive_path(argv[++i]).generic_wstring()));}else if(!pathsOnly&&a==L"--on-conflict"&&i+1<argc){wstring p=argv[++i];if(p==L"ask")conflictPolicy=Conflict::Ask;else if(p==L"overwrite")conflictPolicy=Conflict::Overwrite;else if(p==L"skip")conflictPolicy=Conflict::Skip;else if(p==L"fail")conflictPolicy=Conflict::Fail;else fail("Invalid conflict policy");}else if(!pathsOnly&&a==L"--output"&&i+1<argc)output=argv[++i];else if(!pathsOnly&&a==L"--result-handle"&&i+1<argc){resultHandle=(HANDLE)(uintptr_t)stoull(argv[++i]);}else if(!pathsOnly&&a==L"--ipc-handle"&&i+1<argc){HANDLE h=(HANDLE)(uintptr_t)stoull(argv[++i]);progress=(SharedProgress*)MapViewOfFile(h,FILE_MAP_ALL_ACCESS,0,0,sizeof(SharedProgress));if(!progress)fail("Invalid progress mapping");CloseHandle(h);}else if(!pathsOnly&&a==L"--threads"&&i+1<argc){wstring v=argv[++i];if(v!=L"auto"){if(v.empty() || v.find_first_not_of(L"0123456789")!=wstring::npos)fail("Invalid thread count");auto n=stoul(v);if(!n||n>64)fail("Invalid thread count");autoTune=false;threads=n;}}else if(!pathsOnly&&a.rfind(L"--",0)==0)fail("Invalid option");else inputs.emplace_back(a);}if(cmd==L"list-details")listingError=resultHandle;if(inputs.empty())fail("Input missing");if(cmd==L"list" || cmd==L"list-details"){if(inputs.size()!=1)fail("List requires exactly one archive");auto rows=list_archive(inputs[0]);if(resultHandle){write_listing(resultHandle,rows,cmd==L"list-details");resultHandle=nullptr;}else for(auto& row:rows)cout<<utf8(row.name)<<"\t"<<row.size<<"\n";}else if(cmd==L"repair"){if(inputs.size()!=1)fail("Select one recovery file");rescue::repair(inputs.front());}else if(cmd==L"extract"){struct Job {fs::path path;unique_ptr<advanced::Reader> reader;};
            vector<Job> jobs;
            set<wstring> seen;
            for(const auto& path:inputs) {
                if(cancelled())fail("Cancelled");
                Job job{path};
                if(advanced::needed(path)) {
                    auto base=volumes::parse(fs::absolute(path)).base;
                    if(!seen.insert(lower(base.wstring())).second)continue;
                    job.reader=make_unique<advanced::Reader>(path);
                }
                jobs.push_back(move(job));
            }
            bool aggregate=jobs.size()>1;
            if(aggregate) {
                uint64_t total=0;
                auto add=[&](uint64_t n){if(UINT64_MAX-total<n)fail("Archive size overflow");total+=n;};
                for(const auto& job:jobs) {
                    if(job.reader){for(auto& row:job.reader->rows)if(!row.directory)add(row.size);}
                    else add(archive_size(job.path));
                }
                set_total(total);
            }
            for(auto& job:jobs) {
                if(cancelled())fail("Cancelled");
                if(job.reader)advanced::unpack(*job.reader,output,aggregate);
                else try{extract(job.path,output,threads,aggregate);}
                catch(const EncryptedZip&){advanced::Reader reader(job.path);advanced::unpack(reader,output,aggregate);}
            }}else if(cmd==L"compress"){if(output.empty()){output=inputs[0];output+=L".zip";}if(volumeSize && incremental)fail("Incremental compression requires a regular ZIP");if(volumeSize || lower(output.extension().wstring())==L".7z"){
        if(incremental)fail("Incremental compression requires a regular ZIP");
        compress_with_seven(inputs,output,volumeSize,threads);
    }else{if(lower(output.extension().wstring())!=L".zip")fail("Choose a ZIP or 7z output");compress(inputs,output,threads,incremental);}}else fail("Unknown command");if(resultHandle)write_results(resultHandle);return 0;}catch(const advanced::UserCancelled&){return 2;}catch(const exception& e){wstring detail;
    if(auto pathError=dynamic_cast<const PathError*>(&e)) detail=pathError->detail;
    else if(auto fsError=dynamic_cast<const fs::filesystem_error*>(&e)){
        detail=wide(fsError->code().message(),CP_ACP);
        if(!fsError->path1().empty()) detail+=L"\n"+fsError->path1().wstring();
    }else detail=wide(e.what(),CP_ACP);
    if(listingError){LARGE_INTEGER zero{};DWORD bytes=0,len=static_cast<DWORD>(min<size_t>(detail.size(),4096));if(SetFilePointerEx(listingError,zero,nullptr,FILE_BEGIN)){WriteFile(listingError,&len,4,&bytes,nullptr);WriteFile(listingError,detail.data(),len*2,&bytes,nullptr);}}
    if(progress) wcsncpy_s(progress->error,detail.c_str(),_TRUNCATE);
    if(dynamic_cast<const PathError*>(&e)) wcerr<<detail<<L"\n";
    else cerr<<"FW3 error: "<<e.what()<<"\n";return cancelled()?2:1;}}
