#pragma once
#include "recovery.h"
#include "solid_groups.h"
static void compress_with_seven(const vector<fs::path>& original,fs::path dest,uint64_t limit,unsigned threads,bool excludeCommon) {
    dest=fs::absolute(dest);
    auto parent=fs::weakly_canonical(dest.parent_path());
    vector<fs::path> inputs;
    map<wstring,size_t,volumes::PathLess> roots;
    unique_ptr<libdeflate_compressor,decltype(&libdeflate_free_compressor)> probe(libdeflate_alloc_compressor(1),libdeflate_free_compressor);
    bool storeAll=limit && bool(probe);
    for(const auto& item:original) {
        auto p=normalize_compression_input(item);
        if(p.filename().empty())fail("Invalid input name");
        if(fs::is_directory(p) && output_inside_input(p,parent))fail("Output cannot be inside input");
        auto [it,added]=roots.emplace(p.filename().wstring(),inputs.size());
        if(added)inputs.push_back(p);
        else if(choose_overwrite(p.wstring()))inputs[it->second]=p;
    }
    const auto originalStem=dest.stem().wstring(),ext=lower(dest.extension().wstring());
    if(ext!=L".zip" && ext!=L".7z")fail("Choose ZIP or 7z output");
    vector<CompressionInput> collected;
    CommonInputs common;
    for(const auto& root:inputs)collect_compression_inputs(root,root.filename(),collected,common,excludeCommon);
    filter_compression_inputs(collected,common,excludeCommon);
    using advanced::WriteItem;
    for(const auto& entry:collected) {
        if(!storeAll || !compressionLevel)break;
        const auto size=WriteItem{{},{},entry.info}.size();
        if(!size)continue;
        if(size<probeMinimum){storeAll=false;break;}
        Handle f;
        parallel_zip::open_input({entry.source,{},size,file_ticks(entry.info.ftLastWriteTime)},f);
        storeAll=prefer_store_file(f.h,size,probe.get());
    }
    // Reserve a set name and publish the first volume last.
    fs::path staging;
    for(unsigned suffix=0;;++suffix) {
        dest=parent/(originalStem+(suffix?L"_"+to_wstring(suffix):wstring())+ext);
        staging=dest;staging+=L".fw3parts";
        if(!CreateDirectoryW(staging.c_str(),nullptr)) {
            const auto code=GetLastError();
            if(code==ERROR_ALREADY_EXISTS)continue;
            throw PathError("Cannot create staging folder",L"압축 파일을 저장할 수 없습니다.",parent,code);
        }
        try{interruptedWork.track(InterruptedWork::Kind::directory,staging);}
        catch(...){RemoveDirectoryW(staging.c_str());throw;}
        bool occupied=recovery && fs::exists(rescue::sidecar(dest));
        for(const auto& entry:fs::directory_iterator(parent)) {
            auto n=volumes::parse(entry.path());
            if((n.numbered || n.classic || entry.path()==dest) && lower(n.base.wstring())==lower(dest.wstring())) {occupied=true;break;}
        }
        if(!occupied)break;
    }
    auto staged=staging/dest.filename();
    map<pair<fs::path,unsigned>,vector<WriteItem>> groups;
    const bool seven=ext==L".7z",grouped=seven && limit && !storeAll && compressionLevel;
    uint64_t total=0;
    for(auto& entry:collected) {
        if(cancelled())fail("Cancelled");
        pair<fs::path,unsigned> key;
        WriteItem item{move(entry.source),entry.relative.wstring(),entry.info};
        if(grouped) {
            auto base=item.source;
            for(auto it=entry.relative.begin();it!=entry.relative.end();++it)base=base.parent_path();
            key={move(base),item.directory()?0:solid_bucket(item.source)};
        }
        if(UINT64_MAX-total<item.size())fail("Input size overflow");
        total+=item.size();
        groups[key].push_back(move(item));
    }
    collected.clear();
    set_total(total);
    set_phase(OperationPhase::processing);
    advanced::Module module;
    fs::path previous;
    unsigned pass=0;
    for(auto& group:groups) {
        const bool last=++pass==groups.size();
        fs::path target=staged;
        if(!last) {
            auto work=staging/to_wstring(pass);
            if(!CreateDirectoryW(work.c_str(),nullptr))
                throw PathError("Cannot create staging folder",L"압축 파일을 저장할 수 없습니다.",work,GetLastError());
            try{interruptedWork.track(InterruptedWork::Kind::directory,work);}
            catch(...){RemoveDirectoryW(work.c_str());throw;}
            target=work/dest.filename();
        }
        unique_ptr<advanced::Reader> prior;
        if(!previous.empty())prior=make_unique<advanced::Reader>(volumes::part({previous,true,false,3},1));
        advanced::write_batch(module,seven,group.second,target,dest,limit,storeAll?0:compressionLevel,threads,prior.get());
        if(prior) {
            auto oldParts=prior->parts.paths;
            prior.reset();
            for(const auto& path:oldParts)interruptedWork.remove_staged(path);
        }
        previous=target;
    }
    set_phase(OperationPhase::finalizing);
    if(!limit) {
        if(cancelled())fail("Cancelled");
        interruptedWork.publish(staged,dest);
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
    interruptedWork.record_first(moves.front().first);
    for(auto it=moves.rbegin();it!=moves.rend();++it) {
        if(cancelled())fail("Cancelled");
        const bool first=it->first==moves.front().first;
        interruptedWork.publish(it->first,it->second,
            first?InterruptedWork::Kind::firstVolume:InterruptedWork::Kind::published);
    }
    results.emplace_back(moves.front().second,false);
    wcout<<L"Created: "<<moves.front().second.wstring()<<L" ("<<volumeCount<<L" volumes)\n";
}
