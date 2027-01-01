#include "sequence-driver.hpp"
#include "range-rank.hpp"
#include <chrono>
using namespace streamlab;
using Clock=std::chrono::steady_clock;
using Capture=bool(*)(B*,size_t,size_t,const B*,size_t,const Cmd*,U);
static B output[block],reference[131072];
static U frameId,setId,part,last;
#ifdef RESTORE_SCREEN
#include "restore-ways.hpp"
#endif
static bool replay(B* dst,size_t cap,size_t prior,const B* lit,size_t len,const Cmd* cmds,U n){
    if(prior<last || prior+cap>block || cap>131072 || n>maxCmd)return false;
    if(prior>last)std::memcpy(output+last,dst-prior+last,prior-last);
    const U width=cap-len>W(n)*21?64:32;
    U empty=0,tail=0,overlap=0,nearby=0,fast=0,overlapBytes=0,single=0,shortGap=0,distant=0;
    size_t used=0,pos=0;
    History h;
    for(U i=0;i<n;++i){
        auto [l,m,r]=cmds[i];
        U d=runner::expand(h,r);
        if(l>len-used || l+m>cap-pos || !d || d>prior+pos+l)return false;
        if(!l)++empty;
        if(l<=16)++shortGap;
        if(d>=65536)++distant;
        if(d<std::min(32u,m)){++overlap;overlapBytes+=m;single+=d==1;}
        if(d<32)++nearby;
        if(l+32>len-used)++tail;
        if((l+m+width-1<=cap-pos) & (l+32<=len-used) & (d>=std::min(32u,m)))++fast;
        if(l)std::memcpy(reference+pos,lit+used,l);
        used+=l;pos+=l;
        for(U j=0;j<m;++j,++pos)reference[pos]=pos<d?dst[ptrdiff_t(pos)-d]:reference[pos-d];
    }
    if(len-used>cap-pos)return false;
    if(len>used)std::memcpy(reference+pos,lit+used,len-used);
    pos+=len-used;
#ifdef RESTORE_SCREEN
    if(!sweep(output+prior,cap,prior,lit,len,cmds,n,pos))return false;
#else
    auto got=spanrun::Fast<691>{}.finish(output+prior,cap,prior,lit,len,const_cast<Cmd*>(cmds),n);
    if(got!=pos || std::memcmp(output+prior,reference,pos))return false;
    printf("%u,%u,%u,%zu,%zu,%zu,%zu,%zu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
        setId,frameId,part,prior,cap,pos,len,len-used,n,width,empty,tail,overlap,nearby,fast,overlapBytes,single,shortGap,distant);
#endif
    last=U(prior+pos);++part;
    return true;
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter base(argv[2]),probe(argv[3]);
    for(auto lib:{base.lib,probe.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=(void(*)(U))GetProcAddress(lib,name);check(f);f(4);
    }
    auto observe=(void(*)(Capture))GetProcAddress(probe.lib,"setCapture");check(observe);
    Context ref(base),trial(probe);
    Bytes packed(capacity),out(block);
#ifdef RESTORE_SCREEN
    puts("set,frame,part,count,mode,ns,rounds");
#else
    puts("set,frame,part,prior,cap,pos,len,trail,count,width,empty,tail,overlap,nearby,fast,overlapBytes,single,shortGap,distant");
#endif
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        if(name[1]>'2')return;
        auto z=ref.pack(p,n,packed.data());
        ref.restore(packed.data(),z,p,out.data(),n);
        setId=name[1]-'0';frameId=i;part=last=0;
        observe(replay);
        trial.restore(packed.data(),z,p,out.data(),n);
        observe(nullptr);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
