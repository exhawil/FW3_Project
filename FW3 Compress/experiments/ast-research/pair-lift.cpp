// Reversible odd/even coupling. No prediction depends on a previous block.
#define STREAM_LIBRARY
#include "pair-stream.cpp"
namespace {
constexpr unsigned maxSteps=8;
constexpr size_t maxHeader=1+2*maxSteps*(3+2*256);
alignas(64) static Byte nextMap[65536+4],backMap[65536+4],model[maxHeader];
static unsigned layers;
static unsigned steps;
static bool wide;
#include "lift-core.hpp"
struct Lift:Runner{
    using Direct=void(*)(void(*)(Byte*,size_t));
    Direct direct=nullptr;
    static void inplace(Byte* p,size_t n){
        if(layers==2 && n)applyPairs(p+1,p+1,n-1,backMap);
        applyPairs(p,p,n,mapB);
    }
    Bytes output=Bytes(capacity+maxHeader);
    explicit Lift(wchar_t** argv):Runner(argv){verifyLift();}
    Result run(char* src,size_t n,unsigned m){
        if(!m)return Runner::run(src,n,0);
        auto t=Clock::now();
        layers=0;policy=m;seen=0;waiting=true;header=1;model[0]=0;
        hook(lift);
        auto payload=output.data()+maxHeader;
        auto bytes=active.pack(src,n,payload);
        hook(nullptr);
        check(!failed && header<=maxHeader);
        auto frame=payload-header;
        std::memcpy(frame,model,header);
        auto encTime=us(Clock::now()-t);
        if(header==1)check(control==bytes && !std::memcmp(payload,base.data(),bytes));
        std::fill_n(raw.data(),n,char(0xcd));splitBlocks=0;
        t=Clock::now();
        const auto length=bytes+header;
        auto offset=parse((Byte*)frame,length);
        check(offset<length);
        if(layers){lane(undo);if(direct)direct(inplace);}
        auto got=l.decode(frame+offset,length-offset,raw.data(),n,&active.opt);
        if(layers){lane(nullptr);if(direct)direct(nullptr);}
        auto decTime=us(Clock::now()-t);
        check(offset==header && got==int64_t(n) && !std::memcmp(src,raw.data(),n));
        return {length,offset,Byte(frame[0]),seen,splitBlocks,encTime,decTime};
    }
};
}
#ifndef LIFT_LIBRARY
int wmain(int argc,wchar_t**argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Lift bench(argv);
    puts("set,frame,raw,mode,used,seen,packed,prefix,splits,encode_us,decode_us");
    visitFrames(argv[1],[&](const char* group,unsigned id,char* src,size_t n){
        for(unsigned j=0;j<=4;++j){
            unsigned m=j?1+(id+j-1)%4:0;
            auto r=bench.run(src,n,m);
            printf("%s,%u,%zu,%u,%u,%u,%zu,%zu,%u,%.2f,%.2f\n",group,id,n,m,r.used,r.nlit,r.size,r.pre,r.split,r.encTime,r.decTime);
        }
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
#endif
