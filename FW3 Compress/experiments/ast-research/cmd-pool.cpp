#include "cmd-pool.hpp"
using namespace streamlab;
static B wireBuf[maxWire];
static Cmd out[maxCmd];
static Entry temp[maxCmd];
template<U config,U log>void test(U set,U id,U mode,const std::vector<Part>& all,U span,U budget){
    static Codec<config,log,4> codec;
    U seq=0,total=U(2*all.size()),commands=0,runs=0;
    for(auto& p:all)seq+=U(p.src.size());
    pool(all,span,budget,[&](const Cmd* v,U n){
        auto b=codec.encode(wireBuf,temp,v,n);check(b<=maxWire);
        check(codec.decode(out,wireBuf,b)==n);
        for(U i=0;i<n;++i)check(out[i].literal==v[i].literal && out[i].match==v[i].match && out[i].distance==v[i].distance);
        total+=3+b;commands+=n;++runs;
    });
    printf("%u,%u,%u,%u,%u,%u,%u,%u,%u\n",set,id,mode,span,budget,seq,total,commands,runs);
}
int wmain(int argc,wchar_t** argv)try{
    puts("set,frame,mode,span,budget,seq,bytes,count,runs");
    each(argc,argv,[](U s,U id,size_t n,size_t bytes,auto& all){
        if(s>2)return;
        U mode=0;
        for(U span:{1u,2u,4u,8u,64u}){
            test<29,8>(s,id,mode++,all,span,maxCmd);
            test<29,9>(s,id,mode++,all,span,maxCmd);
            test<21,9>(s,id,mode++,all,span,maxCmd);
        }
        for(U budget:{4096u,8192u,12288u,16384u,24576u}){
            test<29,8>(s,id,mode++,all,64,budget);
            test<29,9>(s,id,mode++,all,64,budget);
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
