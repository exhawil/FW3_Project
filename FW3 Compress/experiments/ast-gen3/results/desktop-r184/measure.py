from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab.parent/'desktop-r157/candidate.py'),str(out)],check=True)
def change(name,*edits):
    p=out/name
    s=p.read_text()
    for old,new in edits:
        assert s.count(old)==1,old
        s=s.replace(old,new)
    p.write_text(s)
change('archive.cpp',
 ('#include <future>', '''#include <future>
#include <chrono>
#include <cstdio>
#include <cstdlib>'''),
 ('io::dispatch(parts.size(),workers,1,32,','io::dispatch(parts.size(),workers,1,64,'),
 ('    Tree tree(rows);\n    io::DirectoryPlan{tree.entries};','''    const char* arm=std::getenv("AST_TRIAL");
    int mode=arm?std::atoi(arm):184;
    auto now=[](){return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();};
    const auto start=now();
    std::atomic<long long> openNs{},readNs{},smallNs{},bigNs{};
    std::atomic<unsigned> live{},peak{},opened{};
    long long gatherNs=0,joinNs=0,finalNs=0,queueNs=0;
    auto acquire=[&](size_t i){
        auto t=now();
        auto busy=++live,top=peak.load();
        while(top<busy && !peak.compare_exchange_weak(top,busy)){}
        auto f=std::make_unique<io::File>(source(i).get(),io::File::Mode::read);
        --live;++opened;
        auto ns=now()-t;
        openNs+=ns;
        if(rows[i].size<=131072)smallNs+=ns;else bigNs+=ns;
        return f;
    };
    Tree tree(rows);
    io::DirectoryPlan{tree.entries};'''),
 ('    auto gather=[&](Buffer data){','''    U pos=0,trigger=0,consumed=0;
    struct Slot {size_t id;std::unique_ptr<io::File> f;};
    std::vector<Slot> slots;
    std::future<void> opening;
    if(mode>=186 && workers>=4 && tree.total>=(128ull<<20)){
        for(size_t i=0;i<tree.entries.size() && slots.size()<1024;++i){
            auto& item=tree.entries[i];
            if(item.directory)continue;
            if(pos>=(64u<<20) && item.size<=131072){
                if(slots.empty())trigger=pos;
                slots.push_back({i,{}});
            }
            pos+=item.size;
        }
        if(slots.size()<64)slots.clear();
        if(!slots.empty()){
            opening=std::async(std::launch::async,[&]{
                auto t=now();
                io::dispatch(slots.size(),mode==186?workers:48u,1,48,[&]{
                    return [&](size_t i){slots[i].f=acquire(slots[i].id);};
                });
                queueNs=now()-t;
            });
        }
    }
    const auto ready=now();
    auto gather=[&](Buffer data){
        auto entry=now();
        consumed+=data.size();
        if(opening.valid() && consumed>=trigger){
            opening.get();joinNs=now()-entry;
        }
        const bool queued=!slots.empty() && !opening.valid();'''),
 ('''        input.batch(data.size(),workers,[&](Slice s){
            auto file=s.offset?std::move(previous):std::make_unique<io::File>(source(s.id).get(),io::File::Mode::read);
            require(file && file->size()==tree.entries[s.id].size);
            if(s.length)file->read(s.offset,data.subspan(s.start,s.length));''','''        input.batch(data.size(),mode==185?48u:workers,[&](Slice s){
            std::unique_ptr<io::File> file;
            if(s.offset)file=std::move(previous);
            else{
                if(queued && s.id>=slots.front().id && s.id<=slots.back().id){
                    auto it=std::lower_bound(slots.begin(),slots.end(),s.id,[](const Slot& slot,size_t i){return slot.id<i;});
                    if(it!=slots.end() && it->id==s.id)file=std::move(it->f);
                }
                if(!file)file=acquire(s.id);
            }
            auto r=now();
            require(file && file->size()==tree.entries[s.id].size);
            if(s.length)file->read(s.offset,data.subspan(s.start,s.length));
            readNs+=now()-r;'''),
 ('        progress(data.size());','''        progress(data.size());
        finalNs=now()-entry;gatherNs+=finalNs;'''),
 ('    input.complete();','''    if(opening.valid())opening.get();
    input.complete();'''),
 ('    out.close();\n}', '''    out.close();
    auto f=std::fopen("times.csv","wb");require(f!=nullptr);
    std::fprintf(f,"%d,%u,%u,%zu,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f",mode,opened.load(),peak.load(),slots.size(),
        (ready-start)/1e6,smallNs.load()/1e6,bigNs.load()/1e6,readNs.load()/1e6,
        gatherNs/1e6,finalNs/1e6,queueNs/1e6,joinNs/1e6,(now()-start)/1e6);
    std::fclose(f);
}'''))
change('stream/stream.hpp',
 ('inline Counts pack(auto& src,auto& dst,auto& pool){','''inline Counts pack(auto& src,auto& dst,auto& pool){
    auto tick=[](){return std::chrono::steady_clock::now();};
    auto ms=[&](auto start){return std::chrono::duration<double,std::milli>(tick()-start).count();};
    double encodeMs=0,waitMs=0,writeMs=0;'''),
 ('        if(immediate)pool.run','        auto before=tick();\n        if(immediate)pool.run'),
 ('        if(phase!=SIZE_MAX){\n            std::array<size_t,slots> shifts;', '        encodeMs+=ms(before);\n        if(phase!=SIZE_MAX){\n            std::array<size_t,slots> shifts;'),
 ('        if(pending.valid())pending.get();\n        dst.write','        before=tick();\n        if(pending.valid())pending.get();\n        writeMs+=ms(before);\n        dst.write'),
 ('            next.get();','            before=tick();next.get();waitMs+=ms(before);'),
 ('    emit(dst,~tag);','''    emit(dst,~tag);
    auto file=std::fopen("engine.csv","wb");need(file!=nullptr);
    std::fprintf(file,"%.4f,%.4f,%.4f",encodeMs,waitMs,writeMs);
    std::fclose(file);'''))
change('stream.cpp',('#include "stream_api.hpp"','#include <chrono>\n#include <cstdio>\n#include "stream_api.hpp"'))
