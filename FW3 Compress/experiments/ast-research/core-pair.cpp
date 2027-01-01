#include "core-queue.hpp"
int wmain(int argc,wchar_t** argv)try{
    Cores cpus;
    if(argc==1){cpus.show();return 0;}
    check(argc==4 && cpus.p.size()==6 && cpus.s.size()==6);
    Adapter a(argv[2]),b(argv[3]);
    Batch data(argv[1],48*block);
    Queue q(cpus,a,b,data,6);
    Queue::header();
    // Three anchor threads stay fixed while their partners move from
    // three separate physical cores to their respective SMT siblings.
    for(int t=-1;t<6;++t)for(unsigned j=0;j<4;++j){
        unsigned policy=(j+t+1)%4;
        auto placement=cpus.p;
        if(policy&1)for(unsigned i=0;i<3;++i)placement[3+i]=cpus.s[i];
        q.run("pair",t,policy,policy/2,true,placement,fifo);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
