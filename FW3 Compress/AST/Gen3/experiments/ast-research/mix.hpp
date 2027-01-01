// Modes 149 and 151 use the same parser. The latter carries an explicit
// wrapper ID and XXH3 of the original block, verified after restoration.
#define XXH_INLINE_ALL
#include <xxhash.h>
#ifdef SEPARATE_SPARSE
#include "sparse-kernel.hpp"
#else
#include "flat.hpp"
#endif
#ifndef MEASURE_STEP
#define MEASURE_STEP(i,action) do {action;} while(false)
#endif
namespace mix {
extern "C" void researchIndexStart(const Byte*,unsigned);
extern "C" void researchIndexEnd();
#ifdef LAB_SEGMENTS
extern "C" void researchSplit(unsigned);
#endif
// The data to hash is the source on encode and the completed destination
// on decode. Each update includes any intervening reconstructed matches.
template<size_t chunk,bool decoding>
struct DigestCopy{
    XXH3_state_t state;
    const Byte* next;
    explicit DigestCopy(const Byte* base):next(base){XXH3_INITSTATE(&state);XXH3_64bits_reset(&state);}
    void include(const Byte* end){
#ifdef LITERAL_TIMING
        meter::Scope s{0};
#endif
        if(next!=end){XXH3_64bits_update(&state,next,size_t(end-next));next=end;}
    }
    void operator()(Byte* dst,const Byte* src,size_t n){
        while(n){
            auto size=chunk?std::min(n,chunk):n;
            std::memcpy(dst,src,size);
            dst+=size;src+=size;n-=size;
            const Byte* end=decoding?dst:src;
            if(size_t(end-next)>=chunk)include(end);
        }
    }
    uint64_t finish(const Byte* end){include(end);return XXH3_64bits_digest(&state);}
};
static size_t pack(ZSTD_CCtx* enc,std::vector<uint32_t>& table,Input src,Output dst,unsigned m,unsigned parser=88,bool compactScratch=false,unsigned partition=0){
    expect(!dst.empty() && src.size()<=limit);
    if(m==42){
        dst[0]=139;
        if(table.size()<(1u<<14))table.resize(1u<<14);
        return 1+islands::pack(139,src,dst.subspan(1),table);
    }
    const bool ahead=(parser>=180 && parser<=203) || parser==205 ||
                     (parser>=215 && parser<=230) || (parser>=235 && parser<=312) || parser==314;
    dst[0]=Byte(m==74?(ahead?175:parser):m);
    checked(ZSTD_CCtx_reset(enc,ZSTD_reset_session_and_parameters));
    auto set=[&](ZSTD_cParameter key,int v){checked(ZSTD_CCtx_setParameter(enc,key,v));};
    set(ZSTD_c_compressionLevel,1);
    if(m!=1){
        set(ZSTD_c_windowLog,22);
        if(partition){
            if(partition<=322)set(ZSTD_c_blockSplitterLevel,partition==318?1:partition-316);
            else if(partition<=325)set(ZSTD_c_maxBlockSize,(partition-322)*32768);
            else set(ZSTD_c_splitAfterSequences,ZSTD_ps_enable);
        }
        const bool privateTable=m==74 && (parser==203 || parser==205 || compactScratch) && src.size()>=(1u<<17);
        set(ZSTD_c_hashLog,privateTable?ZSTD_HASHLOG_MIN:m==77?15:parser==88?16:17);
        if(m==74){
            set(ZSTD_c_literalCompressionMode,ZSTD_lcm_huffman);
            expect(parser==88 || parser==169 || parser==175 || ahead);
            set(ZSTD_c_minMatch,parser==88?5:4);
            set(ZSTD_c_targetLength,parser==88?58:ahead?92+parser-180:80+parser-166);
        }
    }
    const bool indexed=m==74 && parser>=188;
    if(indexed)MEASURE_STEP(4,researchIndexStart(src.data(),parser));
    auto n=ZSTD_compress2(enc,dst.data()+1,dst.size()-1,src.data(),src.size());
    if(indexed)researchIndexEnd();
    return 1+checked(n);
}
template<size_t chunk=0>
static size_t seal(ZSTD_CCtx* enc,std::vector<uint32_t>& table,Input src,Output dst,unsigned parser=88,unsigned flatMode=0,bool parallel=false){
    expect(dst.size()>10);
    dst[0]=151;
#ifdef LAB_SEGMENTS
    if(parser>=327 && parser<=446){
        struct Clear { ~Clear(){researchSplit(0);} } clear;
        researchSplit(parser);
        return seal<chunk>(enc,table,src,dst,316,flatMode,parallel);
    }
#endif
    auto profile=selectProfile(src);
    const unsigned partition=parser>=318 && parser<=326?parser:0;
    const bool compactScratch=parser==316 || parser==317 || partition;
    if((parser>=315 && parser<=317) || partition)parser=285;
    if(parser==313 && profile==74)parser=285;
    if(profile==77 && parser>=253 && parser<=312){
        if(parser>=265)parser=262;
        profile=74;
    }
    if(flatMode && profile==42){
#ifdef SEPARATE_SPARSE
        return sparse_kernel::pack(src,dst,table,flatMode,parallel);
#else
#ifdef RESEARCH_CLUSTER
        if(flatMode==214)switch(flat::clusterMode){
            case 1:return flat::seal<4>(src,dst,table,flatMode,parallel);
            case 13:return flat::seal<4,flat::cluster<true>>(src,dst,table,flatMode,parallel);
            case 18:return flat::seal<4,flat::cluster<false>>(src,dst,table,flatMode,parallel);
        }
#endif
#ifdef LAB_MINI
        if(flatMode==214)switch(flat::activeFormat){
#define MINI_WRITE(i) case i:return flat::seal<i>(src,dst,table,flatMode,parallel)
            MINI_WRITE(1);MINI_WRITE(2);MINI_WRITE(3);MINI_WRITE(4);MINI_WRITE(5);MINI_WRITE(6);
            MINI_WRITE(7);MINI_WRITE(8);MINI_WRITE(9);MINI_WRITE(10);MINI_WRITE(11);MINI_WRITE(12);
#undef MINI_WRITE
        }
#endif
        return flat::seal(src,dst,table,flatMode,parallel);
#endif
    }
    size_t n;
    uint64_t digest;
    if(chunk && profile==42){
        dst[9]=139;
        if(table.size()<(1u<<14))table.resize(1u<<14);
        DigestCopy<chunk,false> stream(src.data());
        n=1+islands::encode<255,14,12,false>(src,dst.subspan(10),table,stream);
        digest=stream.finish(src.data()+src.size());
    }else{
        n=pack(enc,table,src,dst.subspan(9),profile,parser,compactScratch,partition);
        MEASURE_STEP(5,digest=XXH3_64bits(src.data(),src.size()));
    }
    for(unsigned j=0;j<8;++j)dst[j+1]=Byte(digest>>(8*j));
    return n+9;
}
// Consume one complete frame, writing directly to the contiguous output.
// Keep any history in place until the frame ends. Never accept a prefix.
template<size_t interval>
static uint64_t restoreFrame(ZSTD_DCtx* dec,Input frame,Output dst){
    checked(ZSTD_decompressBegin(dec));
    DigestCopy<interval,true> digest(dst.data());
    size_t done=0,hashed=0;
    while(auto need=checked(ZSTD_nextSrcSizeToDecompress(dec))){
        expect(need<=frame.size());
        const auto n=checked(ZSTD_decompressContinue(dec,dst.data()+done,dst.size()-done,frame.data(),need));
        expect(n<=dst.size()-done);
        done+=n;
        frame=frame.subspan(need);
        if constexpr(interval>0){
            if(done-hashed>=interval){
                digest.include(dst.data()+done);
                hashed=done;
            }
        }
    }
    expect(frame.empty() && done==dst.size());
    if constexpr(interval==0)return XXH3_64bits(dst.data(),done);
    return digest.finish(dst.data()+done);
}
template<size_t chunk=0>
static void open(ZSTD_DCtx* dec,Input src,Output dst,unsigned tune=0){
    expect(src.size()>10 && src[0]==151 && dst.size()<=limit);
    uint64_t digest;
    if(tune>=231 && tune<=233 && (src[9]==77 || src[9]==175)){
        const auto frame=src.subspan(10);
        if(tune==231)digest=restoreFrame<0>(dec,frame,dst);
        else if(tune==232)digest=restoreFrame<131072>(dec,frame,dst);
        else digest=restoreFrame<524288>(dec,frame,dst);
    }else if(chunk && src[9]==139){
        DigestCopy<chunk,true> stream(dst.data());
        islands::decode(src.subspan(10),dst,stream);
        digest=stream.finish(dst.data()+dst.size());
    }else{
        if(src[9]==139)islands::decode(src.subspan(10),dst);
        else{
            expect(src[9]==1 || src[9]==77 || src[9]==88 || src[9]==169 || src[9]==175);
            expect(checked(ZSTD_decompressDCtx(dec,dst.data(),dst.size(),src.data()+10,src.size()-10))==dst.size());
        }
        MEASURE_STEP(6,digest=XXH3_64bits(dst.data(),dst.size()));
    }
    uint64_t expected=0;
    for(unsigned j=0;j<8;++j)expected|=uint64_t(src[j+1])<<(8*j);
    expect(digest==expected);
}
}
