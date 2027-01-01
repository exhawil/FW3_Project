#include <array>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
extern "C" {
#ifdef AST_COMPACT_TEST
#include "compress/zstd_double_fast.h"
decltype(ZSTD_compressBlock_doubleFast) ast_compact_prefix;
#else
#include "compress/zstd_fast.h"
decltype(ZSTD_compressBlock_fast) ast_prefix_pair;
#endif
}

struct Output {
#ifdef AST_COMPACT_TEST
    std::vector<U32> table=std::vector<U32>(1<<15),chain=std::vector<U32>(1<<13);
#else
    std::vector<U32> table=std::vector<U32>(1<<15);
#endif
    std::vector<SeqDef> commands=std::vector<SeqDef>(32768);
    std::vector<BYTE> literals=std::vector<BYTE>(131072+WILDCOPY_OVERLENGTH);
    SeqStore_t s{};
    std::array<U32,3> rep{};
    size_t tail=0;

    void run(ZSTD_MatchState_t& ms,const BYTE* src,unsigned n,bool candidate) {
        ms.hashTable=table.data();
        s={};
        s.sequencesStart=s.sequences=commands.data();
        s.maxNbSeq=commands.size();
        s.litStart=s.lit=literals.data();
        s.maxNbLit=131072;
#ifdef AST_COMPACT_TEST
        ms.chainTable=chain.data();
        tail=(candidate?ast_compact_prefix:ZSTD_compressBlock_doubleFast)(&ms,&s,rep.data(),src,n);
#else
        tail=(candidate?ast_prefix_pair:ZSTD_compressBlock_fast)(&ms,&s,rep.data(),src,n);
#endif
    }
    bool same(const Output& other) const {
        const auto nc=s.sequences-s.sequencesStart;
        const auto nl=s.lit-s.litStart;
        return tail==other.tail && rep==other.rep && table==other.table &&
#ifdef AST_COMPACT_TEST
            chain==other.chain &&
#endif
            s.longLengthType==other.s.longLengthType && s.longLengthPos==other.s.longLengthPos &&
            nc==other.s.sequences-other.s.sequencesStart && nl==other.s.lit-other.s.litStart &&
            !std::memcmp(s.sequencesStart,other.s.sequencesStart,nc*sizeof(SeqDef)) &&
            !std::memcmp(s.litStart,other.s.litStart,nl);
    }
};

#if defined(AST_COMPACT_SIMD_COUNT) || !defined(AST_COMPACT_TEST)
#include "compact_count.hpp"
static bool checkLengths() {
    for(size_t n=0;n<=4097;++n) {
        if(n>160 && (n<255 || n>257) && n<4095)continue;
        for(size_t distance : {1,2,7,8,15,16,17,31,32,33,63,64,65,251}) {
            std::vector<BYTE> data(distance+n,0x55);
            BYTE* p=data.data()+distance;
            for(size_t k=0;k<=n;++k) {
                if(k<n)p[k]^=1;
                const auto got=fw3::ast::engine::detail::prefixLength(p,data.data(),p+n);
                if(got!=k) {
                    std::fprintf(stderr,"n=%zu distance=%zu expected=%zu got=%zu\n",n,distance,k,got);
                    return false;
                }
                if(k<n)p[k]^=1;
            }
        }
    }
    return true;
}
#endif
int main() {
#if defined(AST_COMPACT_SIMD_COUNT) || !defined(AST_COMPACT_TEST)
    if(!checkLengths())return 1;
#endif
    std::mt19937 rng(209);
    ZSTD_MatchState_t ms{};
#ifdef AST_COMPACT_TEST
    constexpr unsigned trials=2560+128;
    unsigned firstHits=0;
    ms.cParams.hashLog=15;
    ms.cParams.chainLog=13;
    ms.cParams.minMatch=6;
    ms.cParams.strategy=ZSTD_dfast;
#else
    constexpr unsigned trials=2560+256+64;
    ms.cParams.hashLog=15;
    ms.cParams.minMatch=6;
    ms.cParams.strategy=ZSTD_fast;
#endif
    ms.window.lowLimit=ms.window.dictLimit=32;
    Output ref,test;
    unsigned checked=0;
#ifndef AST_COMPACT_TEST
    // Replay the same input stream with each table width.
    for(unsigned bits : {15u,13u,14u}) {
        rng.seed(209);
        ms.cParams.hashLog=bits;
        ref.table=std::vector<U32>(1u<<bits);
        test.table=std::vector<U32>(1u<<bits);
        // Isolate the three exits that retain a lookahead key. End the
        // match with exactly eight bytes left so the final two dictionary
        // writes are visible without any later probe overwriting them.
        for(unsigned which=0;which<3;++which) {
            std::array<BYTE,256> bytes{};
            for(unsigned i=0;i<bytes.size();++i)bytes[i]=BYTE(i);
            auto p=bytes.data()+128;
            const unsigned source=which==2?98:48;
            std::memcpy(p+which,bytes.data()+source,10);
            ms.window.base=bytes.data();
            ms.window.nextSrc=p+which+18;
            ms.cParams.windowLog=17;
            std::fill(ref.table.begin(),ref.table.end(),0);
            if(which!=2)ref.table[ZSTD_hash6Ptr(p+which,bits)]=source;
            test.table=ref.table;
            ref.rep=test.rep={32,4,8};
            ref.run(ms,p,which+18,false);
            test.run(ms,p,which+18,true);
            if(ref.s.sequences!=ref.s.sequencesStart+1 || ref.commands[0].litLength!=which ||
               ref.commands[0].mlBase!=7 || !ref.same(test)) {
                std::fprintf(stderr,"lookahead mismatch bits=%u probe=%u\n",bits,which);
                return 1;
            }
            ++checked;
        }
        // Force left extension at the second hash probe and at the repeat
        // probe. The right match ends exactly at the source limit.
        for(unsigned which:{1u,2u})for(unsigned n:{16u,17u,20u,21u,22u,37u,64u}) {
            std::array<BYTE,192> bytes{};
            for(unsigned i=0;i<bytes.size();++i)bytes[i]=BYTE(i);
            auto p=bytes.data()+128;
            const unsigned source=which==2?98:48;
            // Longer repeats overlap their own source at distance 32.
            const unsigned distance=128+which-source;
            for(unsigned j=0;j<n-which+1;++j)p[which-1+j]=BYTE(source-1+j%distance);
            ms.window.base=bytes.data();
            ms.window.nextSrc=p+n;
            std::fill(ref.table.begin(),ref.table.end(),0);
            if(which==1)ref.table[ZSTD_hash6Ptr(p+1,bits)]=source;
            test.table=ref.table;
            ref.rep=test.rep={32,4,8};
            ref.run(ms,p,n,false);
            test.run(ms,p,n,true);
            if(ref.s.sequences!=ref.s.sequencesStart+1 || ref.tail ||
               ref.commands[0].litLength!=which-1 || !ref.same(test)) {
                std::fprintf(stderr,"extension mismatch bits=%u probe=%u n=%u\n",bits,which,n);
                for(auto* o:{&ref,&test})std::fprintf(stderr,"seq=%td lit=%u len=%u tail=%zu rep=%u,%u\n",
                    o->s.sequences-o->s.sequencesStart,o->commands[0].litLength,
                    o->commands[0].mlBase+3,o->tail,o->rep[0],o->rep[1]);
                return 1;
            }
            ++checked;
        }
#endif
    for(unsigned t=0;t<trials;++t) {
        ms.cParams.windowLog=17+t%4;
        unsigned size=t>=2048?8192+t-2304:t<512?t+16:t%4==0?131072:16+rng()%131057;
#ifdef AST_COMPACT_TEST
        // Exercise the tiny-block fallback and the first unpadded loads.
        if(t>=48 && t<80)size=9+t-48;
        if(t>=2560 && (t&1))size=70000;
#endif
        std::vector<BYTE> input(32+2*size);
        ms.window.base=input.data();
        ms.window.nextSrc=input.data()+input.size();
        const unsigned period=1+rng()%1024;
        for(unsigned i=32;i<input.size();++i) {
            const auto x=rng();
            if(t%8==0)input[i]=0;
            else if(t%8==1)input[i]=BYTE(x%4);
            else if(t%8<=5 && i>=32+period && i%512<128*(t%8-1))
                input[i]=input[i-period];
            else input[i]=BYTE(x);
        }
#ifdef AST_COMPACT_TEST
        if(t>=2560) {
            // A long key from the previous block starts at the new anchor.
            // Cover adjacent matches, tiny tails and extended match lengths.
            for(auto& b:input)b=BYTE(rng());
            BYTE* p=input.data()+32;
            const unsigned start=16+(t%64);
            const unsigned len=(t&1)?size-start:8+(t%32);
            std::memcpy(p+size,p+start,len);
            if(!(t&1))std::memcpy(p+size+len,p+160,size-160-len);
        } else if(t>=2048) {
#else
        if(t>=2816) {
            // A stale slot's clamped address compares equal at the first or
            // second probe. Neither may report the prefix floor as a hit.
            for(auto& b:input)b=BYTE(rng());
            auto p=input.data()+32;
            for(unsigned i=0;i<4;++i)p[1+(t&1)+i]=p[i];
            p[6]=BYTE(p[5]+1);
        } else if(t>=2560) {
            // Force a cross-block match at both probes around offsets 126
            // and 128, then exercise later variable steps and end limits.
            const unsigned at=120+(t-2560)%16+128*((t-2560)/64);
            const unsigned len=4+((t-2560)/16%4)*16;
            for(auto& b:input)b=BYTE(rng());
            std::memcpy(input.data()+32+size+at,input.data()+32+48,len);
        } else if(t>=2048) {
#endif
            // Finish a run exactly around the dispatch threshold, then
            // alternate between sparse tails and collision-heavy repeats.
            for(unsigned j=0;j<2;++j) {
                auto p=input.data()+32+j*size;
                const unsigned cut=4096+(t%17)-8;
                for(unsigned i=0;i<cut;++i)p[i]=BYTE(i%43);
                p[cut]=255;
                for(unsigned i=cut+1;i<size;++i)p[i]=BYTE(t%2?rng():i%23);
            }
        }
#ifdef AST_COMPACT_TEST
        if(t>=80 && t<128) {
            // The first position is skipped on a fresh prefix. Give two
            // consecutive keys the same long bucket but different bytes.
            BYTE* p=input.data()+33;
            for(unsigned k=0;;++k) {
                p[8]=BYTE(k);
                p[7]=BYTE(k>>8);
                p[6]=BYTE(k>>16);
                if(ZSTD_hash8Ptr(p,15)==ZSTD_hash8Ptr(p+1,15) &&
                   MEM_readLE64(p)!=MEM_readLE64(p+1))break;
                if(k==0xffffff)return 2;
            }
        }
#endif
        ref.rep=test.rep={1,4,8};
        std::fill(ref.table.begin(),ref.table.end(),0);
#ifndef AST_COMPACT_TEST
        if(t>=2816)std::fill(ref.table.begin(),ref.table.end(),(t-2816)/2);
#endif
        test.table=ref.table;
#ifdef AST_COMPACT_TEST
        std::fill(ref.chain.begin(),ref.chain.end(),0);
        test.chain=ref.chain;
        ms.cParams.hashLog=t<16?14:15;
        ms.cParams.chainLog=t>=16 && t<32?12:13;
        ms.cParams.minMatch=t>=32 && t<48?5:6;
#endif
        for(unsigned j=0;j<2;++j) {
            const auto p=input.data()+32+j*size;
            ref.run(ms,p,size,false);
            test.run(ms,p,size,true);
#ifdef AST_COMPACT_TEST
            if(t>=2560 && j==1 && ref.s.sequences!=ref.s.sequencesStart &&
               !ref.commands[0].litLength && ref.commands[0].offBase>3 &&
               (ref.commands[0].mlBase>=5 || ref.s.longLengthType==ZSTD_llt_matchLength))
                ++firstHits;
#endif
            if(!ref.same(test)) {
                std::fprintf(stderr,"mismatch trial %u block %u length %u\n",t,j,size);
                return 1;
            }
            ++checked;
        }
    }
#ifndef AST_COMPACT_TEST
    }
#endif
#ifdef AST_COMPACT_TEST
    if(firstHits<96)return 3;
    std::printf("%u first-position matches\n",firstHits);
#endif
    std::printf("%u prefix blocks matched\n",checked);
}
