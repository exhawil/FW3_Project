#pragma once
#include <array>
#include <bit>
#include "Fw3Data.hpp"

// An open, unshared journal is the live job's lease. Records identify files by
// the filesystem identity captured while we own them, never by the name alone.
class InterruptedWork {
public:
    enum class Kind : uint32_t { file=1,stagedFile,directory,firstVolume,published,rollingFile };
    static constexpr uint32_t noSlot=64;

private:
    struct Identity {
        DWORD volume,high,low,createdHigh,createdLow;
        bool operator==(const Identity&) const=default;
    };
    struct Header {
        Kind kind;
        uint32_t length;
        Identity id;
    };
    struct Record {
        Header header;
        fs::path path;
    };
    enum class Presence { missing,owned,retry };
    static constexpr uint64_t magic=0x31584e5454335746; // FW3TTNX1
    static constexpr DWORD inspectFlags=FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT;
    static constexpr DWORD shareAll=FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE;
    Handle journal;
    fs::path journalPath;
    mutex lock;
    vector<unsigned char> buffer;
    map<fs::path,Identity> staged;
    atomic<uint64_t> activeSlots{0};
    atomic<bool> provisionalSupported{true};
    bool replay=false,unwritable=false;

    static fs::path folder() {
        const auto data=fw3::data::directory(L"FW3 Compress");
        return data.empty()?fs::path{}:data/L"Interrupted";
    }

    static bool identify(HANDLE file,Identity& identity,bool directory) noexcept {
        BY_HANDLE_FILE_INFORMATION info{};
        if(!GetFileInformationByHandle(file,&info) || info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT ||
            bool(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=directory ||
            (!info.nFileIndexHigh && !info.nFileIndexLow))return false;
        identity={info.dwVolumeSerialNumber,info.nFileIndexHigh,info.nFileIndexLow,
            info.ftCreationTime.dwHighDateTime,info.ftCreationTime.dwLowDateTime};
        return true;
    }

    static bool dispose(HANDLE file) noexcept {
        FILE_DISPOSITION_INFO remove{TRUE};
        return SetFileInformationByHandle(file,FileDispositionInfo,&remove,sizeof(remove))!=FALSE;
    }

    static Presence open_owned(const fs::path& path,const Header& record,DWORD access,Handle& file) {
        const bool directory=record.kind==Kind::directory;
        file.h=CreateFileW(path.c_str(),access|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,
            nullptr,OPEN_EXISTING,inspectFlags,nullptr);
        if(file.h==INVALID_HANDLE_VALUE) {
            const auto error=GetLastError();
            return error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND?Presence::missing:Presence::retry;
        }
        Identity id{};
        return identify(file.h,id,directory) && id==record.id?Presence::owned:Presence::missing;
    }

    static bool discard(const fs::path& path,const Header& record) {
        Handle file;
        switch(open_owned(path,record,DELETE,file)) {
            case Presence::missing:return true;
            case Presence::retry:return false;
            case Presence::owned:
                return dispose(file.h) || (record.kind==Kind::directory && GetLastError()==ERROR_DIR_NOT_EMPTY);
        }
        return false;
    }

    static bool stage_path(const fs::path& path) {
        for(auto parent=path.parent_path();parent.has_relative_path();parent=parent.parent_path())
            if(parent.extension()==L".fw3parts")return true;
        return false;
    }

    static bool valid(const Record& record) {
        const auto& path=record.path;
        if(!path.is_absolute() || path!=path.lexically_normal() || path.native().find(L'\0')!=wstring::npos ||
            path.relative_path().native().find(L':')!=wstring::npos)return false;
        switch(record.header.kind) {
            case Kind::file:
            case Kind::rollingFile:return path.filename().native().starts_with(L".fw3tmp-");
            case Kind::stagedFile:return stage_path(path);
            case Kind::directory:return path.extension()==L".fw3parts" || stage_path(path);
            case Kind::firstVolume:return path.parent_path().extension()==L".fw3parts" && path.extension()==L".001";
            case Kind::published:return path.parent_path().extension()==L".fw3parts";
        }
        return false;
    }

    static bool clean(HANDLE file) {
        // Mapping the append-only file avoids allocating a second copy of all
        // temporary paths. A killed writer can only leave an incomplete tail.
        LARGE_INTEGER bytes{};
        if(!GetFileSizeEx(file,&bytes) || bytes.QuadPart<0 || uint64_t(bytes.QuadPart)>SIZE_MAX)return false;
        const auto length=static_cast<size_t>(bytes.QuadPart);
        if(length<sizeof(magic))return true;
        Handle mapping;
        mapping.h=CreateFileMappingW(file,nullptr,PAGE_READONLY,0,0,nullptr);
        if(!mapping.h)return false;
        const auto* raw=static_cast<const unsigned char*>(MapViewOfFile(mapping.h,FILE_MAP_READ,0,0,0));
        if(!raw)return false;
        struct Unmap {const void* view;~Unmap(){UnmapViewOfFile(view);}} unmap{raw};
        if(memcmp(raw,&magic,sizeof(magic)))return false;

        // A slot is reused only after its previous file has been published or
        // deleted. Its last complete record is the only cleanup candidate.
        array<size_t,noSlot> latest{};
        const auto read_record=[&](const Header& header,size_t pathOffset) {
            wstring path(header.length,L'\0');
            memcpy(path.data(),raw+pathOffset,path.size()*sizeof(wchar_t));
            return Record{header,move(path)};
        };
        auto records=[&](bool collectSlots,auto receive) {
            for(size_t offset=sizeof(magic);length-offset>=sizeof(Header);) {
                Header header{};
                memcpy(&header,raw+offset,sizeof(header));
                offset+=sizeof(header);
                if(!header.length || header.length>32767)return false;
                uint32_t slot=noSlot;
                if(header.kind==Kind::rollingFile) {
                    if(length-offset<sizeof(slot))break;
                    memcpy(&slot,raw+offset,sizeof(slot));
                    offset+=sizeof(slot);
                    if(slot>=noSlot)return false;
                }
                const size_t count=header.length*sizeof(wchar_t);
                if(length-offset<count)break;
                if(slot!=noSlot) {
                    if(collectSlots)latest[slot]=offset;
                    offset+=count;
                    continue;
                }
                const auto record=read_record(header,offset);
                offset+=count;
                if(!valid(record) || !receive(record))return false;
            }
            return true;
        };
        bool rollBack=false,checkedFirst=false,retryVolume=false;
        if(!records(true,[&](const Record& record) {
            if(record.header.kind==Kind::firstVolume) {
                if(checkedFirst)return false;
                checkedFirst=true;
                Handle staged,published;
                const auto final=record.path.parent_path().parent_path()/record.path.filename();
                const auto source=open_owned(record.path,record.header,0,staged);
                const auto target=open_owned(final,record.header,0,published);
                if(source==Presence::retry || target==Presence::retry)return false;
                // Moving the first volume is the commit point. If it has left
                // staging we cannot prove that the set was never published.
                rollBack=source==Presence::owned && target!=Presence::owned;
            }
            return record.header.kind!=Kind::published || checkedFirst;
        }))return false;
        vector<Record> active;
        for(const auto pathOffset:latest) {
            if(!pathOffset)continue;
            Header header{};
            memcpy(&header,raw+pathOffset-sizeof(uint32_t)-sizeof(header),sizeof(header));
            auto record=read_record(header,pathOffset);
            if(!valid(record))return false;
            active.push_back(move(record));
        }
        if(rollBack && !records(false,[&](const Record& record) {
            if(record.header.kind==Kind::published) {
                const auto final=record.path.parent_path().parent_path()/record.path.filename();
                if(!discard(final,record.header))retryVolume=true;
            }
            return true;
        }))return false;
        // Keep the staged first volume as proof if rollback has to be retried.
        if(retryVolume)return false;
        vector<Record> directories;
        bool complete=true;
        if(!records(false,[&](const Record& record) {
            if(record.header.kind==Kind::directory)directories.push_back(record);
            else if((record.header.kind==Kind::file || record.header.kind==Kind::stagedFile) &&
                    !discard(record.path,record.header))complete=false;
            return true;
        }))return false;
        for(const auto& record:active)
            if(!discard(record.path,record.header))complete=false;
        for(auto it=directories.rbegin();it!=directories.rend();++it)
            if(!discard(it->path,it->header))complete=false;
        return complete;
    }

    void begin() {
        auto root=folder();
        if(root.empty())fail("Cannot locate the interrupted-work folder");
        fs::create_directories(root);
        GUID guid{};
        wchar_t name[40]{};
        if(FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid,name,static_cast<int>(std::size(name))))
            fail("Cannot reserve an interrupted-work journal");
        journalPath=root/(wstring(name)+L".fw3job");
        journal.h=CreateFileW(journalPath.c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(journal.h==INVALID_HANDLE_VALUE)
            throw PathError("Cannot create interrupted-work journal",L"중단 복구 기록을 만들 수 없습니다.",journalPath,GetLastError());
        if(!write_output(journal.h,&magic,sizeof(magic),&journalPath))fail("Cannot initialize interrupted-work journal");
    }

public:
    uint32_t reserve_slot() noexcept {
        auto used=activeSlots.load(memory_order_relaxed);
        while(used!=UINT64_MAX) {
            const auto slot=std::countr_zero(~used);
            if(activeSlots.compare_exchange_weak(used,used|(uint64_t{1}<<slot),
                memory_order_acquire,memory_order_relaxed))
                return static_cast<uint32_t>(slot);
        }
        return noSlot;
    }

    void release_slot(uint32_t slot) noexcept {
        if(slot!=noSlot)activeSlots.fetch_and(~(uint64_t{1}<<slot),memory_order_release);
    }

    ~InterruptedWork() {
        if(journal.h!=INVALID_HANDLE_VALUE)try {
            if(!replay || clean(journal.h))dispose(journal.h);
        }catch(...){}
    }

    static void recover() noexcept {
        try {
            const auto root=folder();
            if(root.empty())return;
            error_code error;
            for(fs::directory_iterator it(root,error),end;!error && it!=end;it.increment(error)) {
                if(it->path().extension()!=L".fw3job")continue;
                Handle old;
                old.h=CreateFileW(it->path().c_str(),GENERIC_READ|DELETE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
                Identity id{};
                if(old.h!=INVALID_HANDLE_VALUE && identify(old.h,id,false) && clean(old.h))dispose(old.h);
            }
        }catch(...){}
    }

    void track(Kind kind,const fs::path& path,HANDLE file=INVALID_HANDLE_VALUE,uint32_t slot=noSlot) {
        const auto absolute=fs::absolute(path).lexically_normal();
        Handle opened;
        if(file==INVALID_HANDLE_VALUE) {
            opened.h=CreateFileW(absolute.c_str(),FILE_READ_ATTRIBUTES,shareAll,nullptr,OPEN_EXISTING,inspectFlags,nullptr);
            file=opened.h;
        }
        Header header{slot==noSlot?kind:Kind::rollingFile,static_cast<uint32_t>(absolute.native().size()),{}};
        if(file==INVALID_HANDLE_VALUE || !identify(file,header.id,kind==Kind::directory))
            throw PathError("Cannot identify output for interrupted-work recovery",L"중단 복구를 위해 작업 파일을 확인할 수 없습니다.",absolute);
        if(!header.length || header.length>32767)fail("Interrupted-work path is too long");
        lock_guard guard(lock);
        if(unwritable)fail("Cannot write interrupted-work journal");
        if(journal.h==INVALID_HANDLE_VALUE)begin();
        const size_t count=header.length*sizeof(wchar_t);
        const size_t pathOffset=sizeof(header)+(slot==noSlot?0:sizeof(slot));
        buffer.resize(pathOffset+count);
        memcpy(buffer.data(),&header,sizeof(header));
        if(slot!=noSlot)memcpy(buffer.data()+sizeof(header),&slot,sizeof(slot));
        memcpy(buffer.data()+pathOffset,absolute.c_str(),count);
        if(!write_output(journal.h,buffer.data(),static_cast<DWORD>(buffer.size()),&journalPath)) {
            unwritable=true;
            fail("Cannot write interrupted-work journal");
        }
        if(kind!=Kind::file)replay=true;
        if(kind==Kind::stagedFile)staged.insert_or_assign(absolute,header.id);
    }

    HANDLE create_file(Kind kind,const fs::path& path,DWORD access,DWORD flags,uint32_t* slot=nullptr) {
        // On filesystems that support clearing delete-on-close, even a crash
        // between creation and the ownership record cannot leak a file.
        bool provisional=provisionalSupported.load(memory_order_relaxed);
        for(;;) {
            Handle file;
            file.h=CreateFileW(path.c_str(),access|FILE_READ_ATTRIBUTES|DELETE,0,nullptr,CREATE_NEW,
                flags|(provisional?FILE_FLAG_DELETE_ON_CLOSE:0),nullptr);
            if(file.h==INVALID_HANDLE_VALUE)return INVALID_HANDLE_VALUE;
            try{track(kind,path,file.h,slot?*slot:noSlot);}
            catch(...){dispose(file.h);throw;}
            if(provisional) {
                FILE_DISPOSITION_INFO_EX keep{FILE_DISPOSITION_FLAG_ON_CLOSE};
                if(!SetFileInformationByHandle(file.h,FileDispositionInfoEx,&keep,sizeof(keep))) {
                    // Retain the provisional record if this filesystem cannot disarm deletion.
                    if(slot && *slot!=noSlot) {
                        *slot=noSlot;
                        failed_removal();
                    }
                    provisionalSupported.store(false,memory_order_relaxed);
                    provisional=false;
                    continue;
                }
            }
            const auto result=file.h;
            file.h=INVALID_HANDLE_VALUE;
            return result;
        }
    }

    void failed_removal() noexcept {
        lock_guard guard(lock);
        replay=true;
    }

    bool owns_staged(const fs::path& path,HANDLE file) {
        const auto entry=staged.find(path);
        Identity id{};
        return entry!=staged.end() && identify(file,id,false) && id==entry->second;
    }

    bool has_staged(const fs::path& path) const {
        return staged.contains(path);
    }

    void remove_staged(const fs::path& path) {
        const auto entry=staged.find(path);
        if(entry==staged.end() || !discard(path,{Kind::stagedFile,0,entry->second}))
            fail("Cannot remove a staged archive volume");
        staged.erase(entry);
    }

    void publish(const fs::path& source,const fs::path& destination,Kind recordKind=Kind::stagedFile) {
        Handle file;
        file.h=CreateFileW(source.c_str(),DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ,
            nullptr,OPEN_EXISTING,inspectFlags,nullptr);
        if(file.h==INVALID_HANDLE_VALUE || !owns_staged(source,file.h))
            throw PathError("Cannot identify staged archive volume",L"저장할 분할 파일을 확인할 수 없습니다.",source);
        if(recordKind==Kind::published)track(recordKind,source,file.h);
        if(const auto error=rename_output(file.h,destination,false))
            throw PathError("Cannot publish archive",L"압축 파일을 저장할 수 없습니다.",destination,error);
    }

    void record_first(const fs::path& path) {
        Handle file;
        file.h=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,shareAll,nullptr,OPEN_EXISTING,inspectFlags,nullptr);
        if(file.h==INVALID_HANDLE_VALUE || !owns_staged(path,file.h))fail("Cannot identify the first archive volume");
        track(Kind::firstVolume,path,file.h);
    }

    static bool discard_open(HANDLE file) noexcept {return dispose(file);}
};

static InterruptedWork interruptedWork;
