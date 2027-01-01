#include "sequence-driver.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);
    Context base(a),study(b);
    using Get=size_t(*)(void*,size_t);
    auto read=Get(GetProcAddress(b.lib,"gapCounts"));
    check(read!=nullptr);
    Bytes gold(capacity),packed(capacity),out(block);
    puts("set,frame,raw,tag,packed,route,band,kind,probes,misses,tested,found,near,extended,covered,partial,room,good,bytes,bits");
    visitFrames(argv[1],[&](const char* name,unsigned i,char* src,size_t n){
        auto len=base.pack(src,n,gold.data());
        check(study.pack(src,n,packed.data())==len && !std::memcmp(gold.data(),packed.data(),len));
        base.restore(packed.data(),len,src,out.data(),n);
        unsigned long long v[2][8][8][12];
        check(read(v,sizeof(v))==sizeof(v));
        bool any=false;
        auto print=[&](int r,int j,int k){
            printf("%s,%u,%zu,%u,%zu,%d,%d,%d",name,i,n,unsigned(Byte(gold[0])),len,r,j,k);
            for(auto x:v[r][j][k])printf(",%llu",x);
            puts("");
        };
        for(int r=0;r<2;++r)for(int j=0;j<8;++j)for(int k=0;k<8;++k){
            auto& row=v[r][j][k];
            if(!row[0] && !row[2])continue;
            check((Byte(gold[0])==243)==bool(r));
            print(r,j,k);any=true;
        }
        if(!any)print(0,0,0);
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
