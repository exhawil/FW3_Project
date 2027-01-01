// Offline packet cost tree. The decoder for each node is the installed Duo.
#define wmain bench_entry
#include "bench.cpp"
#undef wmain
#include "stream.hpp"
struct Sample {
    U skew,ascii,zero,repeat,adjacent;
};
static Sample describe(View x){
    U h[16]{},ascii=0,zero=0,repeat=0,adjacent=0;
    U slots[1024]{};
    for(U j=0;j<16;++j){
        auto p=x.data()+j*(x.size()-128)/15;
        for(U k=0;k<128;++k){
            ++h[p[k]>>4];ascii+=unsigned(p[k]-32)<95;zero+=!p[k];
            if(k>=4)adjacent+=p[k]==p[k-4];
            if(k%4==0){
                auto v=load(p+k);
                auto& s=slots[(v*2654435761u)>>22];
                repeat+=s==v;s=v;
            }
        }
    }
    U skew=0;
    for(auto v:h)skew+=(v-128)*(v-128);
    return {skew,ascii,zero,repeat,adjacent};
}
int wmain(int argc,wchar_t** argv)try{
    need(argc==3);
    Api api(argv[1]);DuoBase w(api);
    Bytes x=input(argv[2]),wire(room),raw(frame);
    puts("id,off,n,body,profile,tag,skew,ascii,zero,repeat,adjacent,weight,cut");
    auto scan=[&](auto& self,View s,size_t at,size_t id)->void{
        if(s.size()<131072)return;
        auto n=w.pack(s,wire);
        w.unpack(View(wire).first(n),Out(raw).first(s.size()));
        need(!std::memcmp(raw.data(),s.data(),s.size()));
        auto desc=describe(s);
        printf("%zu,%zu,%zu,%zu,%u,%u,%u,%u,%u,%u,%u,%zu,%zu\n",
               id,at,s.size(),n,U(wire[0]),U(wire[9]),desc.skew,desc.ascii,desc.zero,
               desc.repeat,desc.adjacent,weight(s)/s.size(),boundary(s));
        if(s.size()<262144)return;
        size_t cut=s.size()/2;
        self(self,s.first(cut),at,id);self(self,s.subspan(cut),at+cut,id);
    };
    for(size_t i=0;i<x.size();i+=frame)
        scan(scan,View(x).subspan(i,std::min(frame,x.size()-i)),0,i/frame);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
