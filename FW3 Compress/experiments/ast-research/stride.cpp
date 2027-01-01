// Reconstruct the accepted phrase sections of 1732, with separate clocks.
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
static Byte expanded[wide::limit*3+4],coded[wide::limit+3],dictionary[200];
struct Part{std::vector<Byte> raw;Input stored;};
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
#define STRIDE_MODES 1
#endif
    for(int trial=-1;trial<3;++trial)for(U j=0;j<STRIDE_MODES;++j){
        U mode=(j+i+trial+1)%STRIDE_MODES;
#ifdef SAMPLE_TICKS
        std::memset(meter::stats,0,sizeof meter::stats);
        auto mark=meter::now();
        auto lap=[&](U k){auto x=meter::now();meter::stats[k]+=x-mark;mark=x;};
#else
        auto lap=[](U){};
#endif
        auto start=Clock::now();
        model.clear();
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
        double encode=0,decode=0;
        size_t wire=dict;
        for(auto& part:parts){
            auto p=part.raw.data();
            size_t len=part.raw.size();
            auto a=Clock::now();
            auto write=[&]<U k>(){
#ifdef STRIDE_DIRECT
                auto scan=[](auto... args){return fast.scanWords(args...);};
                return enc.write<3,false,5,2,k==1>(coded,sizeof coded,p,len,nullptr,scan);
#elif defined(STRIDE_TRAIN)
                auto scan=[](auto... args){return fast.scanWords(args...);};
                return enc.write<3,false,5,2>(coded,sizeof coded,p,len,nullptr,scan);
#elif defined(STRIDE_BITS)
                auto scan=[](auto... args){return fast.scanWords(args...);};
                return enc.write<3,false,k==0?5:k==1?8:k==2?9:11,2>(coded,sizeof coded,p,len,nullptr,scan);
#elif defined(STRIDE_TREE)
                auto scan=[](auto... args){return fast.scanWords(args...);};
                return enc.write<3,false,5,k>(coded,sizeof coded,p,len,nullptr,scan);
#else
                auto scan=[](auto... args){return fast.scanWords<k>(args...);};
                return enc.write<3,false,5>(coded,sizeof coded,p,len,nullptr,scan);
#endif
            };
            size_t z=0;
            switch(mode){
#define CASE(K) case K:z=write.template operator()<K>();break
                CASE(0);CASE(1);CASE(2);CASE(3);CASE(4);CASE(5);CASE(6);CASE(7);
#undef CASE
            }
            auto b=Clock::now();size_t got=0;
            check(z==part.stored.size() && !memcmp(coded,part.stored.data(),z));
            auto c=Clock::now();
            auto used=dec.read<4,5>(expanded,got,coded,z);
            auto d=Clock::now();
            check(used==z && got==len && !memcmp(p,expanded,len));
            encode+=us(b-a);decode+=us(d-c);wire+=z;
        }
        fast.set(book,false);
        check(wire==source);
        printf("%c,%u,%d,%u,%zu,%zu,%zu,%zu,%u,%.3f,%.3f,%.3f",
            set,i,trial,mode,parts.size(),total,bytes,source,dict,train,encode,decode);
#ifdef SAMPLE_TICKS
        for(U k:{0,1,2,8,3,4,5,6,7,11})printf(",%llu",meter::stats[k]);
#endif
        puts("");
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==3 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter lib(argv[2]);Context ctx(lib);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(lib.lib,name));check(f);f(4);
    }
    Bytes packet(capacity),out(block);
    puts("set,frame,trial,mode,parts,raw,packed,source,dict,train,encode,decode"
#ifdef SAMPLE_TICKS
    ",sample,rank,follow,extend,scan,tree,bits,open,unpack,tokens"
#endif
    );
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        if(name[1]>'2')return;
        auto size=ctx.pack(p,n,packet.data());ctx.restore(packet.data(),size,p,out.data(),n);
        test({(const Byte*)packet.data(),size},n,name[1],i);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
