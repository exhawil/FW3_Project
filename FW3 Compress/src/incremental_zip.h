#pragma once
#include "usn_cache.h"

struct ZipDirectory {string name;uint64_t modified;};
struct PreviousZipMatch {vector<int> members;bool unchanged=false;};

// Compare decompressed bytes to a read-locked input. This also verifies the old
// payload before copying it, including for ZIPs produced by another application.
static PreviousZipMatch compare_previous_zip(const Mapping& map,ZipReader& reader,
    const vector<parallel_zip::Input>& files,const vector<ZipDirectory>& directories,unsigned threads,const UsnCache& journal) {
    std::map<string,int> byName;
    unsigned count=mz_zip_reader_get_num_files(&reader);
    if(count>1000000)fail("Too many ZIP entries");
    std::map<string,uint64_t> unmatchedDirectories;
    const bool sameCount=count==files.size()+directories.size();
    if(sameCount)for(const auto& directory:directories)unmatchedDirectories.emplace(directory.name,directory.modified);
    for(unsigned i=0;i<count;++i) {
        if(cancelled())fail("Cancelled");
        mz_zip_archive_file_stat info{};
        if(!mz_zip_reader_file_stat(&reader,i,&info))fail("Invalid incremental base");
        if(info.m_is_encrypted)fail("Encrypted ZIP cannot be an incremental base");
        if(info.m_is_directory) {
            if(sameCount && !info.m_uncomp_size &&
                !((info.m_version_made_by>>8)==3 && ((info.m_external_attr>>16)&0170000)==0120000)) {
                auto found=unmatchedDirectories.find(zip_filename(reader,i));
                if(found!=unmatchedDirectories.end() && found->second==zip_modified(map,reader,info))unmatchedDirectories.erase(found);
            }
            continue;
        }
        auto [it,inserted]=byName.emplace(zip_filename(reader,i),static_cast<int>(i));
        if(!inserted)it->second=-1; // Ambiguous old names are rebuilt from disk.

    }
    vector<int> matches(files.size(),-1);
    struct Job {size_t input;unsigned member;};
    vector<Job> jobs;
    size_t journalMatches=0;
    for(size_t i=0;i<files.size();++i) {
        const auto& input=files[i];
        auto found=byName.find(input.name);
        if(found==byName.end())continue;
        int idx=found->second;
        mz_zip_archive_file_stat info{};
        if(idx<0 || !mz_zip_reader_file_stat(&reader,idx,&info))continue;
        if(info.m_uncomp_size==input.size && zip_modified(map,reader,info)==input.modified &&
           ((info.m_bit_flag&0x800) || all_of(input.name.begin(),input.name.end(),[](unsigned char c){return c<128;})) &&
           !info.m_is_encrypted && !info.m_is_directory && (info.m_method==0 || info.m_method==8) &&
           !((info.m_version_made_by>>8)==3 && ((info.m_external_attr>>16)&0170000)==0120000)) {
            if(journal.unchanged(input.name)){matches[i]=idx;++journalMatches;continue;}
            jobs.push_back({i,static_cast<unsigned>(idx)});
        }
    }
    atomic<size_t> next{0};exception_ptr error;mutex errorLock;
    auto sameContents=[&](mz_zip_archive& local,unsigned idx,const parallel_zip::Input& input) {
        Handle current;parallel_zip::open_input(input,current);
        FileComparison cmp{current.h};
        mz_zip_archive_file_stat info{};
        if(!mz_zip_reader_file_stat(&local,idx,&info))return false;
        const uint64_t header=info.m_local_header_ofs;
        if(header>map.size || map.size-header<30 || u32(map.data+header)!=0x04034b50)return false;
        const auto* h=map.data+header;
        if(u16(h+26)!=input.name.size() || input.name.size()>map.size-header-30 ||
           memcmp(h+30,input.name.data(),input.name.size()) || u16(h+8)!=info.m_method || u16(h+6)!=info.m_bit_flag)return false;
        if(input.size && input.size<=(8u<<20)) {
            const uint64_t offset=header+30+u16(map.data+header+26)+u16(map.data+header+28);
            if(offset>map.size || info.m_comp_size>map.size-offset)return false;
            const unsigned char* data=map.data+offset;
            vector<unsigned char> plain;
            if(info.m_method==8) {
                unique_ptr<libdeflate_decompressor,decltype(&libdeflate_free_decompressor)> dec(libdeflate_alloc_decompressor(),libdeflate_free_decompressor);
                if(!dec)fail("Cannot allocate incremental decoder");
                plain.resize(static_cast<size_t>(input.size));
                size_t actual=0;
                if(libdeflate_deflate_decompress(dec.get(),data,static_cast<size_t>(info.m_comp_size),plain.data(),
                    plain.size(),&actual)!=LIBDEFLATE_SUCCESS || actual!=plain.size())return false;
                data=plain.data();
            }else if(info.m_comp_size!=input.size)return false;
            return FileComparison::compare(&cmp,0,data,static_cast<size_t>(input.size))==input.size &&
                   libdeflate_crc32(0,data,static_cast<size_t>(input.size))==info.m_crc32;
        }
        return mz_zip_reader_extract_to_callback(&local,idx,FileComparison::compare,&cmp,0) && cmp.pos==input.size;
    };
    auto verify=[&]{
        try {
            ZipReader local(map,0);
            for(size_t j;(j=next.fetch_add(1))<jobs.size();) {
                if(cancelled())fail("Cancelled");
                const auto& job=jobs[j];
                if(sameContents(local,job.member,files[job.input]))matches[job.input]=job.member;
            }
        }catch(...){lock_guard<mutex> guard(errorLock);error=current_exception();}
    };
    const uint64_t directoryBytes=map.size-reader.m_central_directory_file_ofs;
    const unsigned lanes=static_cast<unsigned>(min<uint64_t>(8,max<uint64_t>(1,(64ull<<20)/max<uint64_t>(1,directoryBytes))));
    run_file_workers(min(threads,lanes),jobs.size(),verify);
    if(error)rethrow_exception(error);
    if(cancelled())fail("Cancelled");
    const auto reused=count_if(matches.begin(),matches.end(),[](int member){return member>=0;});
    if(journalMatches)wcout<<L"Journal-verified entries: "<<journalMatches<<L"\n";
    wcout<<L"Reused ZIP entries: "<<reused<<L"\n";
    return {move(matches),sameCount && unmatchedDirectories.empty() && static_cast<size_t>(reused)==files.size()};
}

static void reuse_previous_zip(ZipReader& reader,mz_zip_archive& output,vector<parallel_zip::Input>& files,const vector<int>& matches) {
    vector<parallel_zip::Input> changed;
    for(size_t i=0;i<files.size();++i) {
        if(cancelled())fail("Cancelled");
        if(matches[i]<0)changed.push_back(move(files[i]));
        else {
            if(!mz_zip_writer_add_from_zip_reader(&output,&reader,matches[i]))fail("Cannot copy previous ZIP member");
            advance(files[i].size);
        }
    }
    files=move(changed);
}


// Keep the previous standalone archive under a free sibling name before the
// atomic update. A hard link avoids copying it on filesystems supporting links.
static DWORD CALLBACK backup_progress(LARGE_INTEGER,LARGE_INTEGER,LARGE_INTEGER,LARGE_INTEGER,
    DWORD,DWORD,HANDLE,HANDLE,LPVOID) {
    return cancelled()?PROGRESS_CANCEL:PROGRESS_CONTINUE;
}

static void backup_previous_zip(const fs::path& dest) {
    for(unsigned suffix=1;;++suffix) {
        if(cancelled())fail("Cancelled");
        auto backup=dest.parent_path()/(dest.stem().wstring()+L"_"+to_wstring(suffix)+dest.extension().wstring());
        if(CreateHardLinkW(backup.c_str(),dest.c_str(),nullptr))return;
        const auto linkError=GetLastError();
        if(linkError==ERROR_ALREADY_EXISTS || linkError==ERROR_FILE_EXISTS)continue;
        if(out_of_disk_space(linkError))
            throw PathError("Cannot preserve previous ZIP",L"기존 ZIP을 보관할 수 없습니다.",backup,linkError);
        if(CopyFileExW(dest.c_str(),backup.c_str(),progress?backup_progress:nullptr,nullptr,nullptr,COPY_FILE_FAIL_IF_EXISTS))return;
        const auto code=GetLastError();
        if(cancelled())fail("Cancelled");
        if(code!=ERROR_FILE_EXISTS && code!=ERROR_ALREADY_EXISTS)
            throw PathError("Cannot preserve previous ZIP",L"기존 ZIP을 보관할 수 없습니다.",backup,code);
    }
}
