#pragma once
#include <array>

static constexpr uint64_t ticksPerSecond=10000000;
static constexpr int64_t windowsEpoch=11644473600LL;

static uint64_t file_ticks(FILETIME time) {
    return (uint64_t(time.dwHighDateTime)<<32)|time.dwLowDateTime;
}

static int64_t unix_seconds(uint64_t ticks) {
    return static_cast<int64_t>(ticks/ticksPerSecond)-windowsEpoch;
}

static uint64_t unix_file_ticks(int64_t seconds) {
    if(seconds<=-windowsEpoch || seconds>int64_t(INT64_MAX/ticksPerSecond)-windowsEpoch)return 0;
    return uint64_t(seconds+windowsEpoch)*ticksPerSecond;
}

static void restore_modified(HANDLE handle,uint64_t ticks) {
    if(!ticks)return;
    FILETIME modified{DWORD(ticks),DWORD(ticks>>32)};
    if(!SetFileTime(handle,nullptr,nullptr,&modified)) {
        outputStorageError.capture(GetLastError(),nullptr,handle);
        fail("Cannot restore modification time");
    }
}

static void restore_directory_times(const map<fs::path,uint64_t>& directories) {
    for(auto it=directories.rbegin();it!=directories.rend();++it) {
        if(cancelled())fail("Cancelled");
        Handle dir;
        dir.h=CreateFileW(it->first.c_str(),FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        BY_HANDLE_FILE_INFORMATION info{};
        if(dir.h==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(dir.h,&info) ||
            !(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))
            fail("Cannot restore directory modification time");
        restore_modified(dir.h,it->second);
    }
}

struct ZipTimestamp {
    MZ_TIME_T dos;
    // NTFS extra field with the UTC modification time. Access and creation times are absent (zero).
    std::array<uint32_t,9> extra;
    explicit ZipTimestamp(uint64_t ticks):dos(static_cast<MZ_TIME_T>(max<int64_t>(0,unix_seconds(ticks)))),
        extra{0x0020000a,0,0x00180001,uint32_t(ticks),uint32_t(ticks>>32),0,0,0,0} {}
    const char* bytes() const {return reinterpret_cast<const char*>(extra.data());}
    static constexpr unsigned size=36;
};

struct ListingDosTime {
    uint32_t previous=0;
    uint64_t ticks=0;

    uint64_t read(uint16_t time,uint16_t date) {
        const auto key=(uint32_t(date)<<16)|time;
        if(key!=previous) {
            const auto seconds=fw3_zip_dos_to_time(time,date);
            ticks=seconds>0?unix_file_ticks(seconds):0;
            previous=key;
        }
        return ticks;
    }
};

static uint64_t zip_modified(const Mapping& map,const mz_zip_archive& zip,const mz_zip_archive_file_stat& entry,
                             ListingDosTime* dosTime=nullptr) {
    uint64_t modified=entry.m_time>0?unix_file_ticks(entry.m_time):0;
    const auto base=zip.m_central_directory_file_ofs;
    if(base>map.size || entry.m_central_dir_ofs>map.size-base)return modified;
    const auto pos=static_cast<size_t>(base+entry.m_central_dir_ofs);
    if(map.size-pos<46)return modified;
    const auto* header=map.data+pos;
    const auto date=u16(header+14);
    if(!date)modified=0;
    bool hasUnixTime=false;
    const size_t offset=46u+u16(header+28);
    size_t remaining=u16(header+30);
    if(offset>map.size-pos || remaining>map.size-pos-offset)return modified;
    for(const auto* field=header+offset;remaining>=4;) {
        const size_t length=u16(field+2);
        if(length>remaining-4)break;
        if(u16(field)==0x000a && length>=8) {
            const auto* attribute=field+8;
            for(size_t left=length-4;left>=4;) {
                const size_t size=u16(attribute+2);
                if(size>left-4)break;
                if(u16(attribute)==1 && size>=24) {
                    const uint64_t ticks=u32(attribute+4)|(uint64_t(u32(attribute+8))<<32);
                    if(ticks && ticks<=INT64_MAX)return ticks;
                }
                attribute+=4+size;
                left-=4+size;
            }
        }else if(u16(field)==0x5455 && length>=5 && (field[4]&1)) {
            modified=unix_file_ticks(static_cast<int32_t>(u32(field+5)));
            hasUnixTime=true;
        }
        field+=4+length;
        remaining-=4+length;
    }
    return dosTime && date && !hasUnixTime?dosTime->read(u16(header+12),date):modified;
}
