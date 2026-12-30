// Diagnostic only. Run the pinned matcher on a snapshot of each live prefix
// before letting the normal encoder consume the same bytes and history.
#include "../../src/ast/codec.hpp"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <random>
#include <vector>
extern "C" {
#include "compress/zstd_fast.h"
#include "compress/zstd_double_fast.h"
decltype(ZSTD_compressBlock_fast) ast_candidate;
decltype(ZSTD_fillHashTable) ast_replay_gap;
decltype(ZSTD_compressBlock_doubleFast) ast_replay_compact;
}

namespace {
using Buffer=std::vector<Byte>;
struct Replay {
    std::vector<U32> table=std::vector<U32>(1<<15),chain=std::vector<U32>(1<<13);
    std::vector<SeqDef> commands=std::vector<SeqDef>(ZSTD_BLOCKSIZE_MAX/3+1);
    Buffer literals=Buffer(ZSTD_BLOCKSIZE_MAX+WILDCOPY_OVERLENGTH);
    size_t fast{},compact{},gaps{},record{},mismatches{};

    template<bool dual>
    size_t compare(ZSTD_MatchState_t* live,SeqStore_t* out,U32* rep,const void* src,size_t n) {
        const auto& p=live->cParams;
        const auto candidate=dual?ast_replay_compact:ast_candidate;
        const bool eligible=dual?(p.minMatch==6 && p.hashLog==15 && p.chainLog==13):
                                 (p.minMatch==6 && p.hashLog==15 && !p.targetLength);
        if(!eligible || n<16)return candidate(live,out,rep,src,n);
        auto ms=*live;
        const auto slots=size_t(1)<<p.hashLog;
        std::copy_n(live->hashTable,slots,table.data());
        ms.hashTable=table.data();
        if constexpr(dual) {
            std::copy_n(live->chainTable,chain.size(),chain.data());
            ms.chainTable=chain.data();
        }
        U32 saved[ZSTD_REP_NUM];
        std::copy_n(rep,ZSTD_REP_NUM,saved);
        SeqStore_t ref{};
        ref.sequencesStart=ref.sequences=commands.data();
        ref.maxNbSeq=commands.size();
        ref.litStart=ref.lit=literals.data();
        ref.maxNbLit=ZSTD_BLOCKSIZE_MAX;
        const auto control=dual?ZSTD_compressBlock_doubleFast:ZSTD_compressBlock_fast;
        const size_t tail=control(&ms,&ref,saved,src,n);
        const auto first=out->sequences;
        const auto lit=out->lit;
        const auto priorType=out->longLengthType;
        const auto priorPos=out->longLengthPos;
        const size_t result=candidate(live,out,rep,src,n);
        const auto nc=ref.sequences-ref.sequencesStart;
        const auto nl=ref.lit-ref.litStart;
        const auto type=ref.longLengthType==ZSTD_llt_none?priorType:ref.longLengthType;
        const auto pos=ref.longLengthType==ZSTD_llt_none?priorPos:
            ref.longLengthPos+size_t(first-out->sequencesStart);
        ++(dual?compact:fast);
        if(result!=tail || out->sequences-first!=nc || out->lit-lit!=nl ||
           out->longLengthType!=type || (type!=ZSTD_llt_none && out->longLengthPos!=pos) ||
           std::memcmp(commands.data(),first,nc*sizeof(SeqDef)) ||
           std::memcmp(literals.data(),lit,nl) ||
           !std::equal(saved,saved+ZSTD_REP_NUM,rep) ||
           !std::equal(table.begin(),table.begin()+slots,live->hashTable) ||
           (dual && !std::equal(chain.begin(),chain.end(),live->chainTable))) {
            if(!mismatches++) {
                size_t i=0;
                while(i<size_t(nc) && i<size_t(out->sequences-first) &&
                      !std::memcmp(commands.data()+i,first+i,sizeof(SeqDef)))++i;
                std::fprintf(stderr,"%s record=%zu block=%zu bytes=%zu sequence=%zu expected=%zu actual=%zu\n",
                    dual?"compact":"fast",record,dual?compact:fast,n,i,size_t(nc),size_t(out->sequences-first));
            }
        }
        return result;
    }
};
// The reader and encoder run on this one thread. No comparison data is
// written to disk or linked into production builds.
Replay replay;
}
extern "C" void ast_fill_gap_index(ZSTD_MatchState_t* live,const void* end,
                                   ZSTD_dictTableLoadMethod_e mode,ZSTD_tableFillPurpose_e purpose) {
    if(live->cParams.minMatch!=6 || mode!=ZSTD_dtlm_fast || purpose!=ZSTD_tfp_forCCtx)
        return ast_replay_gap(live,end,mode,purpose);
    auto ref=*live;
    const auto slots=size_t(1)<<live->cParams.hashLog;
    if(replay.table.size()<slots)replay.table.resize(slots);
    std::copy_n(live->hashTable,slots,replay.table.data());
    ref.hashTable=replay.table.data();
    ZSTD_fillHashTable(&ref,end,mode,purpose);
    ast_replay_gap(live,end,mode,purpose);
    ++replay.gaps;
    if(ref.nextToUpdate!=live->nextToUpdate ||
       !std::equal(ref.hashTable,ref.hashTable+slots,live->hashTable)) {
        ++replay.mismatches;
        std::fprintf(stderr,"gap mismatch record %zu gap %zu\n",replay.record,replay.gaps);
    }
}
extern "C" size_t ast_prefix_pair(ZSTD_MatchState_t* ms,SeqStore_t* s,U32* rep,const void* src,size_t n) {
    return replay.compare<false>(ms,s,rep,src,n);
}
extern "C" size_t ast_compact_prefix(ZSTD_MatchState_t* ms,SeqStore_t* s,U32* rep,const void* src,size_t n) {
    return replay.compare<true>(ms,s,rep,src,n);
}

int main(int argc,char** argv) {
    constexpr size_t unit=8*eng::limit;
    Buffer raw(unit),packed(unit+65536),restored(unit);
    Encoder encoder;
    Decoder decoder;
    if(argc==1) {
        std::mt19937 rng(518);
        for(size_t i=0;i<raw.size();++i)
            raw[i]=i>=48 && i%4096<3140 && i%13<9?raw[i-48]:Byte(rng());
        for(auto recipe:{ast::Recipe::fast_code,ast::Recipe::compact}) {
            eng::RecordDigest digest(raw);
            for(size_t pos=0;pos<unit;pos+=eng::limit) {
                auto input=io::View(raw).subspan(pos,eng::limit);
                auto result=encoder.engine.encode(recipe,input,packed,nullptr,{},&digest);
                require(bool(result));
                auto decoded=decoder.engine.decode(io::View(packed).first(result.bytes),restored);
                require(decoded && decoded.bytes==input.size() && std::equal(input.begin(),input.end(),restored.begin()));
            }
            require(digest.finish()==Engine::digest(raw));
        }
        // Exercise real history refreshes between externally supplied runs.
        const ast::Repeat runs[]={{0,8192,4096},{128,14336,1024},{0,32768,16384}};
        for(const auto& r:runs)
            std::copy_n(raw.data()+r.source,r.length,raw.data()+r.destination);
        const auto input=io::View(raw).first(eng::limit);
        const auto result=encoder.engine.encode(ast::Recipe::fast_code,input,packed,nullptr,runs);
        require(bool(result));
        const auto decoded=decoder.engine.decode(io::View(packed).first(result.bytes),restored);
        require(decoded && decoded.bytes==input.size() && std::equal(input.begin(),input.end(),restored.begin()));
        require(replay.fast && replay.compact && replay.gaps);
    }
    for(int i=1;i<argc;++i) {
        std::ifstream in(argv[i],std::ios::binary);
        if(!in)return 2;
        while(in.read(reinterpret_cast<char*>(raw.data()),unit) || in.gcount()) {
            auto input=io::View(raw).first(size_t(in.gcount()));
            ++replay.record;
            auto [length,digest]=encoder(input,0,packed);
            require(digest==Engine::digest(input));
            decoder(io::Data(restored).first(input.size()),0,io::View(packed).first(length),digest);
            require(std::equal(input.begin(),input.end(),restored.begin()));
        }
        if(!in.eof() || in.bad())return 2;
    }
    std::printf("records=%zu fast=%zu compact=%zu gaps=%zu mismatches=%zu\n",
                replay.record,replay.fast,replay.compact,replay.gaps,replay.mismatches);
    return replay.mismatches || !(replay.fast+replay.compact)?1:0;
}
