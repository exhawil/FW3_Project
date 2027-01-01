#include "sequence-driver.hpp"
#include "run-copy.hpp"
#include <chrono>
using namespace streamlab;
using Clock=std::chrono::steady_clock;
using Capture=bool(*)(B*,size_t,size_t,const B*,size_t,const Cmd*,U);
static B output[block],reference[131072];
static Cmd temp[maxCmd];
using Test=size_t(*)(B*,size_t,size_t,const B*,size_t,Cmd*,U);
#define T(i) runner::execute<i>
static const Test tests[]={
#ifdef RUN_SECOND
    T(0),T(1),T(13),T(16),T(17),T(18),T(19),T(20),T(21),T(22),T(23),T(24),T(25),T(26),T(27),T(28)
#else
    T(0),T(1),T(2),T(3),T(4),T(5),T(6),T(7),
    T(8),T(9),T(10),T(11),T(12),T(13),T(14),T(15)
#endif
};
constexpr U cases=std::size(tests);
struct Stats{
    U blocks=0,total=0,last=0,shorts=0,overlap=0,one=0,literals=0,longs=0,repeats=0;
    W ns[cases]{};
};
static Stats stats;
static U offset;
static bool replay(B* dst,size_t cap,size_t prior,const B* lit,size_t len,const Cmd* cmds,U n){
    if(prior<stats.last || prior+cap>block || cap>131072 || n>maxCmd)return false;
    if(prior>stats.last)std::memcpy(output+stats.last,dst-prior+stats.last,prior-stats.last);
    size_t used=0,pos=0;
    History h;
    for(U i=0;i<n;++i){
        auto [l,m,r]=cmds[i];
        U d=h.resolve(r);
        if(r>2)h.c=h.b;
        if(r>1)h.b=h.a;
        h.a=d;
        stats.shorts+=l<=16 && m<=16 && d>=m;
        stats.overlap+=d<m;stats.one+=d==1;stats.repeats+=r<=3;
        stats.longs+=m>16;stats.literals+=l>16;
        if(l>len-used || l+m>cap-pos || !d || d>prior+pos+l)return false;
        if(l)std::memcpy(reference+pos,lit+used,l);
        used+=l;pos+=l;
        for(U j=0;j<m;++j,++pos)reference[pos]=pos<d?dst[ptrdiff_t(pos)-d]:reference[pos-d];
    }
    if(len-used>cap-pos)return false;
    if(len>used)std::memcpy(reference+pos,lit+used,len-used);
    pos+=len-used;
    for(U j=0;j<cases;++j){
        U k=(j+offset+stats.blocks)%cases;
        if(n)std::memcpy(temp,cmds,n*sizeof(Cmd));
        auto p=output+prior;
        std::memset(p,0x99^k,cap);
        auto start=Clock::now();
        auto got=tests[k](p,cap,prior,lit,len,temp,n);
        auto stop=Clock::now();
        stats.ns[k]+=std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count();
        if(got!=pos || std::memcmp(reference,p,pos)){
            fprintf(stderr,"mode %u block %u prior %zu got %zu expected %zu\n",k,stats.blocks,prior,got,pos);
            return false;
        }
    }
    ++stats.blocks;stats.total+=n;stats.last=U(prior+pos);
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
    puts("set,frame,packed,blocks,count,short,overlap,one,longLit,longMatch,repeat,mode,ns");
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        auto z=ref.pack(p,n,packed.data());
        ref.restore(packed.data(),z,p,out.data(),n);
        stats={};offset=i;
        observe(replay);
        trial.restore(packed.data(),z,p,out.data(),n);
        observe(nullptr);
        auto s=stats;
        for(U k=0;k<cases;++k)printf("%c,%u,%zu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%llu\n",
            name[1],i,z,s.blocks,s.total,s.shorts,s.overlap,s.one,s.literals,s.longs,s.repeats,k,s.ns[k]);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
