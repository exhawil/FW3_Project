from pathlib import Path
exec(Path(__file__).with_name('resolve.py').read_text())
patch('route-run.hpp','bool history=false;\n    U arm=0;', 'bool history=false;')
patch('schedule.hpp','    U variant()const{return workers.front()->base.api.arm;}', '''    // Only the initial resident plan can borrow the idle codec team.
    bool parallelScout=true;''')
patch('window.hpp','team->parallelFor(count,[&](size_t i){if(parallel)batches[i].plan','if(parallel)team->parallelFor(count,[&](size_t i){batches[i].plan')
patch('window.hpp','                auto mode=team->variant();\n','')
patch('window.hpp','r.dest,mode);','r.dest);')
patch('window.hpp','pool.variant()?&pool:nullptr','pool.parallelScout?&pool:nullptr')
patch('window.hpp','''bool found=false;size_t examined=0;
                    for(auto& j:t.range)if(Scout::structured(j.raw)){
                        if(!found && examined>=std::max<size_t>(3,(t.range.size()+2)/3))j.borrow={};
                        ++examined;
                        if(j.borrow.length)found=true;
                    }''','Scout::commit(t.range);')
patch('borrow.hpp','    static constexpr U cap=frame/509;', '''    // Immutable observed seeds use 17 table bits, 8 tag bits and 5 offset bits.
    // Replace each seed in order with its exact preceding record (or zero)
    // and its own offset. Extension and span selection can then run per job.
    static constexpr U cap=frame/509;
    static_assert(cap<(1u<<14) && cohort<32);
    static void commit(auto jobs){
        // Match the sequential early stop. Without an early hit, discard
        // speculative later spans. An empty cohort cannot export its table.
        bool found=false;size_t examined=0;
        for(auto& j:jobs)if(structured(j.raw)){
            if(!found && examined>=std::max<size_t>(3,(jobs.size()+2)/3))j.borrow={};
            ++examined;
            if(j.borrow.length)found=true;
        }
    }''')
patch('borrow.hpp','void resolve(auto jobs,U* rows){','void resolve(auto jobs,U* rows){\n        need(jobs.size()<=cohort && rows);')
patch('borrow.hpp','auto x=jobs[id].raw;','auto x=jobs[id].raw;\n            need(x.size()<=frame);')
patch('borrow.hpp','U lane,U* row,U mode){','U lane,U* row){\n        need(lane<cohort && x.size()<=frame && row);')
patch('borrow.hpp','auto d=mode==2?4u:mode==3?8u:mode==4?32u:16u;', 'constexpr U d=8;')
patch('borrow.hpp','if(mode!=5)_mm_prefetch','_mm_prefetch')
patch('borrow.hpp','        need(jobs.size()<=cohort);','''        need(jobs.size()<=cohort);
        if constexpr(cached)need(rows && single<jobs.size() && jobs[single].raw.size()<=frame);''')
patch('borrow.hpp','if constexpr(selective){','if constexpr(selective && !cached){')
patch('borrow.hpp','                U i=0,old=0;', '                U i=0,old=0;uint64_t bits;')
patch('borrow.hpp','if(waste>=524288 || compared>=2*x.size())break;', 'if(waste>=524288 || compared>=2*x.size())break;\n                    bits=key(p+i);')
patch('borrow.hpp','                    auto h=key(p+i)*','                    bits=key(p+i);auto h=bits*')
patch('borrow.hpp','                auto bits=key(p+i);\n','')
patch('window.hpp','inline double planMs;\n','')
patch('window.hpp','    auto start=std::chrono::steady_clock::now();\n','')
patch('window.hpp','    planMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();\n','')
main=main.replace('need(arm<=9);api.arm=arm;planMs=0;', 'need(arm<=1);team.parallelScout=arm!=0;').replace('saved,depth,planning','saved,depth').replace('printf(",%u,%.5f\\n",depth,planMs);','printf(",%u\\n",depth);')
assert 'parallelScout=arm!=0' in main and 'planMs' not in main
(dst/'selected.cpp').write_text(main)
