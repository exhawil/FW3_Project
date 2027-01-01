// Replay the 1929 writer with the actual histogram and codes.
#include "budget-parse.hpp"
#ifdef SAMPLE_TICKS
#include <intrin.h>
#define DUO_CLOCK
namespace meter {
    static uint64_t stats[16];
    static inline uint64_t now(){_mm_lfence();return __rdtsc();}
}
#endif
#include "phrase-scan.hpp"
#ifdef PLAN_GRID
#include "literal-frame.hpp"
#endif
#include <chrono>
using namespace wire;
using U=unsigned;
using Clock=std::chrono::steady_clock;
static double us(Clock::duration t){return std::chrono::duration<double,std::micro>(t).count();}
static residual::Model model;
static phrase::Follow follow;
static phrase::Book book;
static phrase::Fast fast;
static wide::Encoder enc;
static wide::Decoder dec;
static Byte expanded[wide::phraseSpace],coded[wide::limit+64],dictionary[200];
struct Part{std::vector<Byte> raw;Input stored;};
#include "literal-split.hpp"
#ifdef LITERAL_MALFORMED
#include "literal-malformed.hpp"
#endif
template<class F>static void sample(const std::vector<Part>& parts,F f){
    for(auto& part:parts){
        auto p=part.raw.data();
        U n=U(part.raw.size()),wanted=std::clamp(n/16,512u,4096u);
        if(wanted>=n)f(p,n);
        else for(U j=0;j<8;++j)f(p+((2*j+1)*n-wanted)/16,wanted/8);
    }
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
#ifndef STRIDE_MODES
#define STRIDE_MODES 5
#endif
    for(int trial=-1;trial<5;++trial)for(U j=0;j<STRIDE_MODES;++j){
        U mode=(j+i+trial+1)%STRIDE_MODES;
#ifdef PLAN_RACE
        if(trial!=0 || mode!=5)continue;
        wide::raceSet=set-'0';wide::raceFrame=i;
#endif
#ifdef PLAN_GRID
#ifdef PLAN_PILOT
        mode=mode?mode+7:5;
#else
        mode+=4;
#endif
#endif
#ifdef PLAN_CLOCK
        wide::measured={};
#endif
#ifdef LITERAL_MALFORMED
        if(trial!=0 || mode<2)continue;
#ifdef LITERAL_ALIAS
#ifdef LITERAL_TRIAL
        if(mode!=LITERAL_TRIAL)continue;
#else
        if(mode!=4)continue;
#endif
#endif
#endif
#ifdef SAMPLE_TICKS
        std::memset(meter::stats,0,sizeof meter::stats);
        auto mark=meter::now();
        auto lap=[&](U k){auto x=meter::now();meter::stats[k]+=x-mark;mark=x;};
#else
        auto lap=[](U){};
#endif
        auto start=Clock::now();
        model.clear();
#ifdef LITERAL_MARK
        sample(parts,[](auto p,U n){model.edges(p,n);});
        model.singles();
        model.finish<5,true>(book.index,book.prefix);
#else
#ifdef STRIDE_TRAIN
        if(mode&1){
            sample(parts,[](auto p,U n){model.edges(p,n);});
            model.singles();
        }else
#endif
        sample(parts,[](auto p,U n){model.append(p,n);});
        lap(0);
#ifdef STRIDE_TRAIN
        if(mode&2)model.finish<5,true>(book.index,book.prefix);
        else
#endif
        model.finish<5>(book.index,book.prefix);
#endif
        lap(1);
        follow.clear();
        sample(parts,[](auto p,U n){follow.append<true>(p,n,book.index);});
        lap(2);
        follow.finish(model,book,100);
        fast.set(book,true);
        U dict=book.save(dictionary);
        lap(8);
        auto train=us(Clock::now()-start);
        check(dict==original.size() && !memcmp(dictionary,original.data(),dict));
        check(phrase::Book::open(dec,dictionary,dict));
        double encode=0,decode=0;
        size_t wire=dict;U mixed=0;
        for(auto& part:parts){
            auto p=part.raw.data();
            size_t len=part.raw.size();
            auto a=Clock::now();
#ifdef LITERAL_MARK
            U tag=0;
#else
            U tag=mode>=2;
#endif
            if(tag)coded[0]=0;
            auto scan=[](auto... args){return fast.scanWords(args...);};
#ifdef LITERAL_LAZY
            const wide::Plan plan{nullptr,mode,book.mask};
#else
            const wide::Plan plan{dec.atom,mode};
#endif
            size_t z=enc.write<3,false,5,2,true>(coded+tag,sizeof coded-tag,p,len,nullptr,scan,plan);
            auto b=Clock::now();
            check(z<=sizeof coded-tag);z+=tag;
#ifdef LITERAL_ALIAS
            probe::alias(part.raw,{coded,z},[&](Byte* d,size_t cap,const Byte* source){
                return enc.write<3,false,5,2,true>(d,cap,source,len,nullptr,scan,plan);
            });
#endif
            if(!mode)check(z==part.stored.size() && !memcmp(coded,part.stored.data(),z));
#ifdef LITERAL_MARK
            if(mode>=2 && split::mixed({coded,z})){
                ++mixed;
#ifdef LITERAL_MALFORMED
                probe::inspect({coded,z},part.raw);
#endif
            }
#else
            if(tag && coded[0]==2)++mixed;
#endif
            auto c=Clock::now();
            size_t got=0;
#ifdef PLAN_GRID
            check(wide::readPlanned(dec,expanded,got,coded,z)==z);
#else
            if(mode>=2)got=split::restore({coded,z});
            else check(dec.read<4,5>(expanded,got,coded,z)==z);
#endif
            auto d=Clock::now();
            check(got==len && !memcmp(p,expanded,len));
            encode+=us(b-a);decode+=us(d-c);wire+=z;
        }
        fast.set(book,false);
#ifdef PLAN_RACE
        continue;
#endif
#ifdef LITERAL_MALFORMED
        continue;
#endif
        if(!mode)check(wire==source);
        printf("%c,%u,%d,%u,%zu,%zu,%zu,%zu,%zu,%u,%.3f,%.3f,%.3f",
            set,i,trial,mode,parts.size(),total,bytes,source,wire,mixed,train,encode,decode);
#ifdef PLAN_CLOCK
        auto& v=wide::measured;
        for(auto k:{v.calls,v.bytes,v.tokens,v.groups,v.table,v.walk,v.back,v.emit,v.skipped,v.removed,v.records})
            printf(",%llu",static_cast<unsigned long long>(k));
#endif
        puts("");
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc>=3 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter lib(argv[2]);Context ctx(lib);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(lib.lib,name));check(f);f(4);
    }
    Bytes packet(capacity),out(block);
#ifdef PLAN_RACE
    puts("set,frame,part,trial,mode,bytes,tokens,prefix,residue,kept,ticks");
#elif !defined(LITERAL_MALFORMED)
    puts("set,frame,trial,mode,parts,expanded,packed,source,wire,mixed,train,encode,decode"
#ifdef PLAN_CLOCK
    ",calls,bytes,tokens,groups,table,walk,back,emit,skipped,removed,records"
#endif
    );
#endif
    if(argc>3){
        Bytes raw(block);
        for(int j=3;j<argc;++j){
            std::ifstream f(argv[j],std::ios::binary|std::ios::ate);
            check(bool(f));auto n=size_t(f.tellg());f.seekg(0);
            check(n && n<=block && f.read(raw.data(),n));
            auto size=ctx.pack(raw.data(),n,packet.data());
            ctx.restore(packet.data(),size,raw.data(),out.data(),n);
            size_t off=9+(Byte(packet[0])==243?(n+131071)/131072:0);
            if(size>off && Byte(packet[off])==238)test({(const Byte*)packet.data(),size},n,'3',j-3);
            else printf("3,%d,-2,0,0,0,%zu,0,0,0,0,0,0\n",j-3,size);
        }
        return 0;
    }
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        if(name[1]>'2')return;
        auto size=ctx.pack(p,n,packet.data());ctx.restore(packet.data(),size,p,out.data(),n);
        test({(const Byte*)packet.data(),size},n,name[1],i);
    });
#ifdef LITERAL_MALFORMED
#ifdef LITERAL_ALIAS
    puts("sections,aliased,valid,truncated,damaged,overlap");
    printf("%u,%u,",probe::sections,probe::aliased);
#else
    puts("valid,truncated,damaged,overlap");
#endif
    printf("%u,%u,%u,%u\n",probe::valid,probe::truncated,probe::damaged,probe::overlap);
#endif
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
