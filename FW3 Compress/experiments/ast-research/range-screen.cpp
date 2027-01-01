#include "sequence-driver.hpp"
#include "range-run.hpp"
#include "range-rank.hpp"
#include <chrono>
using namespace streamlab;
using Clock=std::chrono::steady_clock;
using Capture=bool(*)(B*,size_t,size_t,const B*,size_t,const Cmd*,U);
static B output[block],reference[131072],encoded[maxWire];
static Weave<2,false> writer;
static Windows decoder;
static Cmd plain[maxCmd],work[maxCmd];
static Entry tmp[maxCmd];
struct Timing{W read=0,exec=0;};
template<U mode>
static size_t run(B* dst,size_t cap,size_t prior,const B* lit,size_t len,U bytes,U n,Timing& t){
    auto start=Clock::now();
    std::conditional_t<(mode>=1000),spanrun::Fast<(mode>=1000?mode-1000:0)>,spanrun::Plan<mode>> plan;
    U count=decoder.read<2,false,2>(encoded,bytes,[&](U i,U l,U m,U r){
        if constexpr(mode==999)work[i]={l,m,r};
        else plan.add(work,i,l,m,r,dst,prior,cap);
    });
    auto mid=Clock::now();
    if(count!=n)return runner::bad;
    size_t got;
    if constexpr(mode==999)got=runner::linear<22>(dst,cap,prior,lit,len,work,n);
    else got=plan.finish(dst,cap,prior,lit,len,work,n);
    auto stop=Clock::now();
    auto ns=[](auto x){return std::chrono::duration_cast<std::chrono::nanoseconds>(x).count();};
    t.read+=ns(mid-start);t.exec+=ns(stop-mid);
    return got;
}
#define V(i) std::pair{i,&run<i>}
#ifdef RANGE_AVX
constexpr auto methods=std::array{V(999),V(1003),V(1005),V(1035),V(1051),V(1053),V(1179),V(1181),V(1307),V(1515),V(1563),V(1565),V(1691),V(1819),V(2075),V(2203),V(3099),V(3227),V(3611),V(4123)};
#elif defined(RANGE_RANK)
constexpr auto methods=std::array{V(999),V(1000),V(1001),V(1002),V(1003),V(1004),V(1016),V(1017),V(1018),V(1019),V(1026),V(1048),V(1049),V(1050),V(1051),V(1052),V(1114),V(1178),V(1306),V(1434)};
#else
constexpr auto methods=std::array{V(999),V(32),V(33),V(34),V(35),V(36),V(37),V(38),V(39),
                                  V(40),V(41),V(42),V(43),V(0),V(16),V(48),V(17),V(18),V(19)};
#endif
struct Stats{
    U blocks=0,total=0,last=0,bytes=0,bulk=0;
    Timing times[methods.size()]{};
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
        U d=runner::expand(h,r);
        if(l>len-used || l+m>cap-pos || !d || d>prior+pos+l)return false;
        plain[i]={l,m,d};
        if(l)std::memcpy(reference+pos,lit+used,l);
        used+=l;pos+=l;
        for(U j=0;j<m;++j,++pos)reference[pos]=pos<d?dst[ptrdiff_t(pos)-d]:reference[pos-d];
    }
    if(len-used>cap-pos)return false;
    if(len-used>=16)stats.bulk+=n;
    if(len>used)std::memcpy(reference+pos,lit+used,len-used);
    pos+=len-used;
    U bytes=writer.write(encoded,tmp,plain,n);
    if(bytes>maxWire)return false;
    for(U j=0;j<methods.size();++j){
        U k=(j+offset+stats.blocks)%methods.size();
        auto p=output+prior;
        std::memset(p,0x99^k,cap);
        auto got=methods[k].second(p,cap,prior,lit,len,bytes,n,stats.times[k]);
        if(got!=pos || std::memcmp(reference,p,pos)){
            fprintf(stderr,"case %u block %u prior %zu got %zu expected %zu\n",k,stats.blocks,prior,got,pos);
            return false;
        }
    }
    ++stats.blocks;stats.total+=n;stats.bytes+=bytes;stats.last=U(prior+pos);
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
    puts("set,frame,packed,blocks,count,bytes,bulk,mode,read,exec");
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        auto z=ref.pack(p,n,packed.data());
        ref.restore(packed.data(),z,p,out.data(),n);
        stats={};offset=i;
        observe(replay);
        trial.restore(packed.data(),z,p,out.data(),n);
        observe(nullptr);
        auto s=stats;
        for(U k=0;k<methods.size();++k)printf("%c,%u,%zu,%u,%u,%u,%u,%u,%llu,%llu\n",
            name[1],i,z,s.blocks,s.total,s.bytes,s.bulk,methods[k].first,s.times[k].read,s.times[k].exec);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
