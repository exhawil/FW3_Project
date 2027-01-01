from pathlib import Path
exec(Path(__file__).with_name('batch.py').read_text())
patch('schedule.hpp','struct Job {','''static long long ticks651(){
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct Run651{long long epoch,finish,trial,arm,batch,worker,idx,k,n,z,tag,first,last,cpu,endCpu,sub;};
static std::vector<Run651> log651;
static int trial651,arm651,batch651;
struct Job {
''')
patch('schedule.hpp','                if(writer)writer->wait(j.releaseAt);','''                auto& r=j.record;r.worker=id;r.k=k;
                r.cpu=GetCurrentProcessorNumber();r.first=ticks651();
                if(writer)writer->wait(j.releaseAt);''')
patch('schedule.hpp','                if(linked)finish(order[k],0);','''                if(linked)finish(order[k],0);
                r.last=ticks651();r.endCpu=GetCurrentProcessorNumber();''')
patch('schedule.hpp','        dispatch();\n    }\nprivate:', '''        auto t=ticks651();dispatch();auto end=ticks651();
        if(!write && trial651>=0){
            for(size_t i=0;i<jobs.size();++i){
                auto& j=jobs[i];auto r=j.record;
                r.epoch=t;r.finish=end;r.trial=trial651;r.arm=arm651;r.batch=batch651;
                r.idx=i;r.n=j.restored.size();r.z=j.length;r.tag=j.wire()[11];
                r.sub=r.tag==Duo && r.z>header+9 && j.wire()[header]==151?j.wire()[header+9]:-1;
                log651.push_back(r);
            }
            ++batch651;
        }
    }
private:''')
main=main.replace('        auto c=Clock::now();','        trial651=i;arm651=arm;batch651=0;\n        auto c=Clock::now();')
main=main.replace('    puts("threads,trial,arm,raw,bytes,pack,restore,peak,source,wire,jobs,links,saved,depth");','    log651.reserve(20000);')
main=main[:main.index('        PROCESS_MEMORY_COUNTERS')]+r'''    }
    puts("trial,arm,batch,worker,idx,k,n,z,tag,first,last,cpu,endCpu,sub,elapsed,source,wire");
    for(auto& r:log651){
        printf("%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%016llx,%016llx\n",
            r.trial,r.arm,r.batch,r.worker,r.idx,r.k,r.n,r.z,r.tag,r.first-r.epoch,r.last-r.epoch,
            r.cpu,r.endCpu,r.sub,r.finish-r.epoch,orig,fingerprint);
    }
'''+main[main.index('    return 0;\n}catch'):]
(dst/'trace.cpp').write_text(main)
patch("schedule.hpp","    View wire()const{","    Run651 record{};\n    View wire()const{")
