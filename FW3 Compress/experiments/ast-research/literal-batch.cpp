// Extract each actual coded section and verify every decoder against
// the unmodified 4-round reader. No writer in the timed region.
#include "budget-parse.hpp"
#include "phrase.hpp"
#include <chrono>
using namespace wire;
using U=unsigned;
using Clock=std::chrono::steady_clock;
static wide::Decoder dec;
static Byte expanded[wide::phraseSpace];
struct Part{std::vector<Byte> raw;Input stored;};
#ifdef LITERAL_SPLIT
#include "literal-split.hpp"
#endif
#ifdef LITERAL_EDGE
#include "literal-edge.hpp"
#endif
static size_t run(U mode,Input encoded,size_t& n){
#ifdef LITERAL_CURSOR
#define ARM(M,R,K) case M:return dec.read<R,5,0,K,M/6>(expanded,n,encoded.data(),encoded.size())
#else
#define ARM(M,R,K) case M:return dec.read<R,5,0,K>(expanded,n,encoded.data(),encoded.size())
#endif
    switch(mode){
        ARM(0,4,0);ARM(1,4,1);ARM(2,4,2);
        ARM(3,5,0);ARM(4,5,1);ARM(5,5,2);
#ifdef LITERAL_CURSOR
        ARM(6,4,0);ARM(7,4,1);ARM(8,4,2);
        ARM(9,5,0);ARM(10,5,1);ARM(11,5,2);
        ARM(12,4,0);ARM(13,4,1);ARM(14,4,2);
        ARM(15,5,0);ARM(16,5,1);ARM(17,5,2);
#else
        ARM(6,3,0);ARM(7,3,1);ARM(8,3,2);
#endif
        default:throw std::runtime_error("policy");
    }
#undef ARM
}
static void test(Input data,size_t n,char set,U i){
    auto bytes=data.size();
    auto tag=take(data,10+(data[0]==243?(n+131071)/131072:0)).back();
    if(tag!=238){check(tag==239);return;}
    uint64_t mask;memcpy(&mask,data.data()+data.size()-8,8);
    auto original=data.last(136+std::popcount(mask));
    check(phrase::Book::open(dec,original.data(),U(original.size())));
    data=data.first(data.size()-original.size());
    size_t h=0,crc=0;
    auto state=beginBudget(data.data(),data.size(),&h,&crc);check(state && !crc);endBudget(state);take(data,h);
    size_t total=0,source=original.size();
    std::vector<Part> parts;
    for(bool last=false;!last;){
        auto code=peek(take(data,3),3);last=code&1;
        U kind=(code>>1)&3;check(kind<3);
        auto body=take(data,kind==1?1:code>>3);
        if(kind==2 && body.size()>=3 && (wide::load24(body.data())&WIDE_MARK)==WIDE_MARK){
            size_t len=0;
            auto z=dec.read<4,5>(expanded,len,body.data(),body.size());check(z<body.size());
            parts.push_back({{expanded,expanded+len},body.first(z)});
            source+=z;total+=len;
        }
    }
    check(data.empty() && !parts.empty());
#ifdef LITERAL_SPLIT
    std::vector<std::array<split::Packet,4>> packets(parts.size());
    int64_t prep[4]{};
    for(size_t k=0;k<parts.size();++k){
        auto& x=parts[k];auto& v=packets[k];
        auto start=Clock::now();
        split::Plan plan;plan.parse(x.stored);
        auto setup=Clock::now()-start;
        v[0].data.assign(x.stored.begin(),x.stored.end());
        for(U m=1;m<4;++m){
            auto a=Clock::now();v[m]=split::build(x,plan,m);
            if(m==2){
                if(v[m].bypass)wide::writeSize(v[m].data.data()+1,U(x.raw.size()),true);
                v[m].data.erase(v[m].data.begin());
            }
            prep[m]+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-a+(m==2?Clock::duration{}:setup)).count();
        }
    }
    for(int pass=-1;pass<4;++pass)for(U j=0;j<4;++j){
        U m=(i+pass+1+j)%4;size_t wire=original.size(),bypass=0,runs=0;
        int64_t elapsed=0;
        for(size_t k=0;k<parts.size();++k){
            auto& p=packets[k][m];size_t got=0;
            auto start=Clock::now();
            if(m&1)got=split::restore(p.data);
            else check(dec.read<4,5>(expanded,got,p.data.data(),p.data.size())==p.data.size());
            elapsed+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
            check(got==parts[k].raw.size() && !memcmp(expanded,parts[k].raw.data(),got));
            wire+=p.data.size();bypass+=p.bypass;runs+=p.spans;
        }
        printf("%c,%u,%d,%u,%zu,%zu,%zu,%zu,%zu,%zu,%lld,%lld\n",set,i,pass,m,parts.size(),total,bytes,wire,bypass,runs,(long long)prep[m],(long long)elapsed);
    }
    return;
#endif
#ifdef LITERAL_EDGE
    for(auto& part:parts)literalEdge::inspect(part.stored);
    return;
#endif
#ifdef LITERAL_CURSOR
    constexpr U modes=18;
#else
    constexpr U modes=9;
#endif
    for(int trial=-1;trial<5;++trial)for(U j=0;j<modes;++j){
        U mode=(j+i+trial+1)%modes;
        int64_t elapsed=0;
        for(auto& part:parts){
            size_t got=0;
            auto start=Clock::now();
            size_t used=run(mode,part.stored,got);
            elapsed+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
            check(used==part.stored.size() && got==part.raw.size() && !memcmp(expanded,part.raw.data(),got));
        }
        printf("%c,%u,%d,%u,%zu,%zu,%zu,%zu,%lld\n",set,i,trial,mode,parts.size(),total,bytes,source,(long long)elapsed);
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==3 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter lib(argv[2]);Context ctx(lib);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(lib.lib,name));check(f);f(4);
    }
    Bytes packet(capacity),out(block);
#ifdef LITERAL_SPLIT
    puts("set,frame,trial,mode,parts,expanded,packed,source,bypass,runs,prep,ns");
#elif !defined(LITERAL_EDGE)
    puts("set,frame,trial,mode,parts,expanded,packed,source,ns");
#endif
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        if(name[1]>'2')return;
        auto size=ctx.pack(p,n,packet.data());ctx.restore(packet.data(),size,p,out.data(),n);
        test({(const Byte*)packet.data(),size},n,name[1],i);
    });
#ifdef LITERAL_EDGE
    using namespace literalEdge;
    edges();
    puts("sides,cuts,flips,invalid,synthetic");
    printf("%u,%u,%u,%u,%u\n",sections,cuts,flips,invalid,synthetic);
#endif
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
