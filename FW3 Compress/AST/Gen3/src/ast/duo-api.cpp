// The build generates the 1989 encoder and decoder together. Keep the
// application ABI independent of the research adapter's C++ signatures.
#include "duo-gate.cpp"
namespace {
using namespace islands976;
static constexpr size_t directHeader=25;
__declspec(noinline) static size_t direct976(const Byte* p,size_t n,Byte* out){
    if(n<131072)return 0;
    auto base=word(p);
    W mask=0;
    for(unsigned j=1;j<=24;j++)mask|=word(p+j*8)^base;
    if(std::popcount(mask)>60 || std::popcount(mask)<36)return 0;
    // Reject slow-changing records or repeated sample words before doing a full scan.
    unsigned changes=0;
    W seen[16]{};
    unsigned unique=0;
    for(unsigned k=0;k<8;++k){
        const Byte* q=p+(((n-256)*k/7)&~size_t(7));
        W prev=word(q);
        mask|=prev^base;
        for(unsigned j=1;j<32;++j){
            W v=word(q+j*8);mask|=v^base;
            changes+=std::popcount(v^prev);prev=v;
            auto x=(v*0x9e3779b97f4a7c15ull)>>54;
            W bit=W(1)<<(x&63);
            unique+=!(seen[x>>6]&bit);
            seen[x>>6]|=bit;
        }
    }
    unsigned bits=std::popcount(mask);
    if(bits>60 || changes<112*bits || changes>136*bits || unique<200)return 0;
    base&=~mask;
    mix::DigestCopy<32768,false> digest(p);
    auto dst=out+directHeader;
    alignas(64) uint32_t sampled[4096]{};
    unsigned used=0,repeats=0;
    unsigned pick=0,best=0;
    for(unsigned k=0;k<8;k++){
        unsigned w=std::popcount(unsigned(mask>>(8*k))&255);
        if(w>best){pick=k;best=w;}
    }
    unsigned lanes=0;
    for(unsigned k=0;k<8;k++){
        if(!(((mask>>(k*8))^(mask>>(pick*8)))&255) &&
           !(((base>>(k*8))^(base>>(pick*8)))&255))lanes|=1u<<k;
    }
    lanes*=0x01010101u;
    auto target=_mm256_set1_epi8(char(p[pick]));
    const auto constBits=_mm256_set1_epi64x(~mask),expected=_mm256_set1_epi64x(base);
    for(size_t i=0;i+chunk<=n;i+=chunk){
        auto mismatch=_mm256_setzero_si256();
        for(size_t off=0;off<chunk;off+=32){
            auto ptr=p+i+off;
            auto q=_mm256_loadu_si256((const __m256i*)ptr);
            mismatch=_mm256_or_si256(mismatch,_mm256_xor_si256(q,expected));
            unsigned todo=_mm256_movemask_epi8(_mm256_cmpeq_epi8(q,target))&lanes;
            while(todo){
                unsigned off976=std::countr_zero(todo);
                auto match=ptr+off976;
                if(size_t(p+n-match)<8)break;
                W h=word(match)*0x9e3779b97f4a7c15ull;
                auto& slot=sampled[h>>52];
                uint32_t tag=uint32_t(h>>15)|1;
                if(slot==tag && ++repeats>=2)return 0;
                slot=tag;if(++used>n/24)return 0;todo&=todo-1;
            }
        }
        if(!_mm256_testz_si256(mismatch,constBits))return 0;
        crush(dst,p+i,mask,bits);dst+=64*bits;
        if((i+chunk)%32768==0)digest.include(p+i+chunk);
    }
    if(used<n/4096)return 0;
    auto tail=n%chunk;
    if(tail)std::memcpy(dst,p+n-tail,tail);
    out[0]=152;
    put(out+1,digest.finish(p+n));put(out+9,mask);put(out+17,base);
    return size_t(dst-out)+tail;
}

__declspec(noinline) static size_t step992(const Byte* p,size_t n,Byte* out){
    W a=0,b=0,c=0,mask=0;
    for(unsigned k=0;k<8;k++){
        W quiet=~group990(p+(((n-64)*k/7)&~size_t(7)));
        c|=b&quiet;b|=a&quiet;a|=quiet;
    }
    mask=~c;
    unsigned bits=std::popcount(mask);
    if(bits<36 || bits>60)return 0;
    unsigned changes=0,flips=0;W varied=0;
    for(unsigned k=0;k<8;k++){
        auto q=p+(((n-256)*k/7)&~size_t(7));
        W prev=word(q);
        for(unsigned j=1;j<32;j++){
            W v=word(q+8*j),diff=v^prev;
            changes+=std::popcount(diff&mask);
            flips+=(diff&~mask)!=0;
            prev=v;varied|=diff;
        }
    }
    if(flips>48 || !(varied&~mask) || changes<112*bits || changes>136*bits)return 0;
    // retest all phases, the sparse part of the word is not fixed
    W base=0;
    unsigned nb=(71-bits)>>3;
    mix::DigestCopy<32768,false> digest(p);
    auto dst=out+17;
    alignas(64) uint32_t sampled[4096]{};
    unsigned used=0,repeats=0;
    unsigned pick=0,best=0;
    for(unsigned k=0;k<8;k++){
        unsigned w=std::popcount(unsigned(mask>>(8*k))&255);
        if(w>best){pick=k;best=w;}
    }
    unsigned lanes=0;
    for(unsigned k=0;k<8;k++){
        if(!(((mask>>(k*8))^(mask>>(pick*8)))&255) &&
           !(((base>>(k*8))^(base>>(pick*8)))&255))lanes|=1u<<k;
    }
    lanes*=0x01010101u;
    auto target=_mm256_set1_epi8(char(p[pick]));

    lanes=~0u;
    auto sparse=_mm256_set1_epi64x(~mask);
    for(size_t i=0;i+chunk<=n;i+=chunk){
        auto start=dst;
        dst+=bits*64;
        for(unsigned half=0;half<2;half++){
            auto seg=p+i+half*2048;
            auto count=dst++;
            unsigned num=0;
            auto event=[&](unsigned row){
                auto v=_pext_u64(word(seg+row*8),~mask);
                *dst++=Byte(row);
                std::memcpy(dst,&v,nb);dst+=nb;++num;
            };
            event(0);
            for(unsigned j=0;j<2048;j+=32){
                auto ptr=seg+j;
                auto q=_mm256_loadu_si256((const __m256i*)ptr);
            unsigned todo=_mm256_movemask_epi8(_mm256_cmpeq_epi8(q,target))&lanes;
            while(todo){
                unsigned off976=std::countr_zero(todo);
                auto match=ptr+off976;
                if(size_t(p+n-match)<8)break;
                W h=word(match)*0x9e3779b97f4a7c15ull;
                auto& slot=sampled[h>>52];
                uint32_t tag=uint32_t(h>>15)|1;
                if(slot==tag && ++repeats>=2)return 0;
                slot=tag;if(++used>n/24)return 0;todo&=todo-1;
            }

                auto prev=j?_mm256_loadu_si256((const __m256i*)(ptr-8)):_mm256_permute4x64_epi64(q,0x90);
                auto diff=_mm256_and_si256(_mm256_xor_si256(q,prev),sparse);
                unsigned events=15u^_mm256_movemask_pd(_mm256_castsi256_pd(_mm256_cmpeq_epi64(diff,_mm256_setzero_si256())));
                while(events){
                    if(num>=64)return 0;
                    event((j>>3)+std::countr_zero(events));events&=events-1;
                }
            }
            *count=Byte(num);
        }
        if(dst-start>=chunk)return 0;
        crush(start,p+i,mask,bits);
        if((i+chunk)%32768==0)digest.include(p+i+chunk);
    }
    if(used<n/4096)return 0;
    auto tail=n%chunk;
    if(tail)std::memcpy(dst,p+n-tail,tail);
    out[0]=153;
    put(out+1,digest.finish(p+n));put(out+9,mask);
    return size_t(dst-out)+tail;
}
__declspec(noinline) static size_t read992(const Byte* p,size_t bytes,Byte* out,size_t n){
    if(n<131072 || bytes<17 || bytes>=n)return 0;
    W mask=word(p+9);
    unsigned bits=std::popcount(mask);
    if(bits<36 || bits>60)return 0;
    unsigned nb=(71-bits)>>3;
    size_t pos=17;
    mix::DigestCopy<32768,true> digest(out);
    for(size_t i=0;i+chunk<=n;i+=chunk){
        size_t first=pos;
        if(bytes-pos<bits*64)return 0;
        expand(out+i,p+pos,mask,0,bits);
        pos+=bits*64;
        for(unsigned half=0;half<2;half++){
            if(pos>=bytes)return 0;
            unsigned num=p[pos++];
            if(!num || num>64 || bytes-pos<num*(1+nb) || p[pos]!=0)return 0;
            auto seg=out+i+half*2048;
            for(unsigned j=0;j<num;j++){
                unsigned row=p[pos++];
                W x=0;std::memcpy(&x,p+pos,nb);pos+=nb;
                if(x>>(64-bits))return 0;
                W state=_pdep_u64(x,~mask);
                unsigned end=j+1<num?p[pos]:256;
                if(end<=row)return 0;
                auto base=_mm256_set1_epi64x(state);
                for(;row+4<=end;row+=4){
                    auto ptr=(__m256i*)(seg+8*row);
                    _mm256_storeu_si256(ptr,_mm256_or_si256(_mm256_loadu_si256(ptr),base));
                }
                for(;row<end;row++)put(seg+8*row,word(seg+8*row)|state);
            }
        }
        if(pos-first>=chunk)return 0;
        if((i+chunk)%32768==0)digest.include(out+i+chunk);
    }
    auto tail=n%chunk;
    if(bytes-pos!=tail)return 0;
    if(tail)std::memcpy(out+n-tail,p+pos,tail);
    return word(p+1)==digest.finish(out+n)?n:0;
}
__declspec(noinline) static size_t open976(const Byte* p,size_t bytes,Byte* out,size_t n){
    if(n<131072 || bytes<directHeader)return 0;
    W mask=word(p+9),base=word(p+17);
    unsigned bits=std::popcount(mask);
    if(bits<36 || bits>60 || (mask&base) || bytes!=directHeader+(n/chunk)*64*bits+(n%chunk))return 0;
    auto data=p+directHeader;
    mix::DigestCopy<32768,true> digest(out);
    for(size_t i=0;i+chunk<=n;i+=chunk){
        expand(out+i,data,mask,base,bits);data+=64*bits;
        if((i+chunk)%32768==0)digest.include(out+i+chunk);
    }
    if(n%chunk)std::memcpy(out+n-n%chunk,data,n%chunk);
    return word(p+1)==digest.finish(out+n)?n:0;
}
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
        triples::changed=false;
        if(n>=131072)if(auto len=direct976(src,n,dest))return len;
        if(n>=131072)if(auto len=step992(src,n,dest))return len;
        auto z=ac((char*)src,n,(char*)dest,cap,&opt);
        if(z>10 && triples::changed){
            if(dest[0]!=243)return 0;
            dest[0]=130;
        }
        return z>10 && size_t(z)<=cap?size_t(z):0;
    }catch(...){return 0;}
}
FWEXPORT size_t AstUnpack(char* p,const Byte* src,size_t n,Byte* dest,size_t cap) noexcept {
    if(!p || !src || !dest || !cap || cap>limit || n<11 || n>limit+limit/8)return 0;
    if(src[0]==153)return read992(src,n,dest,cap);
    if(src[0]==152)return open976(src,n,dest,cap);
    triples::active=src[0]==130;
    if(src[0]!=151 && src[0]!=243 && !triples::active)return 0;
    const bool mapped=src[0]!=151;
    const size_t at=9+(mapped?targets::mapBytes(466,cap):0);
    if(at>=n)return 0;
    auto tag=src[at];
    if(tag==139 || tag==244){
        if(mapped || n<13)return 0;
    }else{
        if(tag==1){
            // stockProfile emits a single plain frame only below 4 KiB.
            if(mapped || cap>=4096 || ZSTD_findFrameCompressedSize(src+10,n-10)!=n-10)return 0;
        }else if(tag!=fixedTag && tag!=fixedTag+1 && tag!=175)return 0;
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

extern "C" bool commandGrouping(bool);
extern "C" FWEXPORT size_t AstUnpackParallel(char* p,const Byte* src,size_t n,Byte* dest,size_t cap) noexcept {
    const bool old=commandGrouping(true);
    auto result=AstUnpack(p,src,n,dest,cap);
    commandGrouping(old);
    return result;
}
