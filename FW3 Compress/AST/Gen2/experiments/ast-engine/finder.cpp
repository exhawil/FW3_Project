// Experimental AST search on the contiguous Zstd prefix. No custom frame
// format. The existing sequence store and entropy encoder own all output.
#include "finder.hpp"
extern "C" {
#include "compress/zstd_compress_internal.h"
#include "compress/zstd_fast.h"
#include "compress/zstd_double_fast.h"
decltype(ZSTD_compressBlock_fast) ast_reference_fast;
decltype(ZSTD_compressBlock_doubleFast) ast_reference_double;
}
#include <atomic>
#include <array>
#include <utility>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <cstddef>
#include <cstdio>
#include <cmath>
#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif
namespace finder {
static std::atomic<unsigned> selected{};
void select(unsigned mode) noexcept { selected.store(mode,std::memory_order_relaxed); }
unsigned currentMode() noexcept { return selected.load(std::memory_order_relaxed); }

// A separate serial audit pass counts the actual emitted sequences. Never
// walk the output lists or read a clock during throughput measurements.
using Clock=std::chrono::steady_clock;
struct Counters {
    unsigned long long calls{},bytes{},matches{},covered{},shorts{},reps{},ns{};
    unsigned ll[MaxLL+1]{},ml[MaxML+1]{},of[MaxOff+1]{},lit[256]{};
    unsigned long long extra{};
};
template<size_t N>
static double entropy(const unsigned (&bins)[N]) {
    double total=0,bits=0;
    for(auto n:bins)total+=n;
    for(auto n:bins)if(n)bits+=n*std::log2(total/n);
    return total?bits/total:0;
}
static thread_local Counters stats[2][8];
static thread_local bool auditing=false;
void beginAudit() noexcept {
    for(auto& row:stats)for(auto& x:row)x={};
    auditing=true;
}
void endAudit() noexcept {
    auditing=false;
    for(unsigned d=0;d<2;++d)for(unsigned m=0;m<8;++m) {
        const auto& x=stats[d][m];
        if(x.calls)std::fprintf(stderr,"%u,%u,%u,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%.3f,%.3f,%.3f,%.3f,%llu\n",
            selected.load(),d,m,x.calls,x.bytes,x.matches,x.covered,x.shorts,x.reps,x.ns,
            entropy(x.ll),entropy(x.ml),entropy(x.of),entropy(x.lit),x.extra);
    }
}
template<class F>
static size_t profile(unsigned d,unsigned m,SeqStore_t* seq,size_t n,F fn) {
    if(!auditing)return fn();
    auto first=seq->sequences;
    auto literal=seq->lit;
    auto start=Clock::now();
    auto result=fn();
    auto& x=stats[d][m];
    x.ns+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
    ++x.calls;x.bytes+=n;
    for(;first!=seq->sequences;++first) {
        auto lengths=ZSTD_getSequenceLength(seq,first);
        auto len=lengths.matchLength;
        auto ll=ZSTD_LLcode(lengths.litLength);
        auto ml=ZSTD_MLcode(len-MINMATCH);
        auto of=ZSTD_highbit32(first->offBase);
        ++x.ll[ll];++x.ml[ml];++x.of[of];
        x.extra+=LL_bits[ll]+ML_bits[ml]+of;
        ++x.matches;x.covered+=len;x.shorts+=len<=7;x.reps+=first->offBase<=3;
    }
    for(;literal!=seq->lit;++literal)++x.lit[*literal];
    return result;
}

// Approximate symbol prices from 64 recent commands in the same block.
// Rounding each log frequency down overestimates each cost by <1 bit.
static U32 blockLimit(const SeqDef* out) {
    BYTE ll[MaxLL+1]{},of[MaxOff+1]{};
    unsigned four=0;
    for(auto s=out-64;s!=out;++s) {
        ++ll[ZSTD_LLcode(s->litLength)];
        four+=s->mlBase==4-MINMATCH;
        ++of[ZSTD_highbit32(s->offBase)];
    }
    auto bits=[](const auto& hist) {
        unsigned sum=0;
        for(auto n:hist)if(n)sum+=n*(6-ZSTD_highbit32(n));
        return sum;
    };
    // The marginal candidate is a four-byte match, not the average match.
    unsigned cost=(bits(ll)+bits(of)+32)/64+6-ZSTD_highbit32(four|1u);
    return (1u<<std::clamp(24-int(cost),12,14))-3;
}

// Hash width and verification width can differ. Paired probes read both
// prior slots before inserting either index, even when the hashes collide.
template<unsigned mls,unsigned step,bool dual,bool paired=false,unsigned shift=6,unsigned minLen=4,unsigned price=0,
         Mode policy=reference>
static size_t search(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,const void* src,size_t size) {
    constexpr bool pipeline=policy==lookahead || policy==pipelinedPair || policy==delayedProbe;
    constexpr bool eager=policy==parallelPair || policy==pipelinedPair;
    constexpr bool probe=policy>=parallelProbe && policy<=splitIndex;
    constexpr bool small=policy==shortCopy || policy==packedShort;
    constexpr bool shared=policy==sharedWord || policy==sharedCheck || policy==sharedIndex;
    constexpr bool reuse=policy==sharedCheck || policy==sharedIndex;
    constexpr bool reverse=policy==reverseWord || policy==reverseGuard || policy==reverseClamp;
    constexpr bool validity=policy==validBranch || policy==validPair || policy==localFallback;
    constexpr bool interior=policy==onlyStart || policy==onlyEnd || policy==noInterior;
    constexpr bool feedback=policy>=longStride && policy<=denseStride;
    constexpr bool sampleShort=policy>=rareShort && policy<=protectShort;
    constexpr bool once=(policy>=onceStride && policy<=onceWide) || sampleShort;
    constexpr bool packed=policy==packedSeq || policy==packedShort || shared || reverse || validity || interior || feedback || once || policy==jumpPair;
    static_assert(!shared || (paired && (mls==5 || mls==6) && minLen==4 && !price));
    static_assert(!(pipeline || eager) || (paired && !price && minLen==4));
    constexpr bool dynamic=policy==adaptiveProbe || policy==adaptiveVector;
    constexpr bool simd=policy==vectorProbe || policy==adaptiveVector;
    constexpr bool split=policy==splitIndex;
    static_assert(!probe || (dual && price==1 && minLen==4));
    static_assert(minLen>=4 && minLen<=8 && (!paired || !dual));
    if(size<16)return size;
    auto first=static_cast<const BYTE*>(src);
    auto base=ms->window.base;
    auto end=first+size;
    auto stop=end-(paired?9:8);
    U32 low=ZSTD_getLowestPrefixIndex(ms,U32(end-base),ms->cParams.windowLog);
    if(low>U32(first-base))return size;
    auto floor=base+low;
    auto table=dual?ms->chainTable:ms->hashTable;
    unsigned bits=dual?ms->cParams.chainLog:ms->cParams.hashLog;
    auto hash=[&](const BYTE* p){return ZSTD_hashPtr(p,bits,mls);};
    auto hashWord=[&](U64 x){return mls==5?ZSTD_hash5(x,bits,0):ZSTD_hash6(x,bits,0);};
    auto wide=[&](const BYTE* p){return ZSTD_hashPtr(p,ms->cParams.hashLog,8);};
    auto index=[&](const BYTE* p){
        table[hash(p)]=U32(p-base);
        if constexpr(dual)ms->hashTable[wide(p)]=U32(p-base);
    };
    auto anchor=first;
    auto p=first;
    U32 recent=rep[0],previous=rep[1],third=rep[2];
    auto lit=seq->lit;
    auto out=seq->sequences;
    auto checkpoint=first;
    auto previousLit=lit;
    auto previousOut=out;
    unsigned stride=step;
    U32 limit=distanceLimit(0);
    if constexpr(dynamic)if(size>=1024 && out-seq->sequencesStart>=64)limit=blockLimit(out);
    // Short literals are the hot case. The remaining input also bounds
    // the remaining space in the block's literal buffer.
    auto emit=[&](size_t count,U32 code,size_t length) {
        if constexpr(small) {
            // Both emit sites have anchor <= stop. A repeat with no
            // literals needs no store, even at the end of the block.
            if(count && count<=8)std::memcpy(lit,anchor,8);
            else if(count)std::memcpy(lit,anchor,count);
        } else if(count<=16 && end-anchor>=16)std::memcpy(lit,anchor,16);
        else if(count)std::memcpy(lit,anchor,count);
        lit+=count;
        if(packed ? ((count|(length-MINMATCH))>65535) : (count>65535 || length-MINMATCH>65535)) {
            seq->sequences=out;
            ZSTD_storeSeqOnly(seq,count,code,length);
            out=seq->sequences;
        } else {
            if(packed && MEM_isLittleEndian()) {
                static_assert(sizeof(SeqDef)==8 && offsetof(SeqDef,offBase)==0 &&
                              offsetof(SeqDef,litLength)==4 && offsetof(SeqDef,mlBase)==6);
                const U64 word=code|(U64(count)<<32)|(U64(length-MINMATCH)<<48);
                std::memcpy(out++,&word,sizeof word);
            } else *out++=SeqDef{code,U16(count),U16(length-MINMATCH)};
        }
    };
    // Speculation never writes the next pair. If we take a match the
    // cached slot is discarded, including after a repeat-distance hit.
    U32* pending=nullptr;
    U32 prior=0;
    while(p<=stop) {
        auto hit=p;
        auto candidate=p;
        unsigned len=4;
        U32 cur=0;
        U64 key=0;
        if constexpr(policy==jumpPair) {
            static_assert(paired && !dual && step==3 && minLen==4 && !price);
            // Misses stay in the probe loop. Repcodes bypass full extension.
            for(;;) {
                cur=U32(p-base);
                auto& a=table[ZSTD_hashPtr(p,bits,mls)];
                auto& b=table[ZSTD_hashPtr(p+1,bits,mls)];
                const U32 oldA=a,oldB=b;
                a=cur;
                b=cur+1;
                if(recent && recent<=cur-low+2 && MEM_read32(p+2)==MEM_read32(p+2-recent)) {
                    hit=p+2;
                    candidate=hit-recent;
                    if(candidate>floor && hit[-1]==candidate[-1]) {
                        --hit;--candidate;++len;
                    }
                    goto emit_match;
                }
                // Both reads stay inside the active prefix, including stale slots.
                // Do not short-circuit the loads on validity branches.
                const bool validA=oldA-low<cur-low,validB=oldB-low<cur+1-low;
                const auto wordA=MEM_read32(base+(validA?oldA:low));
                const auto wordB=MEM_read32(base+(validB?oldB:low));
                if(validA & (wordA==MEM_read32(p))) {
                    hit=p;
                    candidate=base+oldA;
                    goto extend;
                }
                if(validB & (wordB==MEM_read32(p+1))) {
                    hit=p+1;
                    candidate=base+oldB;
                    goto extend;
                }
                const size_t advance=3+(size_t(p-anchor)>>shift);
                if(advance>size_t(stop-p))goto finished;
                p+=advance;
            }
        extend:
            while(hit>anchor && candidate>floor && hit[-1]==candidate[-1]) {
                --hit;--candidate;++len;
            }
        } else {
            cur=U32(p-base);
            // One LE load covers three overlapping 5/6-byte hash keys and
            // the three 4-byte checks. Keep both prior slots on collisions.
            key=shared?MEM_readLE64(p):0;
            auto& slot=(pipeline && pending)?*pending:table[shared?hashWord(key):hash(p)];
            U32 old=(pipeline && pending)?prior:slot;
            U32 next=0;
            if constexpr(paired) {
                auto& second=table[shared?hashWord(key>>8):hash(p+1)];
                next=second;
                slot=cur;
                second=cur+1;
            } else slot=cur;
            U32 big=0;
            if constexpr(dual) {
                auto& b=ms->hashTable[wide(p)];
                big=b;b=cur;
            }
            const auto advance=stride+(size_t(p-anchor)>>shift);
            auto prepareNext=[&] {
                // Load only after both current slots have been updated.
                // The first slot may alias either of those two positions.
                if(advance<=size_t(stop-p)) {
                    pending=table+hash(p+advance);
                    prior=*pending;
                }
            };
            if constexpr(pipeline && policy!=delayedProbe)prepareNext();
            // One literal keeps repeat code 1 unambiguous.
            constexpr unsigned ahead=paired?2:1;
            if(recent && recent<=cur-low+ahead && (reuse ?
               U32(key>>16)==MEM_readLE32(p+ahead-recent) : MEM_read32(p+ahead)==MEM_read32(p+ahead-recent))) {
                hit=p+ahead;
                candidate=hit-recent;
                if constexpr(paired)if(candidate>floor && hit[-1]==candidate[-1]) {
                    --hit;--candidate;++len;
                }
            } else {
                bool smallHit=false;
                if constexpr(probe) {
                    const bool validSmall=old-low<cur-low;
                    const bool validBig=big-low<cur-low;
                    const auto word=MEM_readLE64(p);
                    const auto small=MEM_readLE64(base+(validSmall?old:low));
                    const auto large=MEM_readLE64(base+(validBig?big:low));
                    bool longHit;
#if defined(_M_X64) || defined(__SSE2__)
                    if constexpr(simd) {
                        // Two disjoint eight-byte loads. Never read a full
                        // vector past either candidate or the block boundary.
                        auto pair=_mm_set_epi64x(large,small);
                        auto eq=_mm_cmpeq_epi8(pair,_mm_set1_epi64x(word));
                        unsigned mismatch=unsigned(~_mm_movemask_epi8(eq));
                        smallHit=validSmall & ((mismatch & (cur-old<limit?15u:31u))==0);
                        longHit=validBig & ((mismatch&0xff00u)==0);
                    } else
#endif
                    {
                        const U64 mask=cur-old<limit?0xffffffffULL:0xffffffffffULL;
                        smallHit=validSmall & (((word^small)&mask)==0);
                        longHit=validBig & (large==word);
                    }
                    if(longHit) {
                        candidate=base+big;
                        len=8;
                    }
                } else if constexpr(dual) {
                    if(big>=low && big<cur && MEM_read64(base+big)==MEM_read64(p)) {
                        candidate=base+big;
                        len=8;
                    }
                }
                if(candidate==p) {
                    auto match=[&](U32 offset,const BYTE* pos) {
                        bool ok=offset-low<U32(pos-base)-low;
                        if constexpr(policy==validBranch) {
                            if(!ok)return 0;
                            return int(MEM_read32(base+offset)==MEM_read32(pos));
                        }
                        auto safe=base+(ok?offset:(policy==localFallback?cur:low));
                        if constexpr(reuse)return ok & (MEM_readLE32(safe)==U32(pos==p?key:key>>8));
                        if constexpr(price) {
                            // Price a four-byte prefix without logarithms. For
                            // expensive offsets require a fifth equal byte.
                            constexpr U32 fixedLimit=distanceLimit(price-1);
                            const U32 dist=U32(pos-base)-offset;
                            auto diff=MEM_readLE64(safe)^MEM_readLE64(pos);
                            return ok & ((diff & (dist<fixedLimit ? 0xffffffffULL:0xffffffffffULL))==0);
                        }
                        if constexpr(minLen==4)return ok & (MEM_read32(safe)==MEM_read32(pos));
                        else return ok & (((MEM_readLE64(safe) ^ MEM_readLE64(pos)) << (64-8*minLen)) == 0);
                    };
                    bool secondHit=false;
                    if constexpr(policy==validPair) {
                        // The common path can load both addresses without a
                        // dependency on a conditional pointer selection.
                        if((old-low<cur-low) & (next-low<cur+1-low)) {
                            smallHit=MEM_read32(base+old)==MEM_read32(p);
                            secondHit=MEM_read32(base+next)==MEM_read32(p+1);
                        } else {
                            smallHit=match(old,p);
                            secondHit=match(next,p+1);
                        }
                    } else if constexpr(eager) {
                        smallHit=match(old,p);
                        secondHit=match(next,p+1);
                    }
                    if((probe || eager || policy==validPair)?smallHit:match(old,p)) {
                        candidate=base+old;
                        if constexpr(dual)if(p<stop) {
                            auto nextLong=ms->hashTable[wide(p+1)];
                            if(nextLong>=low && nextLong<=cur && MEM_read64(base+nextLong)==MEM_read64(p+1)) {
                                hit=p+1;candidate=base+nextLong;len=8;
                            }
                        }
                    } else {
                        if constexpr(policy==delayedProbe)prepareNext();
                        if(paired && ((eager || policy==validPair)?secondHit:match(next,p+1))) {
                            hit=p+1;candidate=base+next;
                        } else {
                            if(advance>size_t(stop-p))break;
                            p+=advance;
                            continue;
                        }
                    }
                }
                if constexpr(reverse) {
                    // Prefix bytes before anchor may be read for comparison,
                    // but can never be included in the emitted match.
                    if(policy!=reverseGuard || (hit>anchor && candidate>floor && hit[-1]==candidate[-1])) {
                        while(candidate-floor>=8 && (policy==reverseClamp ? hit>anchor : hit-anchor>=8)) {
                            const U64 diff=MEM_readLE64(hit-8)^MEM_readLE64(candidate-8);
                            unsigned back=diff?ZSTD_countLeadingZeros64(diff)/8:8;
                            if constexpr(policy==reverseClamp)back=std::min(back,unsigned(hit-anchor));
                            hit-=back;candidate-=back;len+=back;
                            if(back<8)break;
                        }
                        while(hit>anchor && candidate>floor && hit[-1]==candidate[-1]) {
                            --hit;--candidate;++len;
                        }
                    }
                } else while(hit>anchor && candidate>floor && hit[-1]==candidate[-1]) {
                    --hit;--candidate;++len;
                }
            }
        }
emit_match:
        auto distance=U32(hit-candidate);
        auto literals=size_t(hit-anchor);
        U32 code=REPCODE1_TO_OFFBASE;
        // Without literals Zstd repcode 1 denotes the second distance.
        if(distance!=(literals?recent:previous)) {
            code=OFFSET_TO_OFFBASE(distance);
            third=previous;previous=recent;recent=distance;
        } else if(!literals)std::swap(recent,previous);
        len+=unsigned(ZSTD_count(hit+len,candidate+len,end));
        emit(literals,code,len);
        if constexpr(dynamic)if(((out-seq->sequencesStart)&1023)==128)limit=blockLimit(out);
        anchor=hit+len;
        if(anchor<=stop) {
            if constexpr(split) {
                table[hash(p+2)]=U32(p+2-base);
                ms->hashTable[wide(anchor-2)]=U32(anchor-2-base);
            } else {
                if constexpr(policy==sharedIndex)table[hashWord(key>>16)]=cur+2;
                else if constexpr(policy!=onlyEnd && policy!=noInterior)index(p+2);
                if constexpr(policy!=onlyStart && policy!=noInterior)index(anchor-2);
            }
            while(anchor<=stop && previous && previous<=size_t(anchor-floor) &&
                  MEM_read32(anchor)==MEM_read32(anchor-previous)) {
                auto run=4+ZSTD_count(anchor+4,anchor-previous+4,end);
                index(anchor);
                emit(0,REPCODE1_TO_OFFBASE,run);
                std::swap(recent,previous);
                anchor+=run;
            }
        }
        if constexpr(once) {
            // Hand off only at a literal-free boundary. The suffix has the
            // same end address and window, and consumes the updated repcodes.
            if(anchor-first>=8192 && end-anchor>=4096) {
                auto bytes=unsigned(anchor-first);
                auto literals=unsigned(lit-seq->lit);
                auto commands=unsigned(out-seq->sequences);
                auto jump=feedbackStride(denseStride,bytes,literals,commands);
                if(policy==onceTight && jump==2 && bytes-literals>=7*commands)jump=3;
                seq->lit=lit;seq->sequences=out;
                rep[0]=recent;rep[1]=previous;rep[2]=third;
                if constexpr(sampleShort) {
                    // At most 64 already emitted commands. A changed hash
                    // width leaves stale slots, so keep the range and full
                    // prefix checks of the regular paired matcher.
                    const unsigned n=std::min(commands,64u);
                    unsigned shorts=0;
                    for(unsigned i=0;i<n;++i)shorts+=previousOut[i].mlBase<8-MINMATCH;
                    if(allowWide(policy,shorts,n))
                        return search<8,3,false,true,shift,4,0,packedSeq>(ms,seq,rep,anchor,size_t(end-anchor));
                    if(policy!=protectShort || jump!=2)jump=3;
                }
                auto suffix=[&]<unsigned spacing>() {
                    return search<mls,spacing,false,true,shift,4,0,packedSeq>(ms,seq,rep,anchor,size_t(end-anchor));
                };
                if(jump==2)return suffix.template operator()<2>();
                if(jump==4)return suffix.template operator()<4>();
                if(jump==6)return suffix.template operator()<6>();
                return suffix.template operator()<3>();
            }
        }
        if constexpr(feedback) {
            // Measure whole commands, including repcodes. Do not carry
            // observations into another file, context or worker.
            if(anchor-checkpoint>=8192) {
                stride=feedbackStride(policy,unsigned(anchor-checkpoint),
                                      unsigned(lit-previousLit),unsigned(out-previousOut));
                checkpoint=anchor;
                previousLit=lit;
                previousOut=out;
            }
        }
        if constexpr(pipeline)pending=nullptr;
        p=anchor;
    }
finished:
    seq->lit=lit;seq->sequences=out;
    rep[0]=recent;rep[1]=previous;rep[2]=third;
    return size_t(end-anchor);
}
// Both Zstd profiles use the same dispatch table. The stride shift follows
// the original profile even when the lookup key is widened or shortened.
template<unsigned width,Mode mode>
static constexpr auto pairedFinder() {
    constexpr unsigned key=mode==halfShort || mode==halfFour ? width-1 :
        mode==longerKey || mode==longerTwice ? width+1 :
        mode==longestKey ? width+2 :
        mode==fastSeven && width==5 ? 7 :
        ((mode==compactEight || mode==onceWide) && width==6) || (mode==fastEight && width==5) ? 8 : width;
    constexpr unsigned step=mode==fourStep || mode==fourSkip || mode==halfFour ? 4 : 3;
    constexpr unsigned shift=mode==earlySkip || mode==fourSkip ? 4 : width+1;
    constexpr Mode policy=mode==denseRestore ? denseStride : (mode>=lookahead && mode<=packedShort) ||
        (mode>=sharedWord && mode<=localFallback) ||
        (mode>=onlyStart && mode<=noInterior) ||
        (mode>=longStride && mode<=protectShort) || mode==jumpPair ? mode : packedSeq;
    return &search<key,step,false,true,shift,4,0,policy>;
}
template<unsigned width,size_t... i>
static constexpr auto pairedFinders(std::index_sequence<i...>) {
    return std::array{pairedFinder<width,Mode(lookahead+i)>()...};
}
template<unsigned width>
static constexpr auto pairedTable=pairedFinders<width>(std::make_index_sequence<variants-lookahead>{});
}
extern "C" size_t ZSTD_compressBlock_fast(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,const void* src,size_t n) {
    return finder::profile(0,ms->cParams.minMatch,seq,n,[&] {
        auto v=finder::currentMode();
        if(ms->cParams.minMatch==5) {
            if(v==finder::balanced)return finder::search<5,2,false,true,9,5>(ms,seq,rep,src,n);
            if(v>=finder::lookahead && v<finder::variants)
                return finder::pairedTable<5>[v-finder::lookahead](ms,seq,rep,src,n);
            if(v==finder::stride3 || (v>=finder::sprint && v<=finder::sparseProbe))return finder::search<5,3,false,true>(ms,seq,rep,src,n);
            if(v==finder::stride4)return finder::search<5,4,false,true>(ms,seq,rep,src,n);
            if(v==finder::compact)return finder::search<4,2,false,true,7>(ms,seq,rep,src,n);
            if(v==finder::priced)return finder::search<4,2,false,true,7,4,1>(ms,seq,rep,src,n);
            if(v==finder::pricedFast || (v>=finder::parallelProbe && v<=finder::splitIndex))return finder::search<5,2,false,true,9,4,2>(ms,seq,rep,src,n);
            if(v==finder::pricedDense)return finder::search<4,2,false,true,8,4,2>(ms,seq,rep,src,n);
        }
        return ast_reference_fast(ms,seq,rep,src,n);
    });
}
extern "C" size_t ZSTD_compressBlock_doubleFast(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,const void* src,size_t n) {
    return finder::profile(1,ms->cParams.minMatch,seq,n,[&] {
        auto v=finder::currentMode();
        if(ms->cParams.minMatch==6) {
            if(v==finder::dense)return finder::search<5,1,true,false,7,5>(ms,seq,rep,src,n);
            if(v==finder::compact)return finder::search<4,1,true>(ms,seq,rep,src,n);
            if(v==finder::priced)return finder::search<4,1,true,false,6,4,1>(ms,seq,rep,src,n);
            if(v==finder::pricedFast)return finder::search<4,1,true,false,7,4,1>(ms,seq,rep,src,n);
            if(v==finder::pricedDense)return finder::search<4,1,true,false,7,4,2>(ms,seq,rep,src,n);
            if(v==finder::parallelProbe)return finder::search<4,1,true,false,7,4,1,finder::parallelProbe>(ms,seq,rep,src,n);
            if(v==finder::adaptiveProbe)return finder::search<4,1,true,false,7,4,1,finder::adaptiveProbe>(ms,seq,rep,src,n);
            if(v==finder::vectorProbe)return finder::search<4,1,true,false,7,4,1,finder::vectorProbe>(ms,seq,rep,src,n);
            if(v==finder::adaptiveVector)return finder::search<4,1,true,false,7,4,1,finder::adaptiveVector>(ms,seq,rep,src,n);
            if(v==finder::splitIndex)return finder::search<4,1,true,false,7,4,1,finder::splitIndex>(ms,seq,rep,src,n);
            if(v==finder::sprint)return finder::search<5,1,true,false,7,4,1,finder::splitIndex>(ms,seq,rep,src,n);
            if(v==finder::skipProbe)return finder::search<6,3,false,true,7>(ms,seq,rep,src,n);
            if(v==finder::sparseProbe)return finder::search<6,2,false,true,7>(ms,seq,rep,src,n);
            if(v>=finder::lookahead && v<finder::variants)
                return finder::pairedTable<6>[v-finder::lookahead](ms,seq,rep,src,n);
        }
        return ast_reference_double(ms,seq,rep,src,n);
    });
}
