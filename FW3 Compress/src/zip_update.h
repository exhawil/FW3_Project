#pragma once
#include "zip_revision.h"

struct ZipChange {
    fs::path source, within;
};

static fs::path zip_member(wstring name) {
    return checked_archive_path(move(name));
}

template<class WriteMembers>
static void replace_zip(const fs::path& requested,WriteMembers write,wstring_view revision) {
    const auto path=fs::absolute(requested);
    if(lower(path.extension().wstring())!=L".zip" || advanced::needed(path))
        fail("This command requires an ordinary ZIP");
    Handle lock;
    auto lockName=path;lockName+=L".fw3update";
    lock.h=CreateFileW(lockName.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    if(lock.h==INVALID_HANDLE_VALUE)fail("Cannot reserve ZIP for update");
    const auto [state,stamp]=preview_destination(path);
    if(state!=PreviewState::replaced)fail("Cannot update the source ZIP");
    Handle output;
    TemporaryOutput temporary(path,&output);
    {
        Mapping original(path);
        if(!revision.empty() && zip_revision(original.file.h)!=revision)
            throw PathError("ZIP changed after it was opened",L"압축 파일이 바뀌었습니다. 다시 연 뒤 변경을 저장해 주세요.",path);
        ZipReader source(original,0);
        ZipOutput writer{output.h,path};
        mz_zip_archive zip{};
        zip.m_pWrite=ZipOutput::write;
        zip.m_pIO_opaque=&writer;
        if(!mz_zip_writer_init_v2(&zip,0,MZ_ZIP_FLAG_WRITE_ZIP64))fail("Cannot create replacement ZIP");
        struct End {mz_zip_archive& zip;~End(){mz_zip_writer_end(&zip);}} end{zip};
        write(path,original,source,zip,writer);
        set_phase(OperationPhase::finalizing);
        if(!mz_zip_writer_finalize_archive(&zip) || !writer.flush())fail("Cannot finalize replacement ZIP");
    }
    if(cancelled())fail("Cancelled");
    const auto [current,observed]=preview_destination(path);
    if(current!=PreviewState::replaced || observed!=stamp)fail("ZIP changed during update");
    temporary.commit(path,true);
    cout<<"Updated: "<<utf8(path.wstring())<<"\n";
}

struct ExistingMember {fs::path path; unsigned member; bool directory;};

static map<wstring,ExistingMember,volumes::PathLess> editable_members(const Mapping& original,ZipReader& zip) {
    map<wstring,ExistingMember,volumes::PathLess> members;
    const auto count=mz_zip_reader_get_num_files(&zip);
    if(count>1000000)fail("Too many ZIP entries");
    for(unsigned i=0;i<count;++i) {
        if(cancelled())fail("Cancelled");
        mz_zip_archive_file_stat info{};
        if(!mz_zip_reader_file_stat(&zip,i,&info))fail("Cannot read ZIP entry");
        if(info.m_is_encrypted)fail("This command requires an unencrypted ZIP");
        if((info.m_version_made_by>>8)==3 && ((info.m_external_attr>>16)&0170000)==0120000)fail("ZIP links are unsupported");
        auto path=zip_member(decode_zip_filename(original,zip,info));
        auto key=path.generic_wstring();
        if(!members.emplace(move(key),ExistingMember{move(path),i,info.m_is_directory!=0}).second)
            fail("Duplicate ZIP path");
    }
    return members;
}

static void update_zip(const fs::path& path,const vector<ZipChange>& additions,const vector<fs::path>& removals,
                       unsigned threads,wstring_view revision) {
    if(additions.empty() && removals.empty())fail("No ZIP changes requested");
    replace_zip(path,[&](const fs::path& absolute,const Mapping& original,ZipReader& source,mz_zip_archive& zip,ZipOutput& writer) {
        auto members=editable_members(original,source);
        for(const auto& removal:removals) {
            const auto name=removal.generic_wstring();
            const auto descendants=name+L'/';
            const auto exact=members.find(name);
            const auto firstChild=members.lower_bound(descendants);
            const bool present=exact!=members.end() || (firstChild!=members.end() && volumes::path_starts_with(firstChild->first,descendants));
            if(!present)fail("Cannot remove an unknown ZIP member");
        }
        for(const auto& removal:removals) {
            const auto name=removal.generic_wstring();
            const auto descendants=name+L'/';
            members.erase(name);
            for(auto it=members.lower_bound(descendants);it!=members.end() && volumes::path_starts_with(it->first,descendants);)
                it=members.erase(it);
        }
        vector<CompressionInput> collected;
        CommonInputs unused;
        for(const auto& add:additions) {
            const auto input=normalize_compression_input(add.source);
            const auto filename=input.filename();
            if(filename.empty())fail("Cannot add a volume root to ZIP");
            collect_compression_inputs(input,add.within/filename,collected,unused,false,false);
        }
        vector<parallel_zip::Input> files;
        vector<ZipDirectory> directories;
        map<wstring,bool,volumes::PathLess> names;
        PathNames newlyAdded;
        uint64_t total=0;
        for(auto& item:collected) {
            auto member=zip_member(item.relative.generic_wstring());
            auto key=member.generic_wstring();
            if(!newlyAdded.insert(key).second)fail("Multiple inputs have the same ZIP path");
            const bool directory=(item.info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
            const auto old=members.find(key);
            if(old!=members.end()) {
                if(old->second.directory!=directory)fail("ZIP file and directory conflict");
                members.erase(old);
            }
            names.emplace(key,directory);
            auto name=utf8(member.generic_wstring());
            const auto modified=file_ticks(item.info.ftLastWriteTime);
            if(directory)directories.push_back({name+'/',modified});
            else {
                if(fs::equivalent(item.source,absolute))fail("Cannot add the ZIP to itself");
                const auto size=(uint64_t(item.info.nFileSizeHigh)<<32)|item.info.nFileSizeLow;
                if(UINT64_MAX-total<size)fail("Input size overflow");
                total+=size;
                files.push_back({move(item.source),move(name),size,modified});
            }
        }
        for(const auto& [name,item]:members)names.emplace(name,item.directory);
        for(const auto& [name,directory]:names) {
            for(size_t slash=name.rfind(L'/');slash!=wstring::npos && slash;slash=name.rfind(L'/',slash-1)) {
                const auto ancestor=names.find(name.substr(0,slash));
                if(ancestor!=names.end() && !ancestor->second)fail("ZIP file and directory conflict");
            }
        }
        set_total(total);
        set_phase(OperationPhase::processing);
        vector<unsigned> retained;
        for(const auto& [name,item]:members)retained.push_back(item.member);
        sort(retained.begin(),retained.end());
        for(auto member:retained) {
            if(cancelled())fail("Cancelled");
            if(!mz_zip_writer_add_from_zip_reader(&zip,&source,member))fail("Cannot copy unchanged ZIP member");
        }
        write_zip_directories(zip,directories);
        write_zip_files(files,zip,writer,threads);
    },revision);
}
