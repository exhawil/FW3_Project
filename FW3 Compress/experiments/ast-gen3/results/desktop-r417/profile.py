from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
patch('schedule.hpp','struct Job {','''inline long long tick(){LARGE_INTEGER v;QueryPerformanceCounter(&v);return v.QuadPart;}
struct Job {''')
patch('schedule.hpp','    const B* landed=nullptr;','''    const B* landed=nullptr;
    long long begin=0,done=0,search=0;
    size_t worker=0,ordinal=0,local=0,best=0;
    U estimate=0;''')
patch('schedule.hpp','if(mode!=Reference)j.plan=probe(j.raw);','''j.begin=tick();j.worker=id;j.ordinal=k;j.local=j.borrow.length;j.estimate=j.plan.weight;
                if(mode!=Reference)j.plan=probe(j.raw);''')
patch('schedule.hpp','auto b=j.prefix->match(j.raw);','''auto start=tick();
                    auto b=j.prefix->match(j.raw);
                    j.search=tick()-start;
                    j.best=b.length;''')
patch('schedule.hpp','            }else{\n                need(j.wire().size()>=header);','''                j.done=tick();
            }else{
                need(j.wire().size()>=header);''')
patch('window.hpp','inline Counts windowPack','''inline int roundId,tagId;
inline std::string logRows;
inline Counts windowPack''')
patch('window.hpp','    while(now->count){','''    U seq=0;
    while(now->count){''')
patch('window.hpp','        pool.run(jobs,Prepared','''        auto start=tick();
        pool.run(jobs,Prepared''')
patch('window.hpp','        size_t index=0;', '''        auto end=tick();
        size_t index=0;''')
patch('window.hpp','        pool.publish(targets);','''        auto before=tick();
        pool.publish(targets);
        auto after=tick();
        LARGE_INTEGER freq;QueryPerformanceFrequency(&freq);
        for(size_t idx=0;idx<jobs.size();++idx){
            auto& j=jobs[idx];char s[384];
            int n=std::snprintf(s,sizeof(s),"%d,%d,%u,%zu,%zu,%zu,%zu,%u,%zu,%zu,%zu,%zu,%d,%lld,%lld,%lld,%lld,%lld,%lld,%lld\\n",
                roundId,tagId,seq,idx,j.ordinal,j.worker,j.raw.size(),j.estimate,j.local,j.best,size_t(j.borrow.length),j.length,int(j.wire()[11]),
                j.begin-start,j.done-start,j.search,end-start,before-end,after-before,freq.QuadPart);
            need(n>0 && n<sizeof(s));logRows+=s;
        }
        ++seq;''')
main=main.replace('puts("threads,trial,arm,raw,bytes,pack,restore,peak,source,wire,jobs,links,saved,depth");','puts("trial,arm,window,idx,ordinal,worker,raw,estimate,local,best,used,bytes,kind,start,end,search,dispatch,prep,publish,freq");').replace('auto a=Clock::now();','roundId=i;tagId=arm;logRows.clear();auto a=Clock::now();')
main=main[:main.index('        PROCESS_MEMORY_COUNTERS')]+'''        if(i>=0)std::fputs(logRows.c_str(),stdout);fflush(stdout);
'''+main[main.index('    }\n    return 0;\n}catch',main.index('        PROCESS_MEMORY_COUNTERS')):]
(dst/'profile.cpp').write_text(main)
