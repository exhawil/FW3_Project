from pathlib import Path
exec(Path(__file__).with_name('final.py').read_text())
sub('struct Job {','''static thread_local U lane;
static int trial;
static long long tick(){return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
struct Job {''')
sub('    View wire()const{','''    U root=0,copier=0,checker=0;
    long long begin=0,decoded=0,start=0,copied=0,check=0,end=0;
    View wire()const{''')
sub('    void consume(size_t id){','''    std::array<long long,256> left{};
    void consume(size_t id){
        lane=U(id);''')
sub('                if(lend)while(helpCheck()){}','''                if(lend)while(helpCheck()){}
                left[id]=tick();''')
sub('                if(writer)writer->wait(j.releaseAt);','''                j.root=U(id);j.begin=tick();
                if(writer)writer->wait(j.releaseAt);''')
sub('                if(linked)finish(order[k],0);','''                j.decoded=tick();
                if(linked)finish(order[k],0);''')
sub('            for(U k=0;k<j.borrow.count;++k){','''            j.copier=lane;j.start=tick();
            for(U k=0;k<j.borrow.count;++k){''')
sub('            if(lend && depth && nodes[i].first!=SIZE_MAX){','''            j.copied=tick();
            if(lend && depth && nodes[i].first!=SIZE_MAX){''')
sub('        need(hash(j.restored)==j.borrow.check);','''        j.checker=lane;j.check=tick();need(hash(j.restored)==j.borrow.check);j.end=tick();''')
sub('        dispatch();\n        if(lend){','''        auto t=tick();
        dispatch();
        if(lend){''')
sub('    }\nprivate:\n    // The last arrival owns the splice.',r'''        if(joinPrior && trial>=0){
            auto stop=tick();
            for(size_t i=0;i<jobs.size();++i){
                auto& j=jobs[i];
                printf("%d,%zu,%u,%lld,%lld,%u,%lld,%lld,%u,%lld,%lld,%lld,%lld,%u,%u\n",trial,i,j.root,j.begin-t,j.decoded-t,j.copier,j.start?j.start-t:0,j.copied-j.start,j.checker,j.check?j.check-t:0,j.end-j.check,i<workers.size()?left[i]-t:0,stop-t,j.borrow.length,j.borrow.count);
            }
        }
    }
private:
    // The last arrival owns the splice.''')
main=main.replace('        auto c=Clock::now();','        trial=i;\n        auto c=Clock::now();')
main=main.replace('    puts("threads,trial,arm,raw,bytes,pack,restore,peak,source,wire,jobs,links,saved,depth");','    puts("trial,i,root,begin,decoded,copier,start,copy,checker,check,hash,exit,stop,bytes,spans");')
main=main[:main.index('        PROCESS_MEMORY_COUNTERS')]+'''    }
'''+main[main.index('    return 0;\n}catch'):]
(dst/'after.cpp').write_text(main)
