#include "core-queue.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Cores cpu;check(cpu.all.size()==20);
    Adapter a(argv[2]),b(argv[3]);
    Batch input(argv[1],610000000);
    std::array<std::vector<Bytes>,5> refs;
    for(auto& r:refs)r.resize(input.count);
    Queue::header();
    for(unsigned width:{20u,1u}){
        Queue q(cpu,a,b,input,width);
        q.selectCodec=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(b.lib,"setWalk"));
        check(q.selectCodec!=nullptr);
        std::vector<unsigned> all(width,width==20?64:cpu.p.front());
        const int rounds=width==20?10:5;
        for(int t=-1;t<rounds;++t)for(unsigned j=0;j<5;++j){
            const auto m=(t<5?j+t+1:4-j+t-4)%5;
            input.reference.swap(refs[m]);
            q.run(width==20?"parallel":"single",t,m,m?653+m:0,false,all,fifo);
            input.reference.swap(refs[m]);
        }
    }
    Context decoder(a);
    Bytes out(block);
    for(size_t i=0;i<input.count;++i){
        check(refs[0][i]==refs[3][i]);
        for(auto& r:refs){
            if(Byte(refs[0][i][0])!=243)check(r[i]==refs[0][i]);
            decoder.restore(r[i].data(),r[i].size(),input.input.data()+i*block,out.data(),input.len(i));
        }
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
