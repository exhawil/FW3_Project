#include "core-queue.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);
    Context old(a),lab(b);
    auto read=reinterpret_cast<size_t(*)(void*,size_t)>(GetProcAddress(b.lib,"readReach"));
    check(read!=nullptr);
    Bytes input(610000000),gold(capacity),packed(capacity),out(block);
    load(input,argv[1],false);
    puts("frame,raw,packed,block,len,literals,commands,rep,cnt0,cnt1,cnt2,cnt3,cnt4,cnt5,sample0,sample1,sample2,sample3,sample4,sample5,long0,long1,long2,long3,long4,long5");
    for(size_t i=0;i*block<input.size();++i){
        auto p=input.data()+i*block;
        auto n=std::min(block,input.size()-i*block);
        auto len=old.pack(p,n,gold.data());
        if(Byte(gold[0])!=243)continue;
        check(lab.pack(p,n,packed.data())==len && !std::memcmp(gold.data(),packed.data(),len));
        old.restore(packed.data(),len,p,out.data(),n);
        unsigned long long r[64][22];
        auto used=read(r,sizeof(r));
        check(used && used<=64);
        for(unsigned j=0;j<used;++j){
            auto& row=r[j];
            printf("%zu,%zu,%zu,%u",i,n,len,j);
            for(auto x:row)printf(",%llu",x);
            puts("");
        }
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
