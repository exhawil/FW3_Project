from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
patch('schedule.hpp','struct Job {','''static long long now664(){
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct Slice664{long long start,decoded,end,ready,copied,checked,owner,depth,worker;};
static int round664;
static const B* base664;
struct Job {''')
patch('schedule.hpp','    View wire()const{','    Slice664 sample{};\n    View wire()const{')
patch('schedule.hpp','                if(writer)writer->wait(j.releaseAt);','''                j.sample.worker=id;j.sample.start=now664();
                if(writer)writer->wait(j.releaseAt);''')
patch('schedule.hpp','                if(linked)finish(order[k],0);','''                j.sample.decoded=now664();
                if(linked)finish(order[k],0,order[k]);
                j.sample.end=now664();''')
patch('schedule.hpp','void finish(size_t i,size_t depth)','void finish(size_t i,size_t depth,size_t owner)')
patch('schedule.hpp','finish(edges[k].child,depth+1);','finish(edges[k].child,depth+1,owner);')
patch('schedule.hpp','            for(U k=0;k<j.borrow.count;++k){','''            j.sample.owner=owner;j.sample.depth=depth;j.sample.ready=now664();
            for(U k=0;k<j.borrow.count;++k){''')
patch('schedule.hpp','            need(hash(j.restored)==j.borrow.check);','''            j.sample.copied=now664();
            need(hash(j.restored)==j.borrow.check);j.sample.checked=now664();''')
patch('schedule.hpp','        dispatch();\n    }\nprivate:',r'''        auto t=now664();dispatch();auto done=now664();
        if(!write && round664>=0){
            for(size_t i=0;i<jobs.size();i++){
                auto& j=jobs[i];auto r=j.sample;
                printf("%d,%zu,%zu,%zu,%u,%u,%u,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld\n",round664,i,j.restored.size(),j.length,U(j.wire()[11]),j.borrow.count,j.borrow.length,r.worker,r.start-t,r.decoded-r.start,r.end-r.start,r.ready?r.ready-t:0,r.copied-r.ready,r.checked-r.copied,r.owner,r.depth,done-t);
            }
        }
    }
private:''')
main=main.replace('        auto c=Clock::now();','        round664=i;\n        auto c=Clock::now();')
main=main.replace('    puts("threads,trial,arm,raw,bytes,pack,restore,peak,source,wire,jobs,links,saved,depth");','    puts("trial,idx,n,z,tag,spans,linked,worker,begin,decode,duration,ready,copy,hash,owner,depth,elapsed");')
main=main[:main.index('        PROCESS_MEMORY_COUNTERS')]+'''    }
'''+main[main.index('    return 0;\n}catch'):]
(dst/'split.cpp').write_text(main)
