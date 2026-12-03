#pragma once
#include "recovery.h"
#include "solid_groups.h"
static void compress_with_seven(const vector<fs::path>& original,fs::path dest,uint64_t limit,unsigned threads) {
    dest=fs::absolute(dest);
    auto parent=fs::weakly_canonical(dest.parent_path());
    vector<fs::path> inputs;
    map<wstring,size_t> roots;
    unique_ptr<libdeflate_compressor,decltype(&libdeflate_free_compressor)> probe(libdeflate_alloc_compressor(1),libdeflate_free_compressor);
    bool storeAll=limit && bool(probe);
    auto check=[&](const fs::path& p) {
        if(cancelled())fail("Cancelled");
        DWORD attr=GetFileAttributesW(p.c_str());
        if(attr==INVALID_FILE_ATTRIBUTES || (attr&FILE_ATTRIBUTE_REPARSE_POINT))
            throw PathError("Invalid input",L"입력 항목을 읽을 수 없거나 링크입니다.",p);
        if(attr&FILE_ATTRIBUTE_DIRECTORY)return true;
        if(storeAll && compressionLevel) {
            uint64_t size=fs::file_size(p);
            if(size && size<probeMinimum)storeAll=false;
            else if(size) {
                Handle f;
                f.h=CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
                if(f.h==INVALID_HANDLE_VALUE)fail("Cannot read input");
                storeAll=prefer_store_file(f.h,size,probe.get());
            }
        }
        return false;
    };
    for(const auto& item:original) {
        auto p=fs::absolute(item).lexically_normal();
        if(check(p)) {
            auto source=lower(fs::weakly_canonical(p).wstring());
            auto folder=lower(parent.wstring());
            if(folder==source || folder.rfind(source+L"\\",0)==0)fail("Output cannot be inside input");
            for(auto& entry:fs::recursive_directory_iterator(p))check(entry.path());
        }
        auto [it,added]=roots.emplace(lower(p.filename().wstring()),inputs.size());
        if(added)inputs.push_back(p);
        else if(choose_overwrite(p.wstring()))inputs[it->second]=p;
    }
    const auto originalStem=dest.stem().wstring(),ext=lower(dest.extension().wstring());
    if(ext!=L".zip" && ext!=L".7z")fail("Choose ZIP or 7z output");
    // Reserve a set name and publish the first volume last.
    fs::path staging;
    for(unsigned suffix=0;;++suffix) {
        dest=parent/(originalStem+(suffix?L"_"+to_wstring(suffix):wstring())+ext);
        staging=dest;staging+=L".fw3parts";
        if(!CreateDirectoryW(staging.c_str(),nullptr)) {
            if(GetLastError()==ERROR_ALREADY_EXISTS)continue;
            throw PathError("Cannot create staging folder",L"압축 파일을 저장할 수 없습니다.",parent,GetLastError());
        }
        bool occupied=recovery && fs::exists(rescue::sidecar(dest));
        try {
            for(const auto& entry:fs::directory_iterator(parent)) {
                auto n=volumes::parse(entry.path());
                if((n.numbered || n.classic || entry.path()==dest) && lower(n.base.wstring())==lower(dest.wstring())) {occupied=true;break;}
            }
        }catch(...){RemoveDirectoryW(staging.c_str());throw;}
        if(!occupied)break;
        RemoveDirectoryW(staging.c_str());
    }
    struct Cleanup {fs::path directory;~Cleanup(){error_code ec;fs::remove_all(directory,ec);}} cleanup{staging};
    auto staged=staging/dest.filename();
    using advanced::WriteItem;
    map<pair<fs::path,unsigned>,vector<WriteItem>> groups;
    const bool seven=ext==L".7z",grouped=seven && limit && !storeAll && compressionLevel;
    for(const auto& root:inputs) {
        auto collect=[&](const fs::path& source) {
            if(cancelled())fail("Cancelled");
            WriteItem item{source,source.lexically_relative(root.parent_path()).wstring()};
            if(!GetFileAttributesExW(source.c_str(),GetFileExInfoStandard,&item.info) ||
               (item.info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))fail("Cannot read archive input");
            pair<fs::path,unsigned> key;
            if(grouped)key={root.parent_path(),item.directory()?0:solid_bucket(source)};
            groups[key].push_back(move(item));
        };
        collect(root);
        if(fs::is_directory(root))for(const auto& entry:fs::recursive_directory_iterator(root))collect(entry.path());
    }
    advanced::Module module;
    fs::path previous;
    unsigned pass=0;
    for(auto& group:groups) {
        const bool last=++pass==groups.size();
        fs::path target=staged;
        if(!last) {
            auto work=staging/to_wstring(pass);
            fs::create_directory(work);
            target=work/dest.filename();
        }
        unique_ptr<advanced::Reader> prior;
        if(!previous.empty())prior=make_unique<advanced::Reader>(volumes::part({previous,true,false,3},1));
        advanced::write_batch(module,seven,group.second,target,limit,storeAll?0:compressionLevel,threads,prior.get());
        if(prior) {
            auto oldParts=prior->parts.paths;
            prior.reset();
            for(const auto& path:oldParts)fs::remove(path);
            fs::remove(previous.parent_path());
        }
        previous=target;
    }
    if(!limit) {
        if(cancelled())fail("Cancelled");
        if(!MoveFileW(staged.c_str(),dest.c_str()))
            throw PathError("Cannot publish 7z archive",L"압축 파일을 저장할 수 없습니다.",dest,GetLastError());
        results.emplace_back(dest,false);
        wcout<<L"Created: "<<dest.wstring()<<L"\n";
        return;
    }
    volumes::Name tempName{staged,true,false,3},finalName{dest,true,false,3};
    vector<pair<fs::path,fs::path>> moves;
    for(unsigned i=1;;++i) {
        auto p=volumes::part(tempName,i);
        if(!fs::exists(p))break;
        moves.emplace_back(p,volumes::part(finalName,i));
    }
    if(moves.empty())fail("No archive volumes produced");
    const auto volumeCount=moves.size();
    if(recovery) {
        rescue::create(rescue::sidecar(staged),moves);
        moves.emplace_back(rescue::sidecar(staged),rescue::sidecar(dest));
    }
    size_t published=0;
    try {
        for(auto it=moves.rbegin();it!=moves.rend();++it) {
            if(cancelled())fail("Cancelled");
            if(!MoveFileW(it->first.c_str(),it->second.c_str()))throw PathError("Cannot publish volume",L"분할 파일을 저장할 수 없습니다.",it->second,GetLastError());
            ++published;
        }
    }catch(...) {
        for(size_t i=0;i<published;++i)DeleteFileW(moves[moves.size()-1-i].second.c_str());
        throw;
    }
    results.emplace_back(moves.front().second,false);
    wcout<<L"Created: "<<moves.front().second.wstring()<<L" ("<<volumeCount<<L" volumes)\n";
}
