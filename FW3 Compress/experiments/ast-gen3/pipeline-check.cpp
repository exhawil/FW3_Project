#define wmain file_entry
#include "main.cpp"
#undef wmain
#include <array>
#include <cstdlib>
static void reuse(){
    Packets store;
    std::array<Out,slots> old{};
    std::array<Job,slots> jobs{};
    size_t count=0,transitions=0;
    auto bind=[&](size_t n){
        static std::array<B,65536> probe{};
        for(size_t i=0;i<n;++i){
            size_t len=(transitions*109+i*14323)&65535;
            jobs[i].raw=View(probe).first(len);
        }
        auto batch=std::span(jobs).first(n);
        store.bind(batch,(transitions*1397)&(page-1));
        size_t waits=0;
        std::array<bool,slots> seen{};
        for(size_t i=0;i<n;++i){
            auto& job=batch[i];
            auto p=uintptr_t(job.packet.data());
            need(job.headroom>=page && job.packet.size()==room+header);
            for(size_t k=0;k<count;++k){
                auto q=uintptr_t(old[k].data());
                if(p-2*page<q+old[k].size() && q-2*page<p+job.packet.size())
                    need(job.releaseAt==k+1);
            }
            for(size_t k=0;k<i;++k){
                auto q=uintptr_t(batch[k].packet.data());
                need(p-2*page>=q+batch[k].packet.size() || q-2*page>=p+job.packet.size());
            }
            if(job.releaseAt){
                need(job.releaseAt<=count && !seen[job.releaseAt-1]);
                seen[job.releaseAt-1]=true;
                ++waits;
            }
            else job.packet[0]=0xee;
        }
        need(waits+std::min(Packets::ahead,std::min(n,count))==std::min(n,count));
        for(size_t i=0;i<count;++i)need(old[i][0]==B(i));
        for(size_t i=0;i<n;++i){
            old[i]=batch[i].packet;
            old[i][0]=B(i);
        }
        count=n;++transitions;
    };
    for(size_t i=0;i<=slots;++i)for(size_t j=0;j<=slots;++j){bind(i);bind(j);}
    printf("all %zu adjacent slot count pairs passed\n",(slots+1)*(slots+1));
}
static void prefetch(){
    auto path=fs::absolute(L"lead-"+std::to_wstring(GetCurrentProcessId())+L".bin");
    auto tmp=path;tmp+=L".part";
    struct Guard{fs::path p;bool mine=false;~Guard(){if(mine)DeleteFileW(p.c_str());}} guard{path};
    std::vector<B> block(1<<20);
    for(size_t i=0;i<block.size();++i)block[i]=B((i*90733)^(i>>4));
    {
        Output file(tmp,false);
        for(size_t i=0;i<groupBytes/block.size();++i){
            block[0]=B(i);file.write(block);
        }
        file.write(View(block).first(137));
        file.commit(path);guard.mine=true;
    }
    {
        Input abandon(path);abandon.prepare();
        need(abandon.first.valid());
    }
    {
        Input f(path);f.prepare();
        need(f.first.valid() && f.left()==groupBytes+137 && !f.position);
        std::unique_ptr<B[]> owner;
        auto x=f.readGroup(owner,groupBytes,false);
        need(!f.first.valid() && f.left()==137 && f.position==groupBytes);
        for(size_t i=0;i<groupBytes/block.size();++i){
            block[0]=B(i);
            need(!std::memcmp(x.data()+i*block.size(),block.data(),block.size()));
        }
        auto tail=f.readGroup(owner,137,false);
        need(!f.left() && !std::memcmp(tail.data(),block.data(),137));
    }
    {
        Input f(path);
        f.position=0;
        bool failed=false;
        f.first=std::async(std::launch::async,[&]{
            auto data=std::make_unique_for_overwrite<B[]>(groupBytes);
            f.striped({data.get(),groupBytes},page,true);
            return data;
        });
        std::unique_ptr<B[]> owner;
        try{(void)f.readGroup(owner,groupBytes,true);}catch(const std::exception&){failed=true;}
        need(failed && !owner && f.left()==groupBytes+137 && !f.position);
        f.prepare();
        need(f.readGroup(owner,groupBytes,false).size()==groupBytes && f.left()==137);
    }
}
int wmain()try{
    reuse();prefetch();
    puts("read ahead, abandoned handle and short read passed");return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
