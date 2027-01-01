#include "core-queue.hpp"
static void compare(const Cores& cpu,Adapter& a,const fs::path& root,const char* label,size_t n,bool mixed){
    Batch batch(root,n,mixed);
    Queue q(cpu,a,a,batch,unsigned(cpu.all.size()));
    const auto physical=cpu.p.size()+cpu.e.size();
    std::array<std::vector<unsigned>,5> placements;
    placements[0].assign(cpu.all.size(),64); // default Windows placement
    for(size_t j=0;j<4;++j)
        placements[j+1].assign(cpu.all.begin(),cpu.all.begin()+physical+cpu.s.size()*j/3);
    for(int t=-1;t<5;++t)for(unsigned j=0;j<5;++j){
        auto m=(j+2*(t+1))%5;
        q.run(label,t,m,0,false,placements[m],fifo);
    }
}
int wmain(int argc,wchar_t**argv)try{
    Cores cpus;
    check(argc==3 && cpus.s.size()>=3);
    Adapter a(argv[2]);
    Queue::header();
    compare(cpus,a,argv[1],"mixed",51*block,true);
    compare(cpus,a,argv[1],"short",51*block,false);
    compare(cpus,a,argv[1],"medium",610000000,false);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
