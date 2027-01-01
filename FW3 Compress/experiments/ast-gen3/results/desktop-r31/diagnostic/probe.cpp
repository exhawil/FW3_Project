#define wmain lab_entry
#include "bench.cpp"
#undef wmain
int wmain(int argc,wchar_t** argv)try{
    need(argc==3);
    Api api(argv[1]);auto x=input(argv[2]);
    Pool<DuoBase> team(1,api);
    Bytes out((header+room)*cohort),raw(frame*cohort);
    puts("group,policy,id,attempts,last_pos,bytes,refs,wire");
    for(size_t pos=0;pos<x.size();){
        std::vector<Job> jobs;
        auto group=pos/frame;
        for(U i=0;i<cohort && pos<x.size();++i){
            auto n=std::min(frame,x.size()-pos);
            jobs.push_back({View(x).subspan(pos,n),Out(out).subspan(i*(header+room),header+room),Out(raw).subspan(i*frame,n)});
            pos+=n;
        }
        for(auto policy:{Step263,Local383,Local509,Local769}){
            std::fill_n(scanEnd,cohort,0);
            std::fill_n(tries,cohort,0);
            team.run(jobs,policy,true);
            team.run(jobs,policy,false);
            for(U i=0;i<jobs.size();++i){
                const auto& job=jobs[i];
                need(!std::memcmp(job.raw.data(),job.restored.data(),job.raw.size()));
                printf("%zu,%d,%u,%u,%u,%u,%u,%zu\n",group,int(policy),i,tries[i],scanEnd[i],job.borrow.length,job.borrow.count,job.length);
            }
        }
    }
    return 0;
}catch(...){return 1;}
