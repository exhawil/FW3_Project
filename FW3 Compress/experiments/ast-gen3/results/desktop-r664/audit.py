from pathlib import Path
exec(Path(__file__).with_name('auto.py').read_text())
sub('struct Job {','''static thread_local U auditId;
struct Job {''')
sub('    View wire()const{','    U from=0,to=0,due=0,verified=0;\n    View wire()const{')
sub('    void consume(size_t id){','''    void consume(size_t id){
        auditId=U(id)+1;''')
sub('            if(lend && depth && nodes[i].first!=SIZE_MAX){','''            j.from=auditId;
            if(lend && depth && nodes[i].first!=SIZE_MAX){
                j.due=1;''')
sub('    void verifyFrame(size_t i){','''    void verifyFrame(size_t i){
        jobs[i].to=auditId;
        jobs[i].verified++;''')


sub('    }\nprivate:\n    // The last arrival owns the splice.',r'''        if(joinPrior){
            std::array<U,257> sources{},sinks{};
            U n=0,q=0,moved=0;
            for(auto& j:jobs){
                if(!linkedKind(j.wire()[11]) && !pastKind(j.wire()[11]))continue;
                need(j.verified==1 && j.from && j.to);
                sources[j.from]++;sinks[j.to]++;++n;q+=j.due;moved+=j.from!=j.to;
            }
            printf("%u,%zu,%u,%u,%u,%u,%u\n",option,jobs.size(),n,q,moved,*std::max_element(sources.begin(),sources.end()),*std::max_element(sinks.begin(),sinks.end()));
        }
    }
private:
    // The last arrival owns the splice.''')
main=main.replace('    puts("threads,trial,arm,raw,bytes,pack,restore,peak,source,wire,jobs,links,saved,depth");','    puts("arm,jobs,links,lent,moved,maxSplices,maxChecks");')
main=main[:main.index('        PROCESS_MEMORY_COUNTERS')]+'''    }
'''+main[main.index('    return 0;\n}catch'):]
(dst/'audit.cpp').write_text(main)
