// All inputs and output spans must remain live and disjoint through flush.
template<class Team>struct Pending {
    Team& pool;
    unsigned limit;
    unsigned queued=0;
    std::vector<Job> jobs;
    std::vector<B> local;
    struct Copy {Out to; View from;};
    std::vector<Copy> copies;
    Pending(Team& p,unsigned n):pool(p),limit(n){
        need(n && n<=16);
        jobs.reserve(n*slots);local.reserve(n*slots);
    }
    void flush(){
        if(!queued)return;
        pool.run(jobs,Islands,false,nullptr,false,false,false,local);
        for(auto c:copies)std::memcpy(c.to.data(),c.from.data(),c.from.size());
        jobs.clear();local.clear();copies.clear();queued=0;
    }
    void submit(Batch& b,const std::array<size_t,slots>& offsets,B* buf){
        if(queued)for(auto& j:b.jobs)if(pastKind(j.wire()[11])){flush();break;}
        for(size_t k=0;k<b.jobs.size();++k)local.push_back(B(k));
        jobs.insert(jobs.end(),b.jobs.begin(),b.jobs.end());
        for(size_t k=0;k<b.count;k++)if(b.codes[k]&alias){
            View v=b.jobs[b.codes[k]^alias].restored;
            copies.push_back({Out(buf+offsets[k],v.size()),v});
        }
        if(++queued==limit)flush();
    }
};
