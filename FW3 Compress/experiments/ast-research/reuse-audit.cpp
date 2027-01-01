#include "core-queue.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);
    Context old(a),lab(b);
    auto read=reinterpret_cast<size_t(*)(void*,size_t)>(GetProcAddress(b.lib,"readReuse"));
    check(read!=nullptr);
    Bytes input(610000000),gold(capacity),packed(capacity),out(block);
    load(input,argv[1],false);
    puts("frame,raw,packed,block,mode,group,pairs,misses,direct,repeats,gained,lost,usable,bytes,retained");
    for(size_t i=0;i*block<input.size();++i){
        auto p=input.data()+i*block;
        auto n=std::min(block,input.size()-i*block);
        auto len=old.pack(p,n,gold.data());
        if(Byte(gold[0])!=243)continue;
        check(lab.pack(p,n,packed.data())==len && !std::memcmp(gold.data(),packed.data(),len));
        old.restore(packed.data(),len,p,out.data(),n);
        unsigned long long r[32][4][5][9];
        check(read(r,sizeof(r))==sizeof(r));
        for(unsigned j=0;j<32;++j)for(unsigned m=0;m<4;++m)for(unsigned k=0;k<5;++k){
            auto& row=r[j][m][k];
            if(!row[0] && !row[4])continue;
            printf("%zu,%zu,%zu,%u,%u,%u",i,n,len,j,m,k);
            for(auto x:row)printf(",%llu",x);
            puts("");
        }
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
