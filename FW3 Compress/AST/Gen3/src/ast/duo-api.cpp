// The build generates the 1989 encoder and decoder together. Keep the
// application ABI independent of the research adapter's C++ signatures.
#include "duo-gate.cpp"
namespace {
void selectDuo(){
    setDuo(4);
    setDuoKernel(4);
    setLiteral(5);
    flat::setCluster(18);
}
}
extern "C" {
FWEXPORT char* AstCreate() noexcept {
    try {return ai(limit,0,0);}catch(...){return nullptr;}
}
FWEXPORT void AstDestroy(char* p) noexcept { af(p); }
FWEXPORT size_t AstPack(char* p,const Byte* src,size_t n,Byte* dest,size_t cap) noexcept {
    if(!p || !src || !dest || !n || n>limit || cap<limit+limit/8)return 0;
    try{
        selectDuo();
        codec_options_t opt{p};
        auto z=ac((char*)src,n,(char*)dest,cap,&opt);
        return z>10 && size_t(z)<=cap?size_t(z):0;
    }catch(...){return 0;}
}
FWEXPORT size_t AstUnpack(char* p,const Byte* src,size_t n,Byte* dest,size_t cap) noexcept {
    if(!p || !src || !dest || !cap || cap>limit || n<11 || n>limit+limit/8)return 0;
    if(src[0]!=151 && src[0]!=243)return 0;
    const bool mapped=src[0]==243;
    const size_t at=9+(mapped?targets::mapBytes(466,cap):0);
    if(at>=n)return 0;
    auto tag=src[at];
    if(tag==139 || tag==244){
        if(mapped || n<13)return 0;
    }else{
        if(tag!=fixedTag && tag!=fixedTag+1 && tag!=175)return 0;
        ZSTD_frameHeader h{};
        if(ZSTD_getFrameHeader(&h,src+at+1,n-at-1)!=0 || h.frameType!=ZSTD_frame ||
           h.dictID || h.checksumFlag || h.windowSize>limit || h.frameContentSize!=cap)return 0;
    }
    try{
        selectDuo();
        codec_options_t opt{p};
        return ad((char*)src,n,(char*)dest,cap,&opt)==int64_t(cap)?cap:0;
    }catch(...){return 0;}
}
}
extern "C" FWEXPORT size_t AstPackOwned(char* p,Byte* src,size_t n,Byte* dest,size_t cap) noexcept {
    filtered::exclusive=src;
    filtered::exclusiveSize=n;
    auto result=AstPack(p,src,n,dest,cap);
    filtered::exclusive=nullptr;
    filtered::exclusiveSize=0;
    return result;
}
