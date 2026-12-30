#include "finder.hpp"
#include "writer_checks.hpp"
extern "C" {
#include "compress/zstd_compress_sequences.h"
decltype(ZSTD_encodeSequences) ast_write_sequences;
decltype(ZSTD_encodeSequences) ast_bitstream;
}
#ifdef AST_BITS_AVX2
#include "avx_support.hpp"
#endif
#include <algorithm>
#include <cstring>

static bool supportedBits() {
#ifdef AST_BITS_AVX2
    return fw3::ast::engine::detail::supportsSequenceISA();
#else
    return MEM_64bits();
#endif
}
extern "C" size_t ast_write_sequences(void* dst,size_t cap,const FSE_CTable* mt,const BYTE* mc,
        const FSE_CTable* ot,const BYTE* oc,const FSE_CTable* lt,const BYTE* lc,
        const SeqDef* seq,size_t n,int longOffsets,int bmi2) {
    const auto v=finder::currentMode();
    if(v>=finder::extraBits && v<finder::variants && !longOffsets && n && cap>8) {
        static const bool supported=supportedBits();
        if(supported)return ast_bitstream(dst,cap,mt,mc,ot,oc,lt,lc,seq,n,
                v>=finder::boundedBits && v<=finder::boundedNative,v==finder::splitBits || v==finder::pairedBits);
    }
    return ZSTD_encodeSequences(dst,cap,mt,mc,ot,oc,lt,lc,seq,n,longOffsets,bmi2);
}

namespace finder {
bool verifyBits() {
    if(!supportedBits())return true;
    for(int mode:{0,1,2,3}) {
        if(!checkWriter([=](auto... args) {
            return ast_bitstream(args...,mode==2,mode==3?2:mode==1);
        }))return false;
    }
    return true;
}

// Tables are shared read-only after first use. Derive them from the pinned
// codec so the two length alphabets have exactly the same boundaries.
template<unsigned entries>
struct LengthCodes {
    BYTE ll[entries],ml[entries];
    LengthCodes() {
        for(unsigned i=0;i<entries;++i) {
            const auto value=entries==512 && i>=256 ? (i-256)<<8 : i;
            ll[i]=BYTE(ZSTD_LLcode(value));
            ml[i]=BYTE(ZSTD_MLcode(value));
        }
    }
};
template<unsigned entries>
static const LengthCodes<entries>& lengthCodes() {
    static const LengthCodes<entries> table;
    return table;
}
template<unsigned entries,bool literal>
static inline BYTE lengthCode(unsigned value,const auto* codes) {
    if constexpr(entries==0)return BYTE(literal?ZSTD_LLcode(value):ZSTD_MLcode(value));
    else {
        // Above 255 only the most significant bit determines either code.
        const unsigned i=entries==512 && value>=256 ? 256+(value>>8) : value;
        return literal?codes->ll[i]:codes->ml[i];
    }
}
constexpr unsigned alphabet=MaxSeq+1;
template<unsigned lanes,unsigned entries=65536,bool pairs=false>
static int symbols(const SeqStore_t& s,unsigned* totals) {
    static_assert(lanes==0 || lanes==2 || lanes==4);
    const auto n=size_t(s.sequences-s.sequencesStart);
    alignas(64) unsigned hist[lanes?lanes:1][3*alphabet]{};
    const auto* table=[] {
        if constexpr(entries)return &lengthCodes<entries>();
        else return static_cast<const void*>(nullptr);
    }();
    auto convert=[&](size_t i,unsigned lane) {
        const auto& seq=s.sequencesStart[i];
        const auto ll=lengthCode<entries,true>(seq.litLength,table), ml=lengthCode<entries,false>(seq.mlBase,table);
        const auto of=BYTE(ZSTD_highbit32(seq.offBase));
        s.llCode[i]=ll;
        s.ofCode[i]=of;
        s.mlCode[i]=ml;
        if constexpr(lanes) {
            auto& row=hist[lane];
            ++row[ll]; ++row[alphabet+of]; ++row[2*alphabet+ml];
        }
    };
    if constexpr(pairs) {
        static_assert(lanes==2);
        size_t i=0;
        for(;i+1<n;i+=2) { convert(i,0); convert(i+1,1); }
        if(i<n)convert(i,0);
    } else for(size_t i=0;i<n;++i)convert(i,unsigned(i)&(lanes-1));
    if constexpr(lanes) {
        for(unsigned j=0;j<3*alphabet;++j) {
            unsigned sum=0;
            for(unsigned k=0;k<lanes;++k)sum+=hist[k][j];
            totals[j]=sum;
        }
    }
    return lanes?2:1;
}
// Retain the codec path for exceptional lengths and 32-bit bitstreams.
extern "C" int ast_symbols(const SeqStore_t* s,unsigned* totals) {
    if(!MEM_64bits() || s->longLengthType!=ZSTD_llt_none)return 0;
    switch(currentMode()) {
    case symbolLookup:return symbols<0>(*s,totals);
    case countTwo:return symbols<2>(*s,totals);
    case countFour:return symbols<4>(*s,totals);
    case boundedNative:
    case nativeCount:return symbols<2,0>(*s,totals);
    case smallTable:return symbols<2,512>(*s,totals);
    case boundedPair:
    case pairedBits:
    case pairCount:
        if(s->sequences-s->sequencesStart<256)return 0;
        return symbols<2,0,true>(*s,totals);
    default:return 0;
    }
}
extern "C" size_t ast_frequency(unsigned* dst,unsigned* maxSymbol,const unsigned* counts) {
    unsigned peak=0,last=0;
    for(unsigned i=0;i<=*maxSymbol;++i) {
        dst[i]=counts[i];
        peak=std::max(peak,counts[i]);
        if(counts[i])last=i;
    }
    *maxSymbol=last;
    return peak;
}
// Check every 16-bit length, offset power boundaries, odd tails and
// frequency outputs independently of which data the matcher selects.
bool verifySymbols() {
    if(!MEM_64bits())return true;
    constexpr unsigned batch=511;
    SeqDef seq[batch];
    BYTE ll[batch],ml[batch],of[batch];
    SeqStore_t s{};
    s.sequencesStart=seq;
    s.llCode=ll; s.mlCode=ml; s.ofCode=of;
    for(unsigned start=0;start<65536;start+=batch) {
        s.sequences=seq+batch;
        unsigned expected[3*alphabet]{};
        for(unsigned i=0;i<batch;++i) {
            const unsigned x=start+i;
            seq[i]=SeqDef{(1u<<(x%31))-(x&1 && x%31!=0),U16(x),U16(~x)};
            ++expected[ZSTD_LLcode(seq[i].litLength)];
            ++expected[alphabet+ZSTD_highbit32(seq[i].offBase)];
            ++expected[2*alphabet+ZSTD_MLcode(seq[i].mlBase)];
        }
        for(unsigned v=symbolLookup;v<=pairCount;++v) {
            select(v);
            unsigned counts[3*alphabet]{};
            const int mode=ast_symbols(&s,counts);
            if(mode!=(v==symbolLookup?1:2))return false;
            for(unsigned i=0;i<batch;++i)
                if(ll[i]!=ZSTD_LLcode(seq[i].litLength) || ml[i]!=ZSTD_MLcode(seq[i].mlBase) ||
                   of[i]!=ZSTD_highbit32(seq[i].offBase))return false;
            if(mode==1)continue;
            if(std::memcmp(expected,counts,sizeof counts))return false;
            for(unsigned j=0;j<3;++j) {
                const auto* row=expected+j*alphabet;
                unsigned dst[alphabet],high=alphabet-1;
                const auto peak=ast_frequency(dst,&high,counts+j*alphabet);
                if(peak!=*std::max_element(row,row+alphabet) || !row[high] ||
                   std::memcmp(row,dst,sizeof dst))return false;
                for(unsigned k=high+1;k<alphabet;++k)if(row[k])return false;
            }
        }
    }
    return true;
}
}
