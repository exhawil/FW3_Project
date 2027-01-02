#define NOMINMAX
#include "ast-scheduling/scheduler.hpp"
using fw3::ast::scheduling::ordered_blocks;
using fw3::ast::scheduling::run_file_workers;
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
static bool forceArchiveFolder=false;
static SharedProgress* progress=nullptr;
static bool cancelled(){return progress && InterlockedCompareExchange(&progress->cancelled,0,0)!=0;}
static void advance(uint64_t n){if(progress) InterlockedAdd64(&progress->done,(LONG64)n);}
static void advance_to(uint64_t count,uint64_t& reported) {
    if(count<=reported)return;
    advance(count-reported);
    reported=count;
}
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
static HANDLE reserve_zip_update(const fs::path& destination) {
    auto lockPath=destination;
    lockPath+=L".fw3update";
    const auto file=CreateFileW(lockPath.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    if(file==INVALID_HANDLE_VALUE) {
        const auto code=GetLastError();
        throw PathError("Cannot reserve ZIP for update",L"ZIP 변경을 위해 작업 파일을 만들 수 없습니다.",destination,code);
    }
    return file;
}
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
    uint32_t slot=interruptedWork.reserve_slot();
    bool done=false;
    TemporaryOutput(const fs::path& dest,Handle* h):handle(h) {
        const auto parent=dest.parent_path();
        static const auto prefix=L".fw3tmp-"+to_wstring(GetCurrentProcessId())+L"-";
        const auto filename=dest.filename().wstring();
        for(int i=0;i<100;i++) {
            const auto candidate=prefix+to_wstring(++tempCounter);
            if(volumes::compare_paths(filename,candidate)==0)continue;
            path=parent/candidate;
            h->h=interruptedWork.create_file(InterruptedWork::Kind::file,path,GENERIC_READ|GENERIC_WRITE,
                FILE_ATTRIBUTE_NORMAL,&slot);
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
        if(const auto error=publish(dest,overwrite))
            throw PathError("Cannot finalize output file",L"결과 파일을 저장할 수 없습니다.",dest,error);
    }
    fs::path commitNumbered(const fs::path& requested) {
        fs::path candidate=requested;
        const auto base=requested.parent_path()/requested.stem();
        const auto extension=requested.extension().wstring();
        for(uint64_t suffix=1;;++suffix) {
            if(cancelled())fail("Cancelled");
            const auto code=publish(candidate,false);
            if(!code)return candidate;
            if(out_of_disk_space(code) || (code!=ERROR_FILE_EXISTS && code!=ERROR_ALREADY_EXISTS &&
               GetFileAttributesW(candidate.c_str())==INVALID_FILE_ATTRIBUTES))
                throw PathError("Cannot finalize ZIP",L"ZIP 파일을 저장할 수 없습니다.",candidate,code);
            candidate=base;
            candidate+=L"_"+to_wstring(suffix)+extension;
        }
    }
    ~TemporaryOutput() {
        if(done){interruptedWork.release_slot(slot);return;}
        const bool removed=handle->h!=INVALID_HANDLE_VALUE && InterruptedWork::discard_open(handle->h);
        if(!removed)
            interruptedWork.failed_removal();
        if(handle->h!=INVALID_HANDLE_VALUE) {
            CloseHandle(handle->h);
            handle->h=INVALID_HANDLE_VALUE;
        }
        if(removed)interruptedWork.release_slot(slot);
    }
private:
    DWORD publish(const fs::path& dest,bool overwrite) {
        if(handle->h!=INVALID_HANDLE_VALUE) {
            const auto error=rename_output(handle->h,dest,overwrite);
            if(error!=ERROR_INVALID_FUNCTION && error!=ERROR_NOT_SUPPORTED && error!=ERROR_CALL_NOT_IMPLEMENTED) {
                if(error)return error;
                CloseHandle(handle->h);
                handle->h=INVALID_HANDLE_VALUE;
                done=true;
                return ERROR_SUCCESS;
            }
            CloseHandle(handle->h);
            handle->h=INVALID_HANDLE_VALUE;
        }
        if(!MoveFileExW(path.c_str(),dest.c_str(),overwrite?MOVEFILE_REPLACE_EXISTING:0))return GetLastError();
        done=true;
        return ERROR_SUCCESS;
    }
};
static wstring wide(string_view s, UINT cp=CP_UTF8) {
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
    if(forceArchiveFolder)return parent/checked_archive_path(archive.stem().wstring());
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
    map<fs::path,bool> verified;
public:
    bool ensure(const fs::path& path) {
        if(!path.has_relative_path())return false;
        if(const auto cached=verified.find(path);cached!=verified.end())return cached->second;
        vector<fs::path> missing;
        for(auto current=path;current.has_relative_path() && !verified.contains(current);current=current.parent_path())
            missing.push_back(current);
        for(auto it=missing.rbegin();it!=missing.rend();++it) {
            const auto& current=*it;
            DWORD attributes=GetFileAttributesW(current.c_str());
            bool created=false;
            if(attributes==INVALID_FILE_ATTRIBUTES) {
                created=CreateDirectoryW(current.c_str(),nullptr)!=FALSE;
                if(!created) {
                    const auto code=GetLastError();
                    if(code!=ERROR_ALREADY_EXISTS)
                        throw PathError("Cannot create output directory",L"결과 폴더를 만들 수 없습니다.",current,code);
                }
                attributes=GetFileAttributesW(current.c_str());
            }
            if(attributes==INVALID_FILE_ATTRIBUTES || !(attributes&FILE_ATTRIBUTE_DIRECTORY) ||
                (attributes&FILE_ATTRIBUTE_REPARSE_POINT))fail("Unsafe output directory or reparse point");
            verified.emplace(current,created);
        }
        return verified.find(path)->second;
    }
};

static bool local_ntfs(const fs::path& path) {
    wchar_t volume[MAX_PATH],filesystem[16];
    return GetVolumePathNameW(path.c_str(),volume,static_cast<DWORD>(std::size(volume))) &&
        GetDriveTypeW(volume)==DRIVE_FIXED &&
        GetVolumeInformationW(volume,nullptr,0,nullptr,nullptr,nullptr,filesystem,static_cast<DWORD>(std::size(filesystem))) &&
        wcscmp(filesystem,L"NTFS")==0;
}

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
static size_t mapping_granularity() noexcept {
    static const auto granularity=[] {
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        return static_cast<size_t>(system.dwAllocationGranularity);
    }();
    return granularity;
}
struct ZipMappedView {
    HANDLE mapping;
    const unsigned char* base=nullptr;
    bool failed=false;

    ~ZipMappedView(){if(base)UnmapViewOfFile(base);}
    static const void* map(void* context,mz_uint64 offset,size_t bytes) noexcept {
        auto& view=*static_cast<ZipMappedView*>(context);
        if(view.base)UnmapViewOfFile(view.base);
        const auto delta=static_cast<size_t>(offset%mapping_granularity());
        const uint64_t aligned=offset-delta;
        view.base=static_cast<const unsigned char*>(MapViewOfFile(view.mapping,FILE_MAP_READ,
            static_cast<DWORD>(aligned>>32),static_cast<DWORD>(aligned),delta+bytes));
        view.failed=!view.base;
        return view.base?view.base+delta:nullptr;
    }
};
// miniz readers own central-directory allocations even when the ZIP is mapped.
struct ZipReader : mz_zip_archive {
    explicit ZipReader(const Mapping& map,mz_uint flags=MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY)
        : mz_zip_archive{} {
        if(!mz_zip_reader_init_mem(this,map.data,map.size,flags|FW3_ZIP_FLAG_READ_ONLY_MEMORY))fail("Invalid or unsupported ZIP");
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

static wstring try_zip_encoding(string_view bytes,UINT codePage) {
    const int length=static_cast<int>(bytes.size());
    const int count=MultiByteToWideChar(codePage,MB_ERR_INVALID_CHARS,bytes.data(),length,nullptr,0);
    if(!count)return {};
    wstring name(count,L'\0');
    if(!MultiByteToWideChar(codePage,MB_ERR_INVALID_CHARS,bytes.data(),length,name.data(),count) ||
       name.find(L'\0')!=wstring::npos)return {};
    return name;
}

static wstring decode_zip_filename(const Mapping& map,const mz_zip_archive& zip,const mz_zip_archive_file_stat& entry,
                                   string_view raw) {
    const auto ascii=all_of(raw.begin(),raw.end(),[](unsigned char ch){return ch<0x80;});
    if(entry.m_bit_flag&0x800)return ascii?wstring(raw.begin(),raw.end()):wide(raw);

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
                        auto name=try_zip_encoding(string_view(reinterpret_cast<const char*>(field+9),size-5),CP_UTF8);
                        if(!name.empty())return name;
                    }
                    field+=size+4;
                    length-=size+4;
                }
            }
        }
    }
    if(ascii)return wstring(raw.begin(),raw.end());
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

static wstring decode_zip_filename(const Mapping& map,mz_zip_archive& zip,const mz_zip_archive_file_stat& entry) {
    return decode_zip_filename(map,zip,entry,zip_filename(zip,entry.m_file_index));
}
static wstring change_summary(size_t added,size_t different,size_t same) {
    if(!changedOnly)return {};
    wstring text=L"추가 "+to_wstring(added)+L"개 · 내용 다름 "+to_wstring(different)+L"개 · 동일 "+to_wstring(same)+L"개";
    wcout<<text<<L"\n";
    return text+L"\n\n";
}
struct ZipNeedsAdvancedReader {};
struct Entry {
    fs::path path;
    unique_ptr<Handle> reserved;
    unique_ptr<unsigned char[]> compared;
    uint64_t packedSize=0, size=0;
    uint64_t centralOffset=0;
    uint64_t modified=0;
    uint64_t indexedReported=0;
    size_t offset=0;
    uint32_t index=0, crc=0;
    uint16_t method=0;
    bool directory=false,overwrite=false,completed=false,identical=false,freshOutput=false;
};
struct StreamOutput {
    HANDLE file;
    const fs::path& destination;
    uint64_t expected,reported,written=0;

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
            advance_to(out.written,out.reported);
        }
        return size;
    }
};
static constexpr size_t zipPackedWindow=8u<<20;
static size_t stream_output_window(const Entry& entry) noexcept {
    return entry.size>=(512ull<<20)?1u<<20:256u<<10;
}
static bool windowed_stream_input(const Entry& entry) noexcept {
    return entry.packedSize>=(32u<<20);
}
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
static void extract_streamed(mz_zip_archive& reader,const Mapping& m,const Entry& entry,const fs::path& dest) {
    Handle file;
    TemporaryOutput tmp(dest,&file);
    StreamOutput stream{file.h,dest,entry.size,entry.indexedReported};
    ZipMappedView view{m.map.h};
    const fw3_zip_input_window window{ZipMappedView::map,&view,zipPackedWindow};
    const auto* input=windowed_stream_input(entry)?&window:nullptr;
    if(!fw3_zip_reader_extract_to_callback(&reader,entry.index,StreamOutput::append,&stream,0,stream_output_window(entry),input) ||
       stream.written!=entry.size)
        fail(cancelled()?"Cancelled":view.failed?"Cannot map compressed ZIP data":"Streaming extraction failed or CRC mismatch");
    commit_zip_file(tmp,dest,entry);
}

static bool decode_into(const Entry& entry,const unsigned char* input,libdeflate_decompressor* decoder,
                        span<unsigned char> output) {
    size_t actual=0;
    return libdeflate_deflate_decompress(decoder,input,static_cast<size_t>(entry.packedSize),
        output.data(),output.size(),&actual)==LIBDEFLATE_SUCCESS && actual==output.size();
}

static unique_ptr<unsigned char[]> decode_buffered(const Entry& entry,const unsigned char* input,libdeflate_decompressor* decoder) {
    const auto size=static_cast<size_t>(entry.size);
    unique_ptr<unsigned char[]> output(new unsigned char[max<size_t>(1,size)]);
    if(!decode_into(entry,input,decoder,{output.get(),size}))return nullptr;
    return output;
}

static void write_zip_bytes(HANDLE file,const fs::path& dest,span<const unsigned char> data,
                            uint64_t start,uint64_t& reported,uint32_t* crc,size_t blockSize=1u<<20) {
    for(size_t pos=0;pos<data.size();) {
        const auto amount=static_cast<DWORD>(min(data.size()-pos,blockSize));
        if(cancelled())fail("Cancelled");
        if(crc)*crc=libdeflate_crc32(*crc,data.data()+pos,amount);
        if(!write_output(file,data.data()+pos,amount,&dest))fail("Cannot write output file");
        pos+=amount;
        advance_to(start+pos,reported);
    }
}

static constexpr size_t storeWindow=8u<<20;
static constexpr size_t smallZipEntry=64u<<10;
static bool windowed_store(const Entry& entry) noexcept {
    return entry.method==0 && entry.size>=(32u<<20);
}

static HANDLE create_reserved_output(const fs::path& dest) {
    return CreateFileW(dest.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
}
static bool publish_new_small_file(const Entry& entry,const fs::path& dest,span<const unsigned char> bytes,
                                   atomic<bool>& supported,Handle* reserved=nullptr) {
    Handle file;
    if(reserved)file.h=exchange(reserved->h,INVALID_HANDLE_VALUE);
    if(!supported.load(memory_order_relaxed))return false;
    // Only a complete, verified file can clear delete-on-close.
    if(file.h==INVALID_HANDLE_VALUE)file.h=create_reserved_output(dest);
    if(file.h==INVALID_HANDLE_VALUE)return false;
    if(!bytes.empty() && !write_output(file.h,bytes.data(),static_cast<DWORD>(bytes.size()),&dest))
        fail("Cannot write output file");
    restore_modified(file.h,entry.modified);
    if(cancelled())fail("Cancelled");
    FILE_DISPOSITION_INFO_EX keep{FILE_DISPOSITION_FLAG_ON_CLOSE};
    if(!SetFileInformationByHandle(file.h,FileDispositionInfoEx,&keep,sizeof(keep))) {
        const auto error=GetLastError();
        if(out_of_disk_space(error))
            throw PathError("Cannot finalize output file",L"결과 파일을 저장할 수 없습니다.",dest,error);
        supported.store(false,memory_order_relaxed);
        return false;
    }
    advance(bytes.size());
    return true;
}

static void extract_buffered(const Entry& entry,const unsigned char* input,const fs::path& dest,
                             libdeflate_decompressor* decoder,span<unsigned char> scratch={},
                             atomic<bool>* directOutput=nullptr) {
    size_t size=static_cast<size_t>(entry.size);
    unique_ptr<unsigned char[]> decoded;
    const unsigned char* data=input;
    if(entry.method==0) {
        if(entry.packedSize!=size) fail("Invalid stored entry");
    } else if(entry.compared) {
        data=entry.compared.get();
    } else if(!scratch.empty()) {
        if(!decode_into(entry,input,decoder,scratch.first(size)))fail("Deflate data is corrupt");
        data=scratch.data();
    } else {
        decoded=decode_buffered(entry,input,decoder);
        if(!decoded)fail("Deflate data is corrupt");
        data=decoded.get();
    }
    if(cancelled())fail("Cancelled");
    const bool checked=size<=smallZipEntry;
    if(checked && libdeflate_crc32(0,data,size)!=entry.crc)fail("ZIP CRC mismatch");
    if(checked && entry.freshOutput && directOutput &&
       publish_new_small_file(entry,dest,{data,size},*directOutput,entry.reserved.get()))return;
    Handle f;
    TemporaryOutput tmp(dest,&f);
    uint32_t crc=0;
    uint64_t reported=entry.indexedReported;
    write_zip_bytes(f.h,dest,{data,size},0,reported,checked?nullptr:&crc);
    if(!checked && crc!=entry.crc)fail("ZIP CRC mismatch");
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
    const auto workers=static_cast<unsigned>(max<uint64_t>(1,min<uint64_t>({threads,4,(budget-cacheBudget)/entryLimit})));
    atomic<size_t> next{0};
    uint64_t cached=0;
    mutex lock;
    exception_ptr error;
    auto worker=[&] {
        try {
            // The memory reader's index is immutable. Each worker keeps its own miniz error state.
            mz_zip_archive reader=zip;
            unique_ptr<libdeflate_decompressor,decltype(&libdeflate_free_decompressor)> decoder(nullptr,libdeflate_free_decompressor);
            for(size_t i;(i=next.fetch_add(1))<jobs.size() && !cancelled();) {
                auto& entry=*jobs[i];
                const auto dest=output/entry.path;
                Handle file;
                file.h=CreateFileW(dest.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
                BY_HANDLE_FILE_INFORMATION info{};
                const auto size=static_cast<size_t>(entry.size);
                if(file.h==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(file.h,&info) ||
                    (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) ||
                    ((uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow)!=size)continue;
                FileComparison compare{file.h};
                if(entry.method==8 && size>entryLimit) {
                    entry.identical=mz_zip_reader_extract_to_callback(&reader,entry.index,
                        FileComparison::compare,&compare,0) && compare.pos==size;
                    continue;
                }
                const auto* bytes=m.data+entry.offset;
                unique_ptr<unsigned char[]> decoded;
                if(entry.method==8) {
                    if(!decoder)decoder.reset(libdeflate_alloc_decompressor());
                    if(!decoder)fail("Cannot allocate comparison decoder");
                    decoded=decode_buffered(entry,bytes,decoder.get());
                    if(!decoded)continue;
                    bytes=decoded.get();
                }else if(entry.packedSize!=size) {
                    continue;
                }
                entry.identical=FileComparison::compare(&compare,0,bytes,size)==size &&
                    libdeflate_crc32(0,bytes,size)==entry.crc;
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
 vector<Entry> entries; PathNames roots; bool root_file=false;
 auto count=mz_zip_reader_get_num_files(&z); if(count>1000000) fail("Too many ZIP entries");entries.reserve(count);
 {
    // The reserved entries keep the path strings stable throughout duplicate checking.
    set<wstring_view,volumes::PathLess> names;
    for(unsigned i=0;i<count;i++) {
        if(cancelled())fail("Cancelled");
        mz_zip_archive_file_stat stat;
        if(!mz_zip_reader_file_stat(&z,i,&stat))fail("Cannot read ZIP entry");
        Entry entry;
        entry.path=checked_archive_path(decode_zip_filename(m,z,stat));
        auto component=entry.path.begin();
        // The output directory only depends on whether there is a single root.
        if(roots.size()<2)roots.insert(component->wstring());
        if(++component==entry.path.end() && !stat.m_is_directory)root_file=true;
        if(!stat.m_is_supported)throw ZipNeedsAdvancedReader{};
        if((stat.m_version_made_by >> 8)==3 && ((stat.m_external_attr >> 16)&0170000)==0120000)
            fail("ZIP symlinks are not supported");
        entry.offset=zip_data_offset(m,stat);
        entry.modified=zip_modified(m,z,stat);
        entry.centralOffset=stat.m_central_dir_ofs;
        entry.packedSize=stat.m_comp_size;
        entry.size=stat.m_uncomp_size;
        entry.index=stat.m_file_index;
        entry.crc=stat.m_crc32;
        entry.method=stat.m_method;
        entry.directory=stat.m_is_directory!=0;
        entries.push_back(move(entry));
        if(!names.insert(entries.back().path.native()).second)fail("Duplicate ZIP path");
    }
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
         if(entry.directory || !included(entry.path))continue;
         const auto dest=output/entry.path;
         auto [state,stamp]=destinations.destination(dest);
         if(state==PreviewState::replaced && sources.contains(stamp))state=PreviewState::blocked;
         if(state==PreviewState::replaced && stamp.size==entry.size) {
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
 const bool allowNewOutputs=entries.size()>=512 && !previewChanges && !changedOnly && !stagedSelection &&
    count_if(entries.begin(),entries.end(),[](const Entry& e){return !e.directory && e.size<=smallZipEntry;})>=64 &&
    local_ntfs(output);
 atomic<bool> directOutput{allowNewOutputs};
 set<fs::path> freshParents;
 size_t freshFiles=0;
 map<fs::path,uint64_t> directoryTimes;
 vector<Entry*> pending,comparisons;
 for(auto& e:entries) {
    if(cancelled()) fail("Cancelled");
    if(!included(e.path)) {
        if(aggregate && !e.directory) advance(e.size);
        continue;
    }
    auto dest=output/e.path;
    if(e.directory) {
         directories.ensure(dest);
         if(e.modified && !changedOnly)directoryTimes.emplace(dest,e.modified);
        continue;
    }
    const auto parent=dest.parent_path();
    if(directories.ensure(parent) && allowNewOutputs && e.size<=smallZipEntry) {
        // The directory was created by this job. CREATE_NEW still rejects
        // a destination another process creates after our directory check.
        e.freshOutput=true;
        ++freshFiles;
        if(freshParents.size()<8)freshParents.insert(parent);
        pending.push_back(&e);
        continue;
    }
    DWORD attr=GetFileAttributesW(dest.c_str());
    if(attr!=INVALID_FILE_ATTRIBUTES) {
        if(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) fail("Unsafe output conflict");
        if(sources.contains(dest))fail("Cannot overwrite a source archive");
        e.overwrite=changedOnly || choose_overwrite(dest.wstring(),true);
        if(!e.overwrite) {
            if(aggregate) advance(e.size);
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
         if(aggregate)advance(e->size);
         return true;
    }),pending.end());
 }
 uint64_t total=0,cached=0;
 for(auto* e:pending) {
     if(UINT64_MAX-total<e->size)fail("ZIP size overflow");
     total+=e->size;
     if(e->compared)cached+=max<uint64_t>(1,e->size);
 }
 const auto budget=memoryBudget-cached;
 if(!aggregate) set_total(total);
 set_phase(OperationPhase::processing);
 sort(pending.begin(),pending.end(),[](const Entry* a,const Entry* b){return a->size>b->size;});
 if(threads>1) {
    atomic<bool> stopCopy{false};
    future<void> copy,ahead;
    // Only an indexed decode guarantees a separate large-file phase.
    // Join before handing any reserved handles to the regular workers.
    const bool prepare=threads>=6 && freshFiles>=64 && total>=(64ull<<20);
    auto startCopy=[&] {
        if(prepare && !ahead.valid()) {
            try {
                ahead=async(launch::async,[&] {
                    size_t left=1024;
                    for(auto* e:pending) {
                        if(stopCopy || cancelled() || !left)break;
                        if(!e->freshOutput)continue;
                        auto file=make_unique<Handle>();
                        file->h=create_reserved_output(output/e->path);
                        if(file->h!=INVALID_HANDLE_VALUE)e->reserved=move(file);
                        --left;
                    }
                });
            }catch(const system_error&){}
        }
        if(threads<3 || copy.valid() || none_of(pending.begin(),pending.end(),
            [](const Entry* e){return e->method==0;}))return;
        try {
            copy=async(launch::async,[&] {
                for(auto* e:pending) {
                    if(stopCopy || cancelled())break;
                    if(e->method!=0 || (prepare && e->freshOutput))continue;
                    const auto dest=output/e->path;
                    if(windowed_store(*e))extract_windowed_store(m,*e,dest);
                    else extract_buffered(*e,m.data+e->offset,dest,nullptr);
                    e->completed=true;
                }
            });
        }catch(const system_error&){} // Regular file workers handle the remaining copies.
    };
    try {
        for(auto* e:pending) {
             if(!e->compared && e->method==8 && e->size>8u*1024*1024 &&
                 extract_indexed(m,z,*e,output/e->path,min<unsigned>(threads,static_cast<unsigned>(budget/(8u*1024*1024))),startCopy))
                e->completed=true;
        }
    }catch(...) {
        stopCopy=true;
        throw; // The future joins before pending or the archive mapping goes out of scope.
    }
    stopCopy=true;
    if(ahead.valid())ahead.get();
    if(copy.valid())copy.get();
    pending.erase(remove_if(pending.begin(),pending.end(),[](const Entry* e){return e->completed;}),pending.end());
 }
 const bool pipelineStore=threads>1 && pending.size()==1 && windowed_store(*pending.front()) &&
     budget>=2*max(storeWindow,mapping_granularity());
 atomic<size_t> next{0}; size_t stop=pending.size(); atomic<bool> bad{false}; mutex em; exception_ptr failure;
 const bool smallEntries=all_of(pending.begin(),pending.end(),
    [](const Entry* entry){return entry->size<=smallZipEntry;});
 // Bound the peak output buffer footprint independently of CPU count.
 mutex budgetMutex; condition_variable budgetCv; uint64_t used=0;
 auto worker=[&] {
    mz_zip_archive streamReader=z;
    unique_ptr<unsigned char[]> scratch;
    unique_ptr<libdeflate_decompressor,decltype(&libdeflate_free_decompressor)> decoder(
        libdeflate_alloc_decompressor(),libdeflate_free_decompressor);
    if(!decoder){bad=true;budgetCv.notify_all();return;}
    while(!bad && !cancelled()) {
        const size_t i=next.fetch_add(1);
        if(i>=stop)break;
        auto& entry=*pending[i];
        const bool compressed=entry.method!=0 && !entry.compared;
        const bool stream=compressed && entry.size>budget;
        const bool windowed=windowed_store(entry);
        // At most 64 workers can each hold one 64 KiB scratch buffer.
        uint64_t need=0;
        if(windowed)need=max(storeWindow,mapping_granularity())*(pipelineStore?2:1);
        else if(stream)need=stream_output_window(entry)+(windowed_stream_input(entry)?zipPackedWindow+mapping_granularity()-1:0);
        else if(compressed && !smallEntries)need=max<uint64_t>(1,entry.size);
        if(need) {
            unique_lock<mutex> lock(budgetMutex);
            while(!bad && !cancelled() && used+need>budget)budgetCv.wait_for(lock,chrono::milliseconds(100));
            if(bad || cancelled())break;
            used+=need;
        }
        try {
            const auto dest=output/entry.path;
            if(windowed)extract_windowed_store(m,entry,dest,pipelineStore);
            else if(stream) {
                extract_streamed(streamReader,m,entry,dest);
            }
            else {
                if(smallEntries && compressed && !scratch)scratch=make_unique_for_overwrite<unsigned char[]>(smallZipEntry);
                extract_buffered(entry,m.data+entry.offset,dest,decoder.get(),
                    scratch?span<unsigned char>(scratch.get(),smallZipEntry):span<unsigned char>(),&directOutput);
            }
            entry.compared.reset();
            entry.completed=true;
        } catch(...) {
            lock_guard<mutex> lock(em);
            if(!bad.exchange(true))failure=current_exception();
        }
        if(need){lock_guard<mutex> lock(budgetMutex);used-=need;}
        if(need || bad)budgetCv.notify_all();
    }
 };
 fw3::ast::scheduling::extract_files(threads,autoTune,pending.size(),smallEntries,
     freshFiles,freshParents.size(),next,stop,worker,[&]{return bad || cancelled();});
 if(cancelled())fail("Cancelled");
 if(failure)rethrow_exception(failure);
 if(bad)fail("Extraction failed");
 if(!aggregate)set_phase(OperationPhase::finalizing);
 restore_directory_times(directoryTimes);
 const Entry* firstCompleted=nullptr;
 bool multiple=false;
 for(const auto& entry:entries) {
     if(!entry.completed)continue;
     if(firstCompleted){multiple=true;break;}
     firstCompleted=&entry;
 }
 if(includePaths.size()==1 && fs::is_directory(output/fs::path(*includePaths.begin())))
     results.emplace_back(output/fs::path(*includePaths.begin()),true);
 else if(firstCompleted || entries.empty() ||
         all_of(entries.begin(),entries.end(),[](const Entry& entry){return entry.directory;})) {
     if(roots.size()==1 && !root_file)results.emplace_back(output/(*roots.begin()),true);
     else if(firstCompleted && !multiple)results.emplace_back(output/firstCompleted->path,false);
     else results.emplace_back(output,true);
 }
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
        if(!seek_output(file,position,&destination))return false;
        auto bytes=static_cast<const unsigned char*>(source);
        while(length) {
            const auto chunk=static_cast<DWORD>(min<size_t>(length,2u<<20));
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
extern "C" int LIBDEFLATEAPI fw3_literal_sample(libdeflate_compressor*,const unsigned char*,size_t);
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
        const auto* sample=blockAt(offset);
        if(!fw3_literal_sample(compressor,sample,probeBytes) &&
           libdeflate_deflate_compress(compressor,sample,probeBytes,sampleOutput,sizeof(sampleOutput)))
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
 // Keep a small-file buffer pair per worker, even when a few larger files
 // share the queue. Leave room for the largest single job to avoid a stall.
 const auto cacheCost=parallel_zip::buffered_bytes(smallZipEntry)*min<size_t>({threads,64,files.size()});
 size_t smallCount=0,largest=0;
 for(const auto& f:files){
    smallCount+=f.size<=smallZipEntry;
    largest=max(largest,static_cast<size_t>(f.size));
 }
 const bool cache=cacheCost<=budget && (smallCount==files.size() ||
    (smallCount>=64 && parallel_zip::buffered_bytes(largest)<=budget-cacheCost));
 const auto capacityBudget=cache?budget-cacheCost:budget;
 if(cache && smallCount!=files.size())
    stable_partition(files.begin(),files.end(),[](const auto& f){return f.size>smallZipEntry;});
 auto worker=[&](){
    unique_ptr<unsigned char[]> data,packed;
    unique_ptr<libdeflate_compressor,decltype(&libdeflate_free_compressor)> codec(
        libdeflate_alloc_compressor(compressionLevel),libdeflate_free_compressor);
    auto* compressor=codec.get();
    if(!compressor){bad=true;cv.notify_all();return;}
    while(!bad && !cancelled()) {
        const size_t i=next.fetch_add(1,memory_order_relaxed);
        if(i>=files.size())break;
        const bool reuse=cache && files[i].size<=smallZipEntry;
        uint64_t reserved=0;
        try {
            const auto& input=files[i];
            const auto size=input.size;
            Handle f;
            parallel_zip::open_input(input,f);
            if(!reuse) {
                const auto need=parallel_zip::buffered_bytes(static_cast<size_t>(size));
                unique_lock<mutex> guard(budgetLock);
                while(!bad && !cancelled() && used+need>capacityBudget)cv.wait_for(guard,chrono::milliseconds(100));
                if(bad || cancelled())break;
                used+=need;
                reserved=need;
            }
            const auto length=static_cast<size_t>(size);
            if(!data)data.reset(new unsigned char[reuse?smallZipEntry:max<size_t>(length,1)]);
            DWORD bytes=0;
            if(size && (!ReadFile(f.h,data.get(),static_cast<DWORD>(size),&bytes,nullptr) || bytes!=size))fail("Cannot read input");
            bool store=compressionLevel==0 || length==0 || prefer_store(size,compressor,[&](uint64_t offset){return data.get()+offset;});
            size_t n=0;
            if(!store) {
                const size_t capacity=libdeflate_deflate_compress_bound(compressor,length);
                if(!packed)packed.reset(new unsigned char[reuse?libdeflate_deflate_compress_bound(compressor,smallZipEntry):capacity]);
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
        } catch(const exception& ex) {
            lock_guard<mutex> guard(lock);
            if(!bad.exchange(true)){error=ex.what();failedInput=files[i].path;}
        }
        if(reserved) {
            data.reset();
            packed.reset();
            lock_guard<mutex> guard(budgetLock);
            used-=reserved;
        }
        if(!reuse)cv.notify_all();
    }
 };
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
 if(incremental)updateLock.h=reserve_zip_update(dest);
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
#include "ast_commands.h"
#include "advanced_archive.h"
#include "split_writer.h"
#include "zip_update.h"
#include "zip_protect.h"
#include "image_stream.h"
#include "listing_protocol.h"
template<class Begin,class Receive>
static void read_zip_listing(const fs::path& path,Begin begin,Receive receive) {
    Mapping map(path);
    ZipReader reader(map);
    const auto count=mz_zip_reader_get_num_files(&reader);
    if(count>listing_protocol::maxEntries)fail("Too many archive entries");
    begin(count);
    ListingDosTime dosTime;
    for(unsigned i=0;i<count;++i) {
        mz_zip_archive_file_stat entry;
        const char* filename;
        mz_uint length;
        if(!fw3_zip_reader_listing_stat(&reader,i,&entry,&filename,&length))fail("Cannot read ZIP entry");
        const string_view name(filename,length);
        if(length>32767 || name.find('\0')!=name.npos)fail("Invalid ZIP filename");
        const auto modified=zip_modified(map,reader,entry,&dosTime);
        receive(ListingRow{decode_zip_filename(map,reader,entry,name),
            entry.m_uncomp_size,entry.m_is_directory!=0,entry.m_comp_size,modified?unix_seconds(modified):0,modified});
    }
}
static vector<ListingRow> list_archive(const fs::path& path,bool interactive,bool passwordFromStdin,unsigned threads) {
    if(ast_commands::is_ast(path))return ast_commands::list(path,threads);
    if(advanced::needed(path))return advanced::Reader(path,interactive,passwordFromStdin).rows;
    vector<ListingRow> rows;
    read_zip_listing(path,[&](DWORD count){rows.reserve(count);},[&](ListingRow row){rows.push_back(move(row));});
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
struct ListingWriter {
    HANDLE file;
    array<unsigned char,listing_protocol::bufferSize> buffer;
    DWORD used=0;
    bool flush() noexcept {
        if(!used)return true;
        DWORD written=0;
        if(!WriteFile(file,buffer.data(),used,&written,nullptr) || written!=used)return false;
        used=0;
        return true;
    }
    void put(const void* data,DWORD bytes) {
        if(bytes>buffer.size()-used && !flush())fail("Cannot write archive listing");
        memcpy(buffer.data()+used,data,bytes);
        used+=bytes;
    }
    void count(DWORD count) {put(&count,sizeof(count));}
    void row(const ListingRow& row,bool details) {
        if(row.name.size()>listing_protocol::maxPath)fail("Filename too long");
        count(static_cast<DWORD>(row.name.size()));
        put(row.name.data(),static_cast<DWORD>(row.name.size()*sizeof(wchar_t)));
        put(&row.size,sizeof(row.size));
        count(row.directory?1:0);
        if(details){put(&row.packed,sizeof(row.packed));put(&row.modified,sizeof(row.modified));}
    }
    void write_error(const wstring& detail) noexcept {
        if(!flush())return;
        const DWORD header[]{listing_protocol::error,static_cast<DWORD>(min<size_t>(detail.size(),listing_protocol::maxError))};
        DWORD written=0;
        if(WriteFile(file,header,sizeof(header),&written,nullptr) && written==sizeof(header))
            WriteFile(file,detail.data(),header[1]*sizeof(wchar_t),&written,nullptr);
    }
};
static void write_listing(HANDLE h,const vector<ListingRow>& rows,bool details) {
    ListingWriter writer{h};
    writer.count(static_cast<DWORD>(rows.size()));
    for(const auto& row:rows)writer.row(row,details);
    if(!writer.flush())fail("Cannot write archive listing");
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

static size_t verify_zip(const fs::path& path,unsigned threads) {
    Mapping mapping(path);
    ZipReader zip(mapping);
    const auto count=mz_zip_reader_get_num_files(&zip);
    if(count>1000000)fail("Too many ZIP entries");
    uint64_t total=0;
    unsigned nonempty=0;
    for(unsigned i=0;i<count;++i) {
        if(cancelled())fail("Cancelled");
        mz_zip_archive_file_stat item{};
        if(!mz_zip_reader_file_stat(&zip,i,&item))fail("Invalid ZIP entry");
        if(!item.m_is_supported)throw ZipNeedsAdvancedReader{};
        if(UINT64_MAX-total<item.m_uncomp_size)fail("ZIP size overflow");
        total+=item.m_uncomp_size;
        if(!item.m_is_directory && item.m_uncomp_size)++nonempty;
    }
    set_total(total);
    set_phase(OperationPhase::processing);
    constexpr size_t bufferedLimit=4u<<20;
    const unsigned restartWorkers=nonempty && nonempty<=2?
        max(1u,min(threads,static_cast<unsigned>(zip_buffer_budget(64ull<<20)/zipRestartSpan))/nonempty):0;
    // Each worker owns decoder state. The central directory is immutable,
    // while miniz keeps its last error on the individual archive object.
    atomic<unsigned> next{0};
    atomic<bool> stopped{false};
    exception_ptr failure;
    mutex failureLock;
    auto worker=[&] {
        try {
            mz_zip_archive metadata=zip;
            unique_ptr<libdeflate_decompressor,decltype(&libdeflate_free_decompressor)> decoder(nullptr,libdeflate_free_decompressor);
            unique_ptr<unsigned char[]> buffer;
            size_t capacity=0;
            for(unsigned i;!stopped && !cancelled() && (i=next.fetch_add(1,memory_order_relaxed))<count;) {
                mz_zip_archive_file_stat item{};
                if(!mz_zip_reader_file_stat(&metadata,i,&item))fail("Invalid ZIP entry");
                const auto data=zip_data_offset(mapping,item);
                const auto* local=mapping.data+item.m_local_header_ofs;
                auto damaged=[&] {
                    if(cancelled())fail("Cancelled");
                    throw PathError("Archive integrity check failed",L"압축 파일의 데이터가 손상되었습니다.",
                        decode_zip_filename(mapping,metadata,item));
                };
                if(u16(local+8)!=item.m_method || (!(u16(local+6)&8) && u32(local+14)!=item.m_crc32))
                    damaged();
                if(item.m_is_directory || !item.m_comp_size) {
                    if(item.m_uncomp_size || item.m_crc32)damaged();
                    continue;
                }
                if(item.m_method==0) {
                    if(item.m_comp_size!=item.m_uncomp_size)damaged();
                    uint32_t crc=0;
                    for(uint64_t pos=0;pos<item.m_comp_size;) {
                        if(cancelled() || stopped)return;
                        const auto bytes=static_cast<size_t>(min<uint64_t>(1u<<20,item.m_comp_size-pos));
                        crc=libdeflate_crc32(crc,mapping.data+data+pos,bytes);
                        pos+=bytes;
                        advance(bytes);
                    }
                    if(crc!=item.m_crc32)damaged();
                    continue;
                }
                if(item.m_uncomp_size && item.m_uncomp_size<=bufferedLimit && item.m_comp_size<=bufferedLimit) {
                    if(!decoder)decoder.reset(libdeflate_alloc_decompressor());
                    if(!decoder)fail("Cannot allocate ZIP decoder");
                    const auto size=static_cast<size_t>(item.m_uncomp_size);
                    if(size>capacity) {
                        capacity=min(bufferedLimit,max(size,capacity*2));
                        buffer.reset(new unsigned char[capacity]);
                    }
                    size_t done=0;
                    if(libdeflate_deflate_decompress(decoder.get(),mapping.data+data,static_cast<size_t>(item.m_comp_size),
                        buffer.get(),size,&done)==LIBDEFLATE_SUCCESS && done==size) {
                        if(libdeflate_crc32(0,buffer.get(),done)!=item.m_crc32)damaged();
                        advance(done);
                        continue;
                    }
                }
                uint64_t indexedDone=0;
                if(restartWorkers) {
                    const auto offsets=zip_restart_offsets(mapping,metadata,item.m_central_dir_ofs,item.m_uncomp_size,item.m_comp_size);
                    if(!offsets.empty() && verify_indexed_zip(mapping.data+data,item,offsets,restartWorkers,stopped,indexedDone))
                        continue;
                    if(stopped)return;
                }
                struct Consumption {uint64_t done,limit,reported;const atomic<bool>& stop;};
                Consumption state{0,item.m_uncomp_size,indexedDone,stopped};
                auto consume=[](void* context,mz_uint64 offset,const void*,size_t bytes)->size_t {
                    auto& state=*static_cast<Consumption*>(context);
                    if(cancelled() || state.stop || offset!=state.done || bytes>state.limit-state.done)return 0;
                    state.done+=bytes;
                    advance_to(state.done,state.reported);
                    return bytes;
                };
                if(!mz_zip_reader_extract_to_callback(&metadata,i,consume,&state,0) || state.done!=item.m_uncomp_size ||
                    (!state.done && item.m_crc32)) {
                    if(stopped)return;
                    damaged();
                }
            }
        }catch(...) {
            lock_guard guard(failureLock);
            if(!failure)failure=current_exception();
            stopped=true;
        }
    };
    run_file_workers(total>=8u<<20?min(threads,8u):1,count,worker);
    if(cancelled())fail("Cancelled");
    if(failure)rethrow_exception(failure);
    return count;
}

static void verify_archive(const fs::path& path,bool passwordFromStdin,unsigned threads) {
    size_t count=0;
    if(ast_commands::is_ast(path))count=ast_commands::test(path,threads);
    else if(advanced::needed(path))count=advanced::verify(path,passwordFromStdin);
    else try{count=verify_zip(path,threads);}catch(const ZipNeedsAdvancedReader&){count=advanced::verify(path,passwordFromStdin);}
    cout<<"Test passed: "<<utf8(path.wstring())<<" ("<<count<<" entries)\n";
}
static int show_help(ostream& out,int result) {
    out<<"FW3 Compress 1.1.82\n"
        "FW3 AST Gen3 (R1005): fw3 compress <paths> --output <name.ast> (automatic codec); list, test, extract\n"
        "Usage: fw3 compress <file-or-folder>... [--output <archive>] [--threads <n|auto>] [--level <0-9>]\n"
        "                     [--incremental] [--exclude-common] [--volume-size <bytes> [--recovery]]\n"
        "       fw3 extract <archive>... [--output <dir> | --archive-folder <dir>] [--threads <n|auto>] [--include <path>] [--include-file <UTF-8 file>]\n"
        "                   [--changed-only | --preview-changes] [--password-stdin] [--on-conflict <ask|overwrite|skip|fail>]\n"
        "       --archive-folder always extracts under <dir>/<archive name without extension>.\n"
        "       fw3 list <archive> [--json] [--password-stdin]\n"
        "       fw3 test <archive> [--threads <n|auto>] [--password-stdin]\n"
        "       fw3 update <zip> [--within <member-folder>] [--add <file-or-folder>]... [--remove <member>]...\n"
        "       fw3 protect <zip> --password-stdin\n"
        "       fw3 repair <recovery-file>\n"
        "       fw3 cleanup-interrupted\n"
        "       fw3 --help\n";
    return result;
}

int wmain(int argc,wchar_t** argv) {
    HANDLE listingError=nullptr;
    unique_ptr<ListingWriter> listingPipe;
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
        bool levelRequested=false,incremental=false,pathsOnly=false,passwordFromStdin=false,excludeCommon=false,json=false;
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
                levelRequested=true;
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
            }else if(a==L"--archive-folder" && cmd==L"extract" && i+1<argc) {
                if(!output.empty() || !argv[i+1][0])fail("Specify one extraction destination");
                output=argv[++i];
                forceArchiveFolder=true;
            }else if(a==L"--output" && i+1<argc) {
                if(forceArchiveFolder)fail("Specify one extraction destination");
                output=argv[++i];
            }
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
            if(cmd==L"list-details" && resultHandle && GetFileType(resultHandle)==FILE_TYPE_PIPE) {
                listingPipe.reset(new ListingWriter{resultHandle});
                if(ast_commands::is_ast(inputs[0])) {
                    auto rows=ast_commands::list(inputs[0],threads);
                    listingPipe->count(static_cast<DWORD>(rows.size()));
                    for(auto& row:rows)listingPipe->row(row,true);
                }else if(advanced::needed(inputs[0])) {
                    const advanced::Reader reader(inputs[0],true,passwordFromStdin);
                    listingPipe->count(static_cast<DWORD>(reader.rows.size()));
                    for(const auto& row:reader.rows)listingPipe->row(row,true);
                }else read_zip_listing(inputs[0],
                    [&](DWORD count){listingPipe->count(count);},[&](const ListingRow& row){listingPipe->row(row,true);});
                if(!listingPipe->flush())fail("Cannot write archive listing");
                CloseHandle(resultHandle);
                resultHandle=nullptr;
                listingError=nullptr;
                listingPipe.reset();
            }else {
                const auto rows=list_archive(inputs[0],cmd==L"list-details" && resultHandle,passwordFromStdin,threads);
                if(resultHandle) {
                    write_listing(resultHandle,rows,cmd==L"list-details");
                    resultHandle=nullptr;
                }else if(json)write_json_listing(rows);
                else for(const auto& row:rows)cout<<utf8(row.name)<<"\t"<<row.size<<"\n";
            }
        }else if(cmd==L"repair") {
            if(inputs.size()!=1)fail("Select one recovery file");
            rescue::repair(inputs.front());
        }else if(cmd==L"test") {
            if(inputs.size()!=1)fail("Test requires exactly one archive");
            verify_archive(inputs.front(),passwordFromStdin,threads);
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
                if(!ast_commands::is_ast(path) && advanced::needed(path)) {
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
                    else if(ast_commands::is_ast(job.path))fw3::archive::read(job.path,1,[&](auto& rows){add(ast_commands::total(rows,!includePaths.empty()));});
                    else add(archive_size(job.path));
                }
                set_total(total);
            }
            for(auto& job:jobs) {
                if(cancelled())fail("Cancelled");
                if(ast_commands::is_ast(job.path))ast_commands::extract(job.path,output,threads,sources,aggregate);
                else if(job.reader)advanced::unpack(*job.reader,output,sources,aggregate);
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
            if(extension==L".ast") {
                if(volumeSize || incremental || recovery || levelRequested)fail("AST automatically selects compression and requires a single archive");
                ast_commands::create(inputs,output,threads,excludeCommon);
            }else if(volumeSize || extension==L".7z") {
                if(incremental)fail("Incremental compression requires a regular ZIP");
                compress_with_seven(inputs,output,volumeSize,threads,excludeCommon);
            }else {
                if(extension!=L".zip")fail("Choose a ZIP, AST or 7z output");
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
        if(auto sys=dynamic_cast<const std::system_error*>(&e);sys && sys->code().category()==std::system_category())
            outputStorageError.capture(static_cast<DWORD>(sys->code().value()),nullptr);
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
        if(listingPipe)listingPipe->write_error(detail);
        else if(listingError) {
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
