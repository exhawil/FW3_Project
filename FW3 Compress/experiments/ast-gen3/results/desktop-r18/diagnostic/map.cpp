#define wmain bench_main
#include "bench.cpp"
#undef wmain
template<U step> void show(std::span<Job> group,size_t offset,Scout& scout,Engine<DuoBase>& worker){
    unsigned hits=0;
    for(auto& j:group)hits+=Scout::structured(j.raw);
    if(hits<2 || 3*hits<group.size())return;
    auto before=Clock::now();
    scout.scan<step>(group,[](U){});
    double elapsed=ms(Clock::now()-before);
    for(size_t id=0;id<group.size();++id){
        auto& j=group[id];auto b=j.borrow;
        auto raw=j.raw;
        size_t z=j.length;
        if(b.length && j.plan.kind==Duo && !j.plan.inspect){
            z=worker.link(raw,j.packet,b);
            auto desc=worker.residual(j.packet.first(z),j.restored);
            auto src=group[id-b.back].raw;
            need(desc.back==b.back && desc.src==b.src && desc.dst==b.dst && desc.length==b.length);
            std::memcpy(j.restored.data()+b.dst,src.data()+b.src,b.length);
            need(!std::memcmp(j.restored.data(),raw.data(),raw.size()) && hash(j.restored)==desc.check);
        }
        printf("%zu,%u,%zu,%u,%.5f,%u,%zu,%zu,%u,%u,%u,%u\n",offset,step,id,hits,elapsed,Scout::structured(raw),j.length,z,b.length,b.back,b.src,b.dst);
    }
}
int wmain(int argc,wchar_t** argv)try{
    need(argc==3);
    Api api(argv[1]);Engine<DuoBase> worker(api);Scout scout;
    auto x=input(argv[2]);
    Bytes packet(room+header),raw(frame);
    puts("group,step,lane,hits,ms,eligible,base,linked,length,back,src,dst");
    for(size_t pos=0;pos<x.size();){
        std::vector<Job> jobs;
        size_t offset=pos/frame;
        for(U i=0;i<cohort && pos<x.size();++i){
            size_t n=std::min(frame,x.size()-pos);
            auto src=View(x).subspan(pos,n);
            auto& job=jobs.emplace_back(Job{src,packet,Out(raw).first(n),probe(src)});
            job.length=worker.encode(src,packet,job.plan,true,&job.skip);
            worker.decode(job.wire(),job.restored);
            need(!std::memcmp(src.data(),raw.data(),n));
            pos+=n;
        }
        show<509>(jobs,offset,scout,worker);
        show<1021>(jobs,offset,scout,worker);
        show<2039>(jobs,offset,scout,worker);
        show<383>(jobs,offset,scout,worker);
        show<263>(jobs,offset,scout,worker);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s",e.what());return 1;}
