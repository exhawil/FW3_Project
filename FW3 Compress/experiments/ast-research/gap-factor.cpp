#include "core-queue.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]),c(argv[4]);
    Context base(a),study(b),shift(c);
    auto set=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(b.lib,"setWalk"));
    check(set!=nullptr);
    Bytes src(610000000),gold(capacity),packed(capacity),newer(capacity),out(block);
    load(src,argv[1],false);
    puts("frame,raw,tag,packed,mode");
    for(size_t i=0;i*block<src.size();++i){
        auto p=src.data()+i*block;
        auto n=std::min(block,src.size()-i*block);
        auto old=base.pack(p,n,gold.data());
        if(Byte(gold[0])!=243)continue;
        auto changed=shift.pack(p,n,newer.data());
        for(unsigned id=718;id<=725;++id){
            set(id);
            auto len=study.pack(p,n,packed.data());
            check(Byte(packed[0])==243);
            if(id==718)check(len==old && !std::memcmp(gold.data(),packed.data(),len));
            if(id==725)check(len==changed && !std::memcmp(newer.data(),packed.data(),len));
            base.restore(packed.data(),len,p,out.data(),n);
            printf("%zu,%zu,243,%zu,%u\n",i,n,len,id);
        }
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
