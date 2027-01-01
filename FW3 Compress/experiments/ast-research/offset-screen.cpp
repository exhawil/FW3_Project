#include "sequence-driver.hpp"
#include "offset-map.h"
using Choose=void(*)(unsigned);
static void bijection(unsigned mode){
    // Test all possible frame distances with changing histories, then
    // concentrate on small centers, end points and rotation edges.
    unsigned seed=139;
    auto next=[&]{seed=seed*1664525u+1013904223u;return 1+(seed>>10);};
    auto one=[&](unsigned d,unsigned a,unsigned b,unsigned c){
        unsigned e=astDistance(mode,0,d,a,b,c);
        check(e>0 && e<=block+(mode>=79?astBandWidth(mode):0) && astDistance(mode,1,e,a,b,c)==d);
        if(mode>=79)return; // Only canonical commands have a unique inverse.
        unsigned q=astDistance(mode,1,d,a,b,c);
        check(q>0 && q<=block && astDistance(mode,0,q,a,b,c)==d);
    };
    for(unsigned d=1;d<=block;++d){
        unsigned a=next(),b=next(),c=next();
        one(d,a,b,c);
    }
    for(unsigned p:{1u,2u,4u,5u,7u,31u,128u,512u,2048u,8192u,100000u,4194304u})
        for(unsigned d=1;d<10000;++d){
            one(d,p,p,p);
            if(p>d)one(p-d,p,p,p);
            if(p+d<=block)one(p+d,p,p,p);
        }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==6 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter reference(argv[2]),probe(argv[3]);
    auto set=reinterpret_cast<Choose>(GetProcAddress(probe.lib,"setDistance"));
    check(set!=nullptr);
    Context original(reference),active(probe);
    unsigned begin=unsigned(std::stoul(argv[4])),last=unsigned(std::stoul(argv[5]));
    for(unsigned mode=begin;mode<=last;++mode)bijection(mode);
    Bytes control(capacity),packed(capacity),out(block);
    puts("set,frame,raw,tag,mode,packed");
    visitFrames(argv[1],[&](const char* group,unsigned frame,char* src,size_t n){
        if(group[1]>'2' || frame%11!=0)return;
        auto base=original.pack(src,n,control.data());
        original.restore(control.data(),base,src,out.data(),n);
        for(unsigned mode=0;mode<=last;++mode){
            if(mode && mode<begin)continue;
            set(mode);
            auto bytes=active.pack(src,n,packed.data());
            set(0);
            if(!mode)check(base==bytes && !std::memcmp(control.data(),packed.data(),base));
            else check(Byte(packed[0])==mode && packed[1]==control[0]);
            active.restore(packed.data(),bytes,src,out.data(),n);
            printf("%s,%u,%zu,%u,%u,%zu\n",group,frame,n,Byte(control[0]),mode,bytes);
        }
        std::fflush(stdout);
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
