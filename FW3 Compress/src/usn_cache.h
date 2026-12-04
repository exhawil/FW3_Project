#pragma once
#include <winioctl.h>
#include "Fw3Data.hpp"

// This per-user cache binds a local file-version observation to the SHA-256 of
// the exact base archive. A copied archive never supplies its own trust data.
class UsnCache {
    static constexpr uint64_t slotBytes=1000000; // Four bounded per-user slots.
    struct Stamp {uint64_t journal,volume,id,idHigh,usn,size;};
    struct Journal {uint64_t id;USN first;};
    map<wstring,Journal> journals;
    map<string,Stamp> before,old;
    fs::path cache;
    bool stamp(const parallel_zip::Input& input,Stamp& out) {
        wchar_t root[MAX_PATH];
        if(!GetVolumePathNameW(input.path.c_str(),root,MAX_PATH))return false;
        auto it=journals.find(root);
        if(it==journals.end()) {
            Journal j{};
            Handle rootDir;rootDir.h=CreateFileW(root,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
            USN_JOURNAL_DATA_V2 data{};DWORD bytes=0;
            if(rootDir.h!=INVALID_HANDLE_VALUE && DeviceIoControl(rootDir.h,FSCTL_QUERY_USN_JOURNAL,nullptr,0,&data,sizeof(data),&bytes,nullptr))
                j={data.UsnJournalID,max(data.FirstUsn,data.LowestValidUsn)};
            it=journals.emplace(root,j).first;
        }
        if(!it->second.id)return false;
        Handle file;file.h=CreateFileW(input.path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(file.h==INVALID_HANDLE_VALUE)return false;
        alignas(8) unsigned char record[4096]{};DWORD bytes=0;BY_HANDLE_FILE_INFORMATION info{};
        if(!DeviceIoControl(file.h,FSCTL_READ_FILE_USN_DATA,nullptr,0,record,sizeof(record),&bytes,nullptr) ||
           bytes<offsetof(USN_RECORD_V2,FileName) || !GetFileInformationByHandle(file.h,&info))return false;
        if(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT) ||
           ((uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow)!=input.size || file_ticks(info.ftLastWriteTime)!=input.modified)return false;
        auto r=reinterpret_cast<const USN_RECORD_V2*>(record);
        uint64_t id[2]{};USN usn=0;
        if(r->MajorVersion==2){id[0]=r->FileReferenceNumber;usn=r->Usn;}
        else if(r->MajorVersion==3 && bytes>=offsetof(USN_RECORD_V3,FileName)) {
            const auto* v3=reinterpret_cast<const USN_RECORD_V3*>(record);
            memcpy(id,v3->FileReferenceNumber.Identifier,sizeof(id));usn=v3->Usn;
        }else return false;
        if(usn<=0 || usn<it->second.first)return false;
        out={it->second.id,info.dwVolumeSerialNumber,id[0],id[1],uint64_t(usn),input.size};return true;
    }
public:
    void prepare(const fs::path& dest,const vector<parallel_zip::Input>& files,const Mapping* base) {
        const auto dir=fw3::data::directory(L"FW3 Compress\\Journal");
        if(dir.empty())return;
        error_code ec;fs::create_directories(dir,ec);if(ec)return;
        cache=dir/(L"v1-"+to_wstring(hash<wstring>{}(lower(fs::absolute(dest).wstring()))%4)+L".idx");
        for(auto& f:files){Stamp s{};if(stamp(f,s))before.emplace(f.name,s);}
        if(!base || before.empty())return;
        if(fs::file_size(cache,ec)>slotBytes || ec)return;
        ifstream in(cache,ios::binary);
        parallel_zip::Digest digest{};uint32_t count=0;
        if(!in.read((char*)digest.data(),digest.size()) || !in.read((char*)&count,4) || count>1000000 ||
           digest!=parallel_zip::sha256(base->file.h,base->size))return;
        for(uint32_t i=0;i<count;++i) {
            uint32_t len;Stamp s{};
            if(!in.read((char*)&len,4) || !len || len>32768){old.clear();return;}
            string name(len,'\0');
            if(!in.read(name.data(),len)||!in.read((char*)&s,sizeof(s))){old.clear();return;}
            old.emplace(move(name),s);
        }
    }
    bool unchanged(const string& name)const {
        auto a=before.find(name),b=old.find(name);
        return a!=before.end() && b!=old.end() && !memcmp(&a->second,&b->second,sizeof(Stamp));
    }
    void save(HANDLE archive,uint64_t size,const vector<parallel_zip::Input>& files) {
        if(before.empty())return;
        auto digest=parallel_zip::sha256(archive,size);
        auto tmp=cache;tmp+=L"."+to_wstring(GetCurrentProcessId());
        ofstream f(tmp,ios::binary|ios::trunc);if(!f)return;
        uint32_t count=0;
        f.write((char*)digest.data(),digest.size());f.write((char*)&count,4);
        for(auto& input:files) {
            auto found=before.find(input.name);Stamp now{};
            if(found==before.end() || !stamp(input,now) || memcmp(&now,&found->second,sizeof(now)))continue;
            uint32_t len=static_cast<uint32_t>(input.name.size());
            auto offset=f.tellp();
            if(offset<0 || uint64_t(offset)+4+len+sizeof(now)>slotBytes)break;
            f.write((char*)&len,4);f.write(input.name.data(),len);f.write((char*)&now,sizeof(now));++count;
        }
        f.seekp(digest.size());f.write((char*)&count,4);f.close();
        if(!f || !MoveFileExW(tmp.c_str(),cache.c_str(),MOVEFILE_REPLACE_EXISTING))DeleteFileW(tmp.c_str());
    }
};
