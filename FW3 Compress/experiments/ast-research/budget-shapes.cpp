#include "budget-parse.hpp"
#include <map>
using Triple=std::array<unsigned,5>;
int wmain(int argc,wchar_t** argv)try{
    check(argc==3);Adapter a(argv[2]);Context base(a);
    Bytes packed(capacity),out(block);
    puts("frame,raw,packed,g,m,d,s,p,count,gap,match");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* src,size_t n){
        if(name[1]!='3')return;
        auto bytes=base.pack(src,n,packed.data());
        if(Byte(packed[9])!=139 || Byte(packed[0])!=151)return;
        base.restore(packed.data(),bytes,src,out.data(),n);
        Input data{reinterpret_cast<Byte*>(packed.data()+10),bytes-10};
        using namespace wire;
        auto count=peek(take(data,3),3);
        std::map<Triple,std::array<N,3>> freq;
        N pos=0,prior=0;
        auto width=[](N v){return unsigned(std::bit_width(v));};
        for(N j=0;j<count;++j){
            auto rec=take(data,9);
            auto g=peek(rec,3),m=peek(rec.subspan(3),3),s=peek(rec.subspan(6),3);
            auto literals=take(data,g);
            check(pos+g+m<=n && m>=12 && s<pos+g && !std::memcmp(src+pos,literals.data(),g));
            pos+=g;N d=pos-s;
            check(!std::memcmp(src+s,src+pos,m));
            auto& entry=freq[{width(g),width(m-12),width(d-1),width(s),width((d-prior)*2^(N(0)-N(d<prior)))}];
            ++entry[0];entry[1]+=g;entry[2]+=m;
            pos+=m;prior=d;
        }
        check(pos+data.size()==n);
        for(auto& [k,v]:freq)
            printf("%u,%zu,%zu,%u,%u,%u,%u,%u,%llu,%llu,%llu\n",frame,n,bytes,k[0],k[1],k[2],k[3],k[4],v[0],v[1],v[2]);
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
