from pathlib import Path
exec(Path(__file__).with_name("prefix.py").read_text())
modify('stream.cpp',('#include "stream_api.hpp"','#include "stream_api.hpp"\n#include <cstdio>\n#include <cstdlib>'),
('        file.select(direct);','''        if(auto path=std::getenv("AST_METERS"))if(auto log=std::fopen(path,"a")){
            std::fprintf(log,"%s,%zu,%zu,%llu,%d\\n",std::getenv("AST_CASE"),raw,packed,bytes,int(direct));
            std::fclose(log);
        }
        file.select(direct);'''))
modify('archive.cpp',('#include <future>','#include <future>\n#include <cstdio>\n#include <cstdlib>'),
('    std::atomic<U> estimated{0};','''    struct Sample{U size=0;unsigned probes=0,after=0,score[2]{},same[2]{},hits[2]{};};
    Sample samples[16]{};
    std::atomic<U> estimated{0};'''),
('            if(hits>32)return;', '''            if(i<16){
                auto& rec=samples[i];
                rec.size=n;
                auto j=rec.probes++;
                unsigned b[16]{};
                for(size_t k=0;k<block.size();++k){
                    ++b[block[k]>>4];
                    rec.same[j]+=k>=4 && block[k]==block[k-4];
                }
                for(auto v:b){int d=int(v)-256;rec.score[j]+=unsigned(d*d);}
                rec.hits[j]=unsigned(hits);
                rec.after=estimated.load(std::memory_order_relaxed)==UINT64_MAX;
            }
            if(hits>32)return;'''),
('    w.join();\n    input.complete();','''    w.join();
    if(auto path=std::getenv("AST_METERS"))if(auto f=std::fopen(path,"a")){
        for(size_t i=0;i<16;++i){
            const auto& r=samples[i];
            for(size_t j=0;j<r.probes;++j)
                std::fprintf(f,"%s,probe,%zu,%llu,%zu,%u,%u,%u,%u\\n",std::getenv("AST_CASE"),i,r.size,j,r.score[j],r.same[j],r.hits[j],r.after);
        }
        std::fclose(f);
    }
    input.complete();'''))
