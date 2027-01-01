from pathlib import Path
import runpy
lab=Path(__file__).resolve().parent
base=runpy.run_path(str(lab.parent/'desktop-r255'/'match.py'))
modify=base['modify']
out=base['out']
modify('archive.cpp',
('#include <future>','#include <future>\n#include <cstdio>\n#include <cstdlib>'),
('    std::atomic<U> estimated{0};','''    std::atomic<U> estimated{0};
    const auto arm=std::atoi(std::getenv("AST_TRIAL"));
    const auto startTime=std::chrono::steady_clock::now();
    auto now=[&](){return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-startTime).count();};
    struct alignas(64) EntryTimer{
        long long open=0,opened=0,probe=0,end=0,demand=0,taken=0;
        int pages=0;
    };
    EntryTimer times[16]{};'''),
('        if(!direct || n<(64ull<<20)', '        if(arm!=258 || i>=16 || !direct || n<(64ull<<20)'),
('        std::array<Byte,4096> block;', '''        auto& sample=times[i];
        sample.probe=now();
        struct End{EntryTimer& s;decltype(now)& t;~End(){s.end=t();}} guard{sample,now};
        std::array<Byte,4096> block;'''),
('            f.read(at&~U(4095),block);','            f.read(at&~U(4095),block);++sample.pages;'),
('        return std::make_unique<io::File>(source(i).get(),','''        if(i<16)times[i].open=now();
        auto fp=std::make_unique<io::File>(source(i).get(),'''),
('            io::File::Mode::parallel_read:io::File::Mode::read);','''            io::File::Mode::parallel_read:io::File::Mode::read);
        if(i<16)times[i].opened=now();
        return fp;'''),
('        if(count<8){','        if(count<8){\n            if(arm==254)return;'),
('    auto take=[&](size_t id){','''    auto take=[&](size_t id){
        if(id<16)times[id].demand=now();
        struct Finish{EntryTimer* s;decltype(now)& t;~Finish(){if(s)s->taken=t();}} scope{id<16?&times[id]:nullptr,now};'''),
('    w.join();\n    input.complete();','''    w.join();
    if(auto path=std::getenv("AST_METERS"))if(auto f=std::fopen(path,"a")){
        for(size_t i=0;i<16;++i){
            auto& x=times[i];
            if(x.taken)std::fprintf(f,"%s,%zu,%llu,%lld,%lld,%lld,%lld,%lld,%lld,%d\\n",std::getenv("AST_CASE"),i,tree.entries[i].size,x.open,x.opened,x.probe,x.end,x.demand,x.taken,x.pages);
        }
        std::fclose(f);
    }
    input.complete();'''))
modify('stream.cpp',('const bool direct=packed>=raw-raw/4 || bytes>=2*raw;', 'const bool direct=packed>=raw-raw/4;'))
