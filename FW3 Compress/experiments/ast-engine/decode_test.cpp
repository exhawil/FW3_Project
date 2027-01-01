// Compare two x64 block decoders with the same engine, CPU features and frames.
#include "engine.hpp"
#include "avx_support.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <random>

#include <vector>
extern "C" {
#define ZSTD_STATIC_LINKING_ONLY
#include "../zstd.h"
#include "zstd_decompress_block.h"
#include "../zstd_errors.h"
decltype(ZSTD_decompressBlock_internal) ast_avx_ZSTD_decompressBlock_internal;
decltype(ZSTD_decompressBlock_internal) ast_ref_ZSTD_decompressBlock_internal;
}
using namespace fw3::ast::engine;
using Buffer=std::vector<Byte>;
static bool candidate;
static size_t calls;
extern "C" size_t ast_dispatch_block(ZSTD_DCtx* ctx,void* out,size_t capacity,
                                    const void* src,size_t size,streaming_operation mode) {
    ++calls;
    const auto fn=candidate?ast_avx_ZSTD_decompressBlock_internal:ast_ref_ZSTD_decompressBlock_internal;
    return fn(ctx,out,capacity,src,size,mode);
}
// Force the first copy to start in the external dictionary. A positive
// overrun continues in the output prefix, sometimes with overlapping copies.
static unsigned dictionaryEdges(ZSTD_CCtx* encoder,ZSTD_DCtx* decoder,const Buffer& dict) {
    std::mt19937 rng(277);
    unsigned cases=0;
    for(unsigned tail:{0,65536})for(unsigned literals:{0,1,16,17,63})
    for(unsigned depth:{4,7,8,15,16,31,32,33,257})for(unsigned overrun:{0,1,7,16,33,1025}) {
        const unsigned distance=literals+depth;
        const unsigned first=depth+overrun;
        const ZSTD_Sequence seq[]={{distance,literals,first,0},{4,0,4096,0}};
        Buffer raw(literals+first+4096+tail);
        for(auto& b:raw)b=Byte(rng());
        for(unsigned j=0;j<first;++j)
            raw[literals+j]=j<depth?dict[dict.size()-depth+j]:raw[j-depth];
        for(unsigned i=literals+first;i<raw.size()-tail;++i)raw[i]=raw[i-4];
        Buffer frame(ZSTD_compressBound(raw.size()));
        if(ZSTD_isError(ZSTD_CCtx_reset(encoder,ZSTD_reset_session_and_parameters)) ||
           ZSTD_isError(ZSTD_CCtx_setParameter(encoder,ZSTD_c_minMatch,3)) ||
           ZSTD_isError(ZSTD_CCtx_setParameter(encoder,ZSTD_c_validateSequences,1)) ||
           ZSTD_isError(ZSTD_CCtx_loadDictionary(encoder,dict.data(),dict.size())))std::abort();
        auto bytes=ZSTD_compressSequences(encoder,frame.data(),frame.size(),seq,2,raw.data(),raw.size());
        if(ZSTD_isError(bytes) || bytes>=raw.size())std::abort();
        for(bool useCandidate:{false,true}) {
            candidate=useCandidate;
            Buffer out(raw.size()+128,0xa5);
            auto before=calls;
            auto n=ZSTD_decompress_usingDict(decoder,out.data()+64,raw.size(),frame.data(),bytes,
                                             dict.data(),dict.size());
            auto dirty=[](Byte b){return b!=0xa5;};
            if(before==calls || n!=raw.size() || !std::equal(raw.begin(),raw.end(),out.begin()+64) ||
               std::any_of(out.begin(),out.begin()+64,dirty) ||
               std::any_of(out.end()-64,out.end(),dirty))std::abort();
        }
        ++cases;
    }
    return cases;
}
static unsigned shortRepeats(ZSTD_CCtx* encoder,ZSTD_DCtx* decoder) {
    std::mt19937 rng(454);
    unsigned cases=0;
    for(unsigned distance=1;distance<=33;++distance)
    for(unsigned length:{3,7,8,9,15,16,17,31,32,33,55,56,57,95,96,97,119,120,121,4096,65537})
    for(unsigned tail:{0,31,32,33,4096}) {
        // Seed the first match with exactly one period. A second long
        // match keeps even very short cases in a compressed block.
        ZSTD_Sequence seq[]={{distance,distance,length,0},{1,1,1024,0}};
        Buffer raw(distance+length+1+1024+tail);
        for(auto& b:raw)b=Byte(rng());
        for(unsigned j=0;j<length;++j)raw[distance+j]=raw[j];
        std::fill_n(raw.begin()+distance+length+1,1024,raw[distance+length]);
        Buffer frame(ZSTD_compressBound(raw.size()));
        if(ZSTD_isError(ZSTD_CCtx_reset(encoder,ZSTD_reset_session_and_parameters)) ||
           ZSTD_isError(ZSTD_CCtx_setParameter(encoder,ZSTD_c_minMatch,3)) ||
           ZSTD_isError(ZSTD_CCtx_setParameter(encoder,ZSTD_c_validateSequences,1)))std::abort();
        const auto bytes=ZSTD_compressSequences(encoder,frame.data(),frame.size(),seq,2,raw.data(),raw.size());
        if(ZSTD_isError(bytes) || bytes>=raw.size())std::abort();
        for(bool useCandidate:{false,true}) {
            candidate=useCandidate;
            Buffer out(raw.size()+128,0xa5);
            auto before=calls;
            auto n=ZSTD_decompressDCtx(decoder,out.data()+64,raw.size(),frame.data(),bytes);
            auto dirty=[](Byte b){return b!=0xa5;};
            if(before==calls || n!=raw.size() || !std::equal(raw.begin(),raw.end(),out.begin()+64) ||
               std::any_of(out.begin(),out.begin()+64,dirty) ||
               std::any_of(out.end()-64,out.end(),dirty))std::abort();
        }
        ++cases;
    }
    return cases;
}
int main() {
    if(!detail::supportsSequenceISA())return 77;
    auto* encoder=ZSTD_createCCtx();
    auto* decoder=ZSTD_createDCtx();
    if(!encoder || !decoder)return 1;
    std::mt19937 rng(233);
    unsigned valid=0,invalid=0,stricter=0;
    Buffer dictionary(65536);
    for(auto& b:dictionary)b=Byte(rng());
    constexpr size_t guard=64;
    // Negative profiles produce literal-heavy frames with varying code lengths.
    for(auto distance:{1,2,7,8,15,16,17,31,32,33,47,63,64,65,251,4097,32767,
                       -16,-32,-33,-47,-48,-63,-64,-65,-80,-95,-96,-110,-128,-192,0,
                       -15,-17,-31,-127,-129,-256,-257,-44,-52,-58,-62,-66,-72}) {
        for(unsigned n:{63,96,127,255,4096,8192,10924,16384,65535,65536,131071,131072,131073,262147}) {
            Buffer raw(n),packed(ZSTD_compressBound(n));
            for(unsigned i=0;i<n;++i) {
                if(distance==0) {
                    // Alternate distances, occasionally subtract one, and
                    // interleave runs both with and without a literal.
                    constexpr unsigned offsets[]={127,497,127,496,497,1709,497,1708};
                    const unsigned d=offsets[i/23%8];
                    raw[i]=i>=d && i%69!=0 ? raw[i-d] : Byte(rng());
                    continue;
                }
                if(distance<0) {
                    // Skewed literals mix common short codes and rare long
                    // codes across both single- and double-symbol tables.
                    if(distance<=-256) {
                        const unsigned x=rng();
                        raw[i]=(x&7)<(distance==-256?3u:6u)?Byte((x>>8)&15):Byte(x>>16);
                        continue;
                    }
                    raw[i]=Byte(32+rng()%unsigned(-distance));
                    continue;
                }
                const bool repeat=i>=unsigned(distance) && (i%97<65 || i>n/2);
                raw[i]=repeat?raw[i-distance]:Byte(rng());
            }
            for(unsigned useDict:{0,1}) {
                if(useDict)std::copy_n(dictionary.end()-std::min(n,16384u),std::min(n,16384u),raw.begin());
                const size_t dn=useDict?dictionary.size():0;
                const auto bytes=ZSTD_compress_usingDict(encoder,packed.data(),packed.size(),
                    raw.data(),n,dictionary.data(),dn,1+int(rng()%5));
                if(ZSTD_isError(bytes))return 2;
                size_t changed=bytes;
                auto compare=[&](size_t length,size_t cap,bool checkOriginal) {
                    Buffer out[2]={Buffer(cap+2*guard,0xa5),Buffer(cap+2*guard,0xa5)};
                    size_t result[2];
                    for(int k=0;k<2;++k) {
                        candidate=k!=0;
                        auto& dst=out[k];
                        result[k]=ZSTD_decompress_usingDict(decoder,dst.data()+guard,cap,
                            packed.data(),length,dictionary.data(),dn);
                        const auto dirty=[](Byte b){return b!=0xa5;};
                        if(std::any_of(dst.begin(),dst.begin()+guard,dirty) ||
                           std::any_of(dst.end()-guard,dst.end(),dirty))std::abort();
                    }
                    if(result[0]!=result[1]) {
#ifndef AST_REP_COMPARE
                        // Only allow stricter end-of-stream rejection of a
                        // mutated frame whose reference output is wrong.
                        if(distance<0 && changed<bytes && result[0]==n && ZSTD_isError(result[1]) &&
                           ZSTD_getErrorCode(result[1])==ZSTD_error_corruption_detected &&
                           !std::equal(raw.begin(),raw.end(),out[0].begin()+guard)) {
                            ++stricter;
                            return;
                        }
#endif
                        std::fprintf(stderr,"profile %d n %u dict %u length %zu cap %zu results %zd %zd\n",
                            distance,n,useDict,length,cap,result[0],result[1]);
                        std::fprintf(stderr,"mutation %zu of %zu original %d\n",changed,bytes,int(checkOriginal));
                        std::abort();
                    }
                    if(ZSTD_isError(result[0])) {
                        if(checkOriginal)std::abort();
                        ++invalid;
                    } else {
                        if(result[0]>cap || !std::equal(out[0].begin()+guard,
                            out[0].begin()+guard+result[0],out[1].begin()+guard))std::abort();
                        if(checkOriginal && (result[0]!=n ||
                           !std::equal(raw.begin(),raw.end(),out[1].begin()+guard)))std::abort();
                        ++valid;
                    }
                };
                compare(bytes,n,true);
                compare(bytes,n+64,true);
                compare(bytes,n-1,false);
                compare(bytes-1,n,false);
                for(unsigned j=0;j<12;++j) {
                    const auto pos=rng()%bytes;
                    changed=pos;
                    const auto mask=Byte(1u<<(rng()%8));
                    packed[pos]^=mask;
                    compare(bytes,n,false);
                    packed[pos]^=mask;
                }
            }
        }
    }
    std::printf("%u dictionary edge cases\n",dictionaryEdges(encoder,decoder,dictionary));
    std::printf("%u short repeat cases\n",shortRepeats(encoder,decoder));
    ZSTD_freeCCtx(encoder);
    ZSTD_freeDCtx(decoder);
    std::printf("%u decoded, %u rejected, %u extra corruptions caught, %zu block calls\n",
                valid,invalid,stricter,calls);
    return calls && invalid?0:3;
}
