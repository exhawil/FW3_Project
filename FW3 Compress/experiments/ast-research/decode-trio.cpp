#include "core-queue.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==6);
    Adapter ref(argv[2]),packed(argv[3]),current(argv[4]);
    unsigned id=unsigned(std::stoul(argv[5]));
    check(id==658 || id==659);
    Cores cpu;check(cpu.all.size()==20);
    Batch data(argv[1],610000000);
    std::vector<Bytes> alt(data.count);
    Queue::header();
    constexpr unsigned cycle[6][3]={{0,1,2},{1,2,0},{2,0,1},{0,2,1},{2,1,0},{1,0,2}};
    for(unsigned width:{20u,1u}){
        Queue q(cpu,ref,packed,data,width,&current,id);
        std::vector<unsigned> assignment(width,width==1?cpu.p.front():64);
        const int trials=width==20?12:6;
        for(int t=-1;t<trials;++t)for(unsigned j=0;j<3;++j){
            unsigned m=t<0?j:cycle[t<6?t:11-t][j];
            if(m)data.reference.swap(alt);
            q.run(width==20?"parallel":"single",t,m,m==2?id:m==1?654:0,false,assignment,fifo);
            if(m)data.reference.swap(alt);
        }
    }
    Context a(ref),b(current);
    Bytes out(block);
    for(size_t i=0;i<data.count;++i){
        auto p=data.input.data()+i*block;
        auto n=data.len(i);
        auto& old=data.reference[i];
        if(Byte(old[0])!=243)check(old==alt[i]);
        b.restore(old.data(),old.size(),p,out.data(),n);
        a.restore(alt[i].data(),alt[i].size(),p,out.data(),n);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
