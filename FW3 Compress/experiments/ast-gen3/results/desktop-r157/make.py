from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
gen=lab.parents[3]/'AST/Gen3'
src=(gen/'archive.cpp').read_text()
def swap(a,b):
    global src
    assert src.count(a)==1,a
    src=src.replace(a,b)
swap('#include <future>','#include <future>\n#include <chrono>\n#include <cstdio>')
swap('    std::future<void> opening;','')
swap('    U sent=0;', '''    using Clock=std::chrono::steady_clock;
    auto first=Clock::now();
    auto us=[&]{return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-first).count();};
    const auto option=std::getenv("AST_TRIAL");
    const int arm=option?std::atoi(option):157;
    const auto lanes=arm==157?4u:arm==158?8u:arm==159?16u:arm==160?4u:arm==161?8u:16u;
    std::atomic<size_t> opened{};
    long long launched=0,joined=0,finished=0,scatterTime=0,initial=0;
    std::future<void> opening;
    auto launch=[&]{
        launched=us();
        opening=std::async(std::launch::async,[&]{
            io::dispatch(ahead.size(),std::min(lanes,workers/2),1,16,[&]{
                return [&](size_t slot){
                    if(!caughtUp.load(std::memory_order_relaxed)){
                        extraction->reserve(ahead[slot],plan);
                        opened.fetch_add(1,std::memory_order_relaxed);
                    }
                };
            });
            finished=us();
        });
    };
    if(arm>=160 && ahead.size()>=64)launch();
    U sent=0;''')
swap('std::min(lanes,workers/2)','std::min(lanes,std::max(2u,workers-2))')
swap('        sent+=data.size();','''        auto when=us();
        if(!sent)initial=when;
        sent+=data.size();''')
swap('            opening.get();','            opening.get();joined=us();')
a=src.index('        if(sent==data.size()')
b=src.index('    };\\n    decode('.replace('\\n','\n'),a)
src=src[:a]+'''        scatterTime+=us()-when;
        if(arm<160 && sent==data.size() && sent<start && ahead.size()>=64)launch();
'''+src[b:]
swap('    output.complete();','''    output.complete();
    if(opening.valid())opening.get();
    auto done=us();
    FILE* log=nullptr;require(!fopen_s(&log,"trace.csv","w"));
    fprintf(log,"%d,%lld,%lld,%lld,%lld,%lld,%lld,%zu,%zu",arm,initial,launched,finished,joined,done,scatterTime,opened.load(),ahead.size());
    fclose(log);''')
Path(sys.argv[1],'archive.cpp').write_text(src)
