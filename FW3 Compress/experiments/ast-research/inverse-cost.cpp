#define LIFT_LIBRARY
#include "pair-lift.cpp"
#include "wave-input.hpp"
namespace {
#include "inverse-pairs.hpp"
struct Slice{size_t at,n,k;};
static std::vector<Slice> slices;
static Bytes literalInput(block),gold(block),literalOutput(block),halfway(block);
static size_t used;
static Byte* record(const Byte* a,size_t n,const Byte* b,size_t k)noexcept{
    if(used+n+k>block || n+k>maxLit || slices.size()>=slices.capacity())return nullptr;
    slices.push_back({used,n,k});
    std::memcpy(literalInput.data()+used,a,n);
    if(k)std::memcpy(literalInput.data()+used+n,b,k);
    auto result=undo(a,n,b,k);
    std::memcpy(gold.data()+used,result,n+k);
    used+=n+k;
    return result;
}
static void replay(unsigned m){
    for(auto [at,n,k]:slices){
        auto a=(Byte*)literalInput.data()+at, out=(Byte*)literalOutput.data()+at;
        n+=k;
        if(m==0)std::memcpy(out,a,n);
        if(m==1 && n){out[0]=a[0];applyPairs(out+1,a+1,n-1,backMap);}
        if(m==2)applyPairs(out,(Byte*)halfway.data()+at,n,mapB);
        if(m==3)std::memcpy(out,undo(a,n-k,a+n-k,k),n);
        if(m==4)tiled<maxLit>(out,a,n);
        if(m==5)together(out,a,n);
        if(m==6)tiled<1024>(out,a,n);
        if(m==7)tiled<8192>(out,a,n);
        if(m==8)tiled<maxLit>(out,out,n);
        if(m==9)together(out,out,n);
    }
}
}
int wmain(int argc,wchar_t**argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    wide=true;Lift bench(argv);checkKernels();
    Bytes data(610000000);load(data,argv[1],false);
    slices.reserve(512);
    puts("frame,raw,packed,prefix,layers,blocks,splits,literals,trial,mode,elapsed_us");
    for(unsigned i=0;i<146;++i){
        auto src=data.data()+block*i;
        auto n=std::min(block,data.size()-block*i);
        bench.run(src,n,0);
        auto result=bench.run(src,n,4);
        auto h=bench.output.data()+maxHeader-result.pre;
        slices.clear();used=0;splitBlocks=0;
        if(layers)bench.lane(record);
        bench.active.restore(h+result.pre,result.size-result.pre,src,bench.raw.data(),n);
        bench.lane(nullptr);
        auto splits=splitBlocks;
        if(layers==2){
            replay(1);halfway=literalOutput;replay(2);check(!std::memcmp(literalOutput.data(),gold.data(),used));
        }
        for(int t=-1;t<7;++t)for(unsigned j=0;j<11;++j){
            auto m=(j+i+3*(t+1))%11;
            if(layers!=2 && m!=10)continue;
            if(m==8 || m==9)std::memcpy(literalOutput.data(),literalInput.data(),used);
            else if(m!=10)std::memset(literalOutput.data(),0xcd,used);
            auto start=Clock::now();
            if(m==10){check(parse((Byte*)h,result.size)==result.pre);}
            else replay(m);
            auto elapsed=us(Clock::now()-start);
            if(m!=10)check(!std::memcmp(literalOutput.data(),m==0?literalInput.data():m==1?halfway.data():gold.data(),used));
            printf("%u,%zu,%zu,%zu,%u,%zu,%u,%zu,%d,%u,%.3f\n",i,n,result.size,result.pre,layers,slices.size(),splits,used,t,m,elapsed);
        }
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
