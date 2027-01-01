// Private scratch for the one-shot benchmark. No pointer is retained
// across frames. Entry locations are frame-relative, one-based.
#include <vector>
#ifdef EXTEND_SLOT
#include "match-end.hpp"
#ifdef MATCH_LINES
#include "match-lines.hpp"
#endif
#endif
#ifdef MISS_AUDIT
#include "miss-audit.hpp"
#endif
#ifdef ROUTE_METER
#include "route-meter.hpp"
#endif
#ifdef RETAINED_TRACE
#include <cstring>
#endif
#include <bit>
#if defined(LAB_WALK) && (defined(__AVX2__) || defined(_M_AVX2))
#include <immintrin.h>
#endif
#ifdef LAB_SEGMENTS
#include "overlap.hpp"
#endif
#ifdef ISLAND_PROBE
#include "gap-anchor.hpp"
#ifdef RIDGE_LAB
#include "ridge.hpp"
#endif
#endif
#ifdef JOIN_DIRECT
#include "join-direct.hpp"
#ifdef LINK_SLOT
#include "link-slot.hpp"
#ifdef ROUTE_SLOT
#include "route-slot.hpp"
#endif
#endif
#endif
#ifdef JOIN_TEXT
#include "../ast-engine/compact_count.hpp"
#include "join-tag.hpp"
#endif
#ifdef JOIN_ORBIT
#include "join-search.hpp"
#endif
namespace slots {
#ifdef RETAINED_TRACE
// Single-threaded diagnostic only. Observe both slots before either write.
using Observer=void(*)(U32,U32,U32,U32,U32,U32);
static Observer observe;
extern "C" __declspec(dllexport) void retainedSet(Observer f){observe=f;}
// Offline teacher only. A mark of 1 nominates an extra pair. Larger
// marks also offer a verified distance. Neither can force a copy.
static const U32* leads;
static U32 redirects,offers,missing;
extern "C" __declspec(dllexport) void leadSet(const U32* v,U32* counts){
    if(counts){counts[0]=redirects;counts[1]=offers;counts[2]=missing;}
    leads=v;
    redirects=offers=missing=0;
}
#endif
#ifdef LAB_WALK
#include "walk-lab.hpp"
#include "gap-lab.hpp"
#include "reuse-audit.hpp"
#include "reach-lab.hpp"
#endif
#include "backfill.hpp"
struct Workspace{
#ifdef JOIN_TEXT
    bool text=false;
#endif
    std::vector<U64> wide;
    std::vector<U32> narrow;
    const BYTE* frame=nullptr;
    U32 bias=0;
    bool longRuns=false;
};
static thread_local Workspace w;
// Only the offline replay parser instantiates the tracing branches.
// Top bits store 0 for an insertion, 1/2/3 for a missed/hit/repeat pair.
static thread_local std::vector<U32> visits;
extern "C" void resetVisits(){visits.clear();}
extern "C" const U32* readVisits(size_t* n){*n=visits.size();return visits.data();}
constexpr unsigned tagWidth(unsigned mode){
    if(mode>=303 && mode<=312)return 48;
    if(mode>=291 && mode<=302){
        constexpr unsigned widths[]={48,48,40,52,48,52,48,52,48,52,48,52};
        return widths[mode-291];
    }
    if(mode>=277 && mode<=279)return 50+2*(mode-277);
    if(mode>=281 && mode<=290){
        constexpr unsigned widths[]={40,42,44,46,48,49,51,53,55,56};
        return widths[mode-281];
    }
    return 0;
}
extern "C" void researchIndexEnd(){
#ifdef JOIN_TAG
    joined::origin=nullptr;
#endif
#ifdef JOIN_DIRECT
    joined::source=nullptr;
#endif
    w.frame=nullptr;
}
constexpr unsigned bits=17;
constexpr size_t count=1u<<bits;
// In the text-only variants both the table allocation and the parser
// specialization must use the same log and entry width.
constexpr unsigned textLog(unsigned id){
    return id<430?16+(id-418)/4:id==430?15:id==431?17:18;
}
constexpr unsigned slotLog(unsigned mode){
    if(mode>=291 && mode<=302)return mode==291 || mode==293 || mode==294?17:18;
    if(mode==273 || mode==274)return 19;
    if(mode>=303 && mode<=312)return mode>=311?19:18;
    if(mode>=265 && mode<=290)return 18;
    return mode>=253 && mode<=264 ? 15+(mode-253)%4 : bits;
}
extern "C" void researchIndexStart(const BYTE* frame,unsigned mode){
    w.frame=frame;
#ifdef JOIN_TEXT
    // Mode 262 is the existing printable-data decision. This is
    // one frame-wide choice. Never mix table layouts inside a frame.
    w.text=mode==262 && joined::duoMode==4;
    if(w.text){w.narrow.assign((1u<<15)+(1u<<13),0);return;}
#endif
#ifdef JOIN_TAG
    joined::origin=frame;
#endif
#ifdef JOIN_ORBIT
    if(joined::start(w.narrow,mode))return;
#endif
#ifdef LAB_WALK
    gapLab::sparse=false;
    gapLab::history={};
#if !defined(WALK_FIXED) || WALK_FIXED==799
    if(walk::method==799)reach::stats.used=0;
#endif
#if !defined(WALK_FIXED) || WALK_FIXED==762
    if(walk::method==762 && mode==290 && segment::variant==573)reuseAudit::trace.begin(frame);
#endif
    if(mode==290 && segment::variant==573 && walk::method>=800 && walk::method<=823){
        reach::start(w.narrow,walk::method);return;
    }
    if(mode==290 && segment::variant==573 && walk::method>=787 && walk::method<=798){
        w.narrow.assign((walk::method<793?3u:4u)<<16,0);
        return;
    }
    if(mode==290 && segment::variant==573 && walk::method>=775 && walk::method<=786){
        constexpr unsigned sizes[]={1u<<17,((1u<<18)*2+2)/3,3u<<16,1u<<18};
        const auto arm=walk::method-775;
        // Reserve a guard byte for the final unaligned 32-bit load.
        auto n=sizes[arm/3];
        w.narrow.assign(arm%3?(n*3+4)/4:n,0);
        return;
    }
    if((mode==285 || mode==290) && segment::variant==573 &&
       (walk::method==650 || walk::method==651 || walk::method==653 ||
        (mode==290 && (walk::method==654 || walk::method==655 || walk::method==799 ||
                       (walk::method>=661 && walk::method<=774))))){
        w.narrow.assign(1u<<17,0);return;
    }
#endif
#ifdef LAB_SEGMENTS
    if(segment::variant==347)writeAudit::trace.clear(slotLog(mode));
    if(mode==285 && segment::variant>=473 && segment::variant<=484){
        w.narrow.assign(1u<<(((segment::variant-473)/4)==1?17:18),0);return;
    }
    if(mode==262 && segment::variant>=433 && segment::variant<=446){
        w.narrow.assign(1u<<textLog(420),0);return;
    }
    if(mode==285 && (segment::variant==445 || segment::variant==446)){
        w.wide.assign(1u<<18,0);return;
    }
    if(mode==262 && segment::variant>=418 && segment::variant<=432){
        const auto slots=size_t(1)<<textLog(segment::variant);
        if(segment::variant<430)w.narrow.assign(slots,0);
        else {w.bias=0;w.wide.assign(slots,0);}
        return;
    }
#endif
    if(mode==314){w.longRuns=false;w.narrow.assign(1u<<18,0);}
    else if(mode==311 || mode==312)w.narrow.assign((mode==311?5u:6u)<<16,0);
    else if((mode>=277 && mode<=290) || (mode>=295 && mode<=310))w.narrow.assign(1u<<18,0);
    else if(mode==191 || mode==192 || mode==200 || mode==201)w.narrow.assign(count,0);
    else if(mode==205){
        // Frame-relative one-based positions never reach 2^22, because
        // a slot always needs at least eight remaining bytes. On wrap,
        // erase all generations before reusing positions from generation 0.
        const bool entering=!w.bias;
        w.bias+=1u<<22;
        if(entering || !w.bias || w.wide.size()!=count)w.wide.assign(count,0);
    }else{
        w.bias=0;
        w.wide.assign(mode==274?3u<<17:size_t(1)<<slotLog(mode),0);
    }
}
// For two 48-bit words with the same bottom 32 bits, their difference
// is a multiple of 2^32. Multiplication by an odd value modulo 2^48
// preserves divisibility and cannot turn a nonzero difference into 0.
// Thus the upper 17 product bits (the slot) plus the low 32 input bits
// uniquely determine the entire six-byte input. The same holds if we
// store the low 32 bits of the product instead.
static_assert((prime6bytes&1)!=0);
template<unsigned mode,bool tracing=false,unsigned experiment=0,unsigned store=0,unsigned strideTest=0,bool directTape=false,unsigned route=0>
static size_t parse(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,const void* src,size_t len){
    constexpr unsigned policy=experiment>=576 && experiment<=657?573:experiment;
#ifdef LINK_SLOT
    constexpr bool linkEligible=policy==573
#ifdef LINK_ALL
        || (mode==290 && policy==420)
#endif
        ;
    if constexpr(!directTape && (mode==285 || mode==290) && linkEligible && !store && !strideTest && !tracing){
        if(joined::duoMode==4 && len<=131072 && seq->sequences==seq->sequencesStart){
#if defined(ROUTE_SCREEN)
#if defined(EXTEND_MASK)
            static_assert(EXTEND_SLOT==0 && ROUTE_SLOT==179);
            // Text changes only the reduction of two 32-byte masks.
            // On shorter-key routes arms 0 and 1 execute identical code.
            if constexpr(experiment==420){
                if(linked::routeId)
                    return parse<mode,false,experiment,0,0,true,179+256*8>(ms,seq,rep,src,len);
                return parse<mode,false,experiment,0,0,true,179+256*7>(ms,seq,rep,src,len);
            }else{
                if(linked::routeId==2)
                    return parse<mode,false,experiment,0,0,true,179+256*5>(ms,seq,rep,src,len);
                return parse<mode,false,experiment,0,0,true,179+256*6>(ms,seq,rep,src,len);
            }
#elif defined(EXTEND_MIX)
            // 0 original, 1 wide on all searches, 2 wide on text only.
            // Share each specialization across policies with the same action.
            static_assert(EXTEND_SLOT==0 && ROUTE_SLOT==179);
            if(linked::routeId==1 || (experiment==420 && linked::routeId==2))
                return parse<mode,false,experiment,0,0,true,179+256*(experiment==420?7:6)>(ms,seq,rep,src,len);
            return parse<mode,false,experiment,0,0,true,179>(ms,seq,rep,src,len);
#else
#if defined(EXTEND_SLOT)
#define CHOOSE(K) case K:return parse<mode,false,experiment,0,0,true,179+256*(K)>(ms,seq,rep,src,len)
#elif defined(MISS_PHASE)
#define CHOOSE(K) case K:return parse<mode,false,experiment,0,0,true,139+8*(experiment==650?(K):0)>(ms,seq,rep,src,len)
#elif defined(MISS_VARIANTS)
#define CHOOSE(K) case K:return parse<mode,false,experiment,0,0,true,(K)?131+8*(K):83>(ms,seq,rep,src,len)
#elif defined(SCOUT_SLOT)
#define CHOOSE(K) case K:return parse<mode,false,experiment,0,0,true,(K)?67+8*(K):3>(ms,seq,rep,src,len)
#elif defined(DUET_SLOT)
#define CHOOSE(K) case K:return parse<mode,false,experiment,0,0,true,3+8*((K)==7?8:(K))>(ms,seq,rep,src,len)
#elif defined(RELAY_SLOT)
#define CHOOSE(K) case K:return parse<mode,false,experiment,0,0,true,3+8*(K)>(ms,seq,rep,src,len)
#else
#define CHOOSE(K) case K:return parse<mode,false,experiment,0,0,true,K>(ms,seq,rep,src,len)
#endif
            switch(linked::routeId){
#if defined(RELAY_SLOT) || defined(DUET_SLOT) || defined(SCOUT_SLOT)
                CHOOSE(0);
#endif
                CHOOSE(1);CHOOSE(2);CHOOSE(3);CHOOSE(4);CHOOSE(5);CHOOSE(6);CHOOSE(7);
            }
#undef CHOOSE
#endif
#elif defined(SCOUT_DUAL)
            static_assert(ROUTE_SLOT==139);
            if(linked::compactCore)
                return parse<mode,false,experiment,0,0,true,187>(ms,seq,rep,src,len);
            return parse<mode,false,experiment,0,0,true,139>(ms,seq,rep,src,len);
#elif defined(ROUTE_SLOT)
            return parse<mode,false,experiment,0,0,true,ROUTE_SLOT>(ms,seq,rep,src,len);
#endif
            return parse<mode,false,experiment,0,0,true>(ms,seq,rep,src,len);
        }
    }
#endif
    if(ms->cParams.hashLog!=bits && !(mode>=203 && ms->cParams.hashLog==ZSTD_HASHLOG_MIN))
        return weave<6,6,2,true,6,Check::forward>(ms,seq,rep,src,len);
    constexpr bool tagged=tagWidth(mode)!=0;
    constexpr bool compact=mode==191 || mode==192 || mode==200 || mode==201 || tagged;
    // The 17-bit slot leaves exactly 31 bits to identify its key. Use
    // bit 31 for presence so an empty zero slot can never hit.
    constexpr bool present=(mode>=196 && mode<=198) || mode==202;
    constexpr bool paired=mode>=291 && mode<=294;
    constexpr bool wideKey=policy==445 || policy==446;
    constexpr bool deltaTest=policy>=433 && policy<=444;
    using Entry=std::conditional_t<compact && !paired && !wideKey,U32,U64>;
    Entry* table;
    if constexpr(compact && !paired && !wideKey)table=w.narrow.data();
    else table=w.wide.data();
    const BYTE* frame=w.frame;
    const BYTE* anchor=static_cast<const BYTE*>(src);
    const BYTE* end=anchor+len;
    const BYTE* base=ms->window.base;
    const BYTE* first=base+ZSTD_getLowestPrefixIndex(ms,U32(end-base),ms->cParams.windowLog);
    const U32 lower=U32(first-frame)+1;
#ifdef LAB_WALK
    auto& stats=walk::events[mode==290];
    // Positions in this table are one-based and restricted to the current
    // contiguous input. Every pair sees both old entries before either store.
    // Even the shortest advance consumes two bytes. A hit consumes at least
    // six, and both backfills are strictly before the next position.
    constexpr bool packedLab=(experiment>=617 && experiment<=628) || (experiment>=642 && experiment<=657);
    constexpr bool lowTag=experiment>=621 && experiment<=624;
    constexpr bool eager=experiment==623 || experiment==624 || experiment==627 || experiment==628;
    if constexpr(packedLab){
        static_assert(mode==285 || mode==290);
        if(first!=frame || size_t(end-frame)>(1u<<22))
            return weave<6,6,2,true,6,Check::forward>(ms,seq,rep,src,len);
    }
    constexpr bool buffered=experiment==608 || experiment==609 || experiment==615 || experiment==616;
    auto target=seq;
    SeqStore_t local;
    if constexpr(buffered){
        local=*seq;
        seq=&local;
    }
#endif
    if constexpr(deltaTest || wideKey){
        static_assert(mode==285);
        if(first>anchor || size_t(end-frame)>(1u<<22))return len;
    }
#ifdef JOIN_DIRECT
    const bool explicitDistance=joined::startDirect(seq);
#ifdef LINK_SLOT
    linked::Tape* tape=nullptr;
    if constexpr(directTape)tape=linked::beginTape(seq);
#ifdef ROUTE_SLOT
    linked::Local<route> localRoute;
    if constexpr(route)localRoute.start(tape,seq);
#endif
#endif
#else
    constexpr bool explicitDistance=false;
#endif
    // As for six bytes, the low 32 and the high 17 product bits
    // identify all five bytes. Keep the same footprint and probes.
    static_assert((prime5bytes&1)!=0);
    constexpr bool edges=mode==223 || mode==224;
    constexpr bool textTest=policy>=418 && policy<=432;
    constexpr bool tiled=policy>=473 && policy<=484;
    constexpr bool sparseProbe=strideTest>=738 && strideTest<=761;
    constexpr bool density=strideTest>=775 && strideTest<=786;
    constexpr unsigned layout=density?(strideTest-775)%3:0;
    constexpr bool paced=strideTest>=787 && strideTest<=798;
    constexpr unsigned scale=density?(strideTest-775)/3:paced?2+(strideTest>=793):0;
    constexpr bool growing=strideTest>=800 && strideTest<=802;
    constexpr unsigned log=growing?16+(strideTest-800):scale?18:strideTest>=750 && strideTest<=761?17-(strideTest-750)%3:
        strideTest>=738 && strideTest<=741?17-(strideTest-738):
        strideTest>=742 && strideTest<=745?18-(strideTest-742):
        (experiment==650 || experiment==651 || experiment==653 || experiment==655)?17:
        tiled && policy>=477 && policy<=480?17:textTest?textLog(policy):slotLog(mode);
    constexpr bool five=(mode>=219 && mode<=228) || (mode>=235 && mode<=252 && mode%2==0)
                         || (mode>=253 && mode<=256);
    constexpr bool seven=(mode>=261 && mode<=276) || tagged;
    constexpr bool centered=policy>=390 && policy<=403;
    constexpr bool leftOnly=policy==390 || policy==393 || policy==395 || policy==397 ||
                            policy==399 || policy==401 || policy==403;
    constexpr bool spacing=policy>=552 && policy<=565;
    constexpr bool extent=policy>=566 && policy<=575;
    constexpr unsigned keyBits=spacing?56:tiled?48+4*((policy-473)%4):centered && policy!=392?40:tagged?tagWidth(mode):mode>=266 && mode<=272?49+mode-266:56;
    constexpr bool prefixTest=experiment>=630 && experiment<=653;
    constexpr unsigned probeBits=keyBits-(prefixTest?8:0);
    constexpr bool longTag=seven || (log==15 && !five);
    static_assert((prime7bytes&1)!=0);
    // Sparse 285 stores only a tag and position. All six source bytes
    // are checked explicitly even when a different table size was used.
    static_assert(sparseProbe ? (mode==285 && keyBits==48 && tagged) :
                  (seven?56:five?40:48)<=log+(longTag?41:32));
    constexpr bool neighbor=mode>=245 && mode<=248;
    constexpr unsigned width=five?5:6;
    auto index=[](U64 x){
        if constexpr(prefixTest){
            // Select the extra byte by prefix content, independent of phase.
            // A full check on the shortened key is still mandatory.
            if constexpr(experiment>=637 && experiment<=641){
                constexpr unsigned shift=experiment<=638?probeBits-8:experiment==639?0:8;
                bool wide=BYTE(x>>shift)==0;
                if constexpr(experiment==638 || experiment==640)wide=!wide;
                if constexpr(experiment==641)wide=U32(x)==0 || BYTE(x>>16)==0;
                const U64 mask=((U64(1)<<probeBits)-1) | (U64(0)-U64(wide));
                return ((x&mask)*prime7bytes)<<(64-keyBits);
            }
            return (x*prime7bytes)<<(64-probeBits);
        }
        if constexpr(mode==309)return (x*prime6bytes)<<(64-48);
        else if constexpr(mode==310){
            const U32 folded=U32(x)^U32((x>>32)&65535);
            return U64(folded*2654435761u)<<32;
        }else if constexpr(seven)return (x*prime7bytes)<<(64-keyBits);
        else if constexpr(five)return (x*prime5bytes)<<(64-40);
        else return (x*prime6bytes)<<(64-48);
    };
    const U32 bias=mode==205?w.bias:0;
    auto encode=[bias,frame](U64 x,U64 h,U32 pos)->Entry{
        if constexpr(wideKey)return (x<<32)|pos;
        if constexpr(tagged){
#ifdef LAB_WALK
            if constexpr(lowTag)return ((pos-1)<<10)|(U32(h>>36)&1022u)|1;
            if constexpr(layout)return (U32(h>>(64-log-2))<<22)|pos;
            if constexpr(growing){
                static_assert(probeBits==48 && log>=16);
                return (U32(h>>38)<<23)|0x400000u|(pos-1);
            }
            if constexpr(experiment>=642 && experiment<=657){
                // Keep nine contiguous fingerprint bits below the slot.
                return (U32(h>>(64-log-9))<<23)|0x400000u|(pos-1);
            }
            if constexpr(experiment>=619 && experiment<=628){
                // Use nine fingerprint bits and one occupancy bit. A zero
                // entry never passes. An eager read of zero uses frame[0].
                constexpr U32 mark=experiment>=625?0x80000000u:0x400000u;
                return (U32(h>>36)<<22)|mark|(pos-1);
            }
#endif
            // Keep 10 additional product bits and a 22-bit position.
            // Every insertion needs eight accessible bytes, so a one-based
            // position in a 4 MiB frame fits. Verify the key after a tag hit.
            if constexpr(mode>=305 && mode<=308){
                return (U32(x>>(mode==305?0:mode==306?38:mode==307?16:24))<<22)|pos;
            }else if constexpr(mode>=311 && mode<=312)return (U32(h>>35)<<22)|pos;
            else return (U32(h>>36)<<22)|pos;
        }else if constexpr(longTag){
            // At least 15 high product bits and 41 low word bits
            // identify all 56 bits. A frame fits in 23 position bits.
            return (x<<23)|pos;
        }else if constexpr(edges){
            // Upper 24 bits plus the slot identify the five-byte key.
            // Remember both neighbors without touching frame[-1].
            const U64 prev=pos>1 ? frame[pos-2] : 0;
            return (x<<40)|(prev<<32)|((x>>16)&0xff000000ULL)|pos;
        }else if constexpr(neighbor){
            return (x<<32) | (((x>>(8*width))&255)<<24) | pos;
        }else if constexpr(compact){
            const U32 mark=(mode==191 || mode==201)?U32(h>>16):U32(x);
            return (mark<<24)|pos;
        }else{
            U32 mark=(mode==190 || mode==197)?U32(h>>16):U32(x);
            if constexpr(present)mark|=0x80000000u;
            return (U64(mark)<<32)|(pos+bias);
        }
    };
    auto bucket=[](U64 hash){
#ifdef RIDGE_LAB
        if constexpr(strideTest==715)return hash>>(64-log+ridge::shrink());
#endif
        const auto bucket=hash>>(64-log);
        // Merge at most two adjacent buckets. Their low 56 product bits
        // differ by less than 2^38. Equal tags imply a multiple of 2^41.
        if constexpr(scale==1)return bucket*2/3;
        else if constexpr(scale==2)return bucket*3>>2;
        else if constexpr(mode==274 || mode==312)return bucket*3>>2;
        else if constexpr(mode==311)return bucket*5>>3;
        else return bucket;
    };
    // A pair retains the two most recently written distinct 10-bit
    // fingerprints. Always compare the original key before using a slot.
    constexpr bool priority=strideTest>=763 && strideTest<=774;
    auto write=[](Entry old,Entry value,unsigned origin=0)->Entry{
        if constexpr(priority){
            // Bit 31 is a one-use admission credit. The 17 bucket bits
            // and low source word alone suffice for this six-byte key.
            static_assert(probeBits==48 && log==17 && sizeof(Entry)==4);
            constexpr unsigned variant=strideTest-763;
            constexpr U32 credit=0x80000000u;
            bool same=((old^value)&0x7fc00000u)==0;
            bool earn=variant==6?origin==2:variant==7?origin!=2:
                variant==8?origin==0:variant==9?origin==1:
                variant==10?false:variant==11?true:same;
            bool protect=variant==1?origin==2:variant==2?origin!=2:
                variant==3?origin!=0:variant==4?origin!=1:true;
            if constexpr(variant==10)return same?old:value;
            const U32 marked=(value&~credit)|(U32(earn)<<31);
            if(variant==5 || variant==11)return old&credit?old&~credit:marked;
            return protect && (old&credit) && !same?old&~credit:marked;
        }
        if constexpr(paired){
            U32 next=((U32(old)^U32(value))>>22)?U32(old):U32(old>>32);
            return (U64(next)<<32)|value;
        }else return value;
    };
    auto pick=[](Entry old,Entry value)->Entry{
        if constexpr(paired)return ((U32(old)^U32(value))>>22)?U32(old>>32):U32(old);
        else return old;
    };
    auto cellAt=[&](size_t i)->decltype(auto){
        if constexpr(layout)return reinterpret_cast<BYTE*>(table)+3*i;
        else return (table[i]);
    };
    auto loadCell=[](auto cell)->Entry{
        if constexpr(layout)return MEM_readLE32(cell)&0xffffffu;
        else return cell;
    };
    auto stamp=[](BYTE* cell,U32 value){
        if constexpr(layout==1)MEM_writeLE24(cell,value);
        // Preserve the adjacent position, including a preceding paired write.
        else MEM_writeLE32(cell,(MEM_readLE32(cell)&0xff000000u)|(value&0xffffffu));
    };
    auto put=[&](const BYTE* p){
        if constexpr(tracing)visits.push_back(U32(p-frame));
        const U64 x=MEM_readLE64(p),h=index(x);
#if defined(LAB_WALK) && (!defined(WALK_FIXED) || WALK_FIXED==762)
        if constexpr(strideTest==762)reuseAudit::trace.put(p,h);
#endif
        auto&& cell=cellAt(bucket(h));
#ifdef RETAINED_TRACE
        if(observe)observe(U32(p-frame),0,0,0,strideTest,log);
#endif
        if constexpr(layout)stamp(cell,encode(x,h,U32(p-frame)+1));
        else cell=write(cell,encode(x,h,U32(p-frame)+1),2);
    };
    auto position=[bias](Entry x){
#ifdef LAB_WALK
        if constexpr(lowTag)return (U32(x)>>10)+1;
        if constexpr(layout)return U32(x)&0x3fffffu;
        if constexpr((experiment>=619 && experiment<=628) || (experiment>=642 && experiment<=657))
            return (U32(x)&0x3fffffu)+1;
#endif
        if constexpr(wideKey)return U32(x);
        if constexpr(tagged)return U32(x)&0x3fffffu;
        else if constexpr(longTag)return U32(x)&0x7fffffu;
        else return (compact || edges || neighbor)?(U32(x)&0xffffffu):U32(x)-bias;
    };
    U64 mismatch=0;
    // The valid interval is [tag | lower, tag | pos). Its width is
    // strictly smaller than 2^22. Unsigned subtraction also rejects zero.
    auto plausible=[lower](U32 old,U32 now){
        return now-old-1 < (now&0x3fffffu)-lower;
    };
    auto verify=[](const BYTE* here,const BYTE* prev){
        // Bucket and tag give the top 28 of 48 product bits. Equal low
        // 32 input bits imply equal low 32 product bits. The multiplier
        // is odd, so equality of the products implies equal keys.
        if constexpr(policy%2==0)return MEM_read32(here)==MEM_read32(prev);
        else return ((MEM_readLE64(here)^MEM_readLE64(prev))&0xffffffffffffULL)==0;
    };
    auto hit=[&](Entry old,Entry now,const BYTE* p){
        const U32 k=position(old);
        if constexpr(experiment>=642 && experiment<=657){
            static_assert(probeBits<=56 && log+9+32>=probeBits);
            if constexpr(layout){
                if(((old^now)&0xc00000u) || !k)return false;
            }else if constexpr(priority){
                if((old^now)&0x7fc00000u)return false;
            }else if(((old^now)>>22)!=0)return false;
            return MEM_read32(p)==MEM_read32(frame+(k-1));
        }else if constexpr(prefixTest){
            if(((old^now)>>22)!=0 || k<lower || k>=position(now))return false;
            auto previous=frame+(k-1);
            const U64 delta=MEM_readLE64(p)^MEM_readLE64(previous);
            if(delta&((U64(1)<<probeBits)-1))return false;
            if constexpr(experiment>=631 && experiment<=636){
                const bool full=BYTE(delta>>probeBits)==0;
                if constexpr(experiment==631)return full;
                if constexpr(experiment==632)return full || p-previous<=4096;
                if constexpr(experiment==633)return full || p-previous<=65536;
                if constexpr(experiment==634)return full || (p>anchor && previous>first && p[-1]==previous[-1]);
                if constexpr(experiment==635)return full || p-previous<=4096 ||
                    (p>anchor && previous>first && p[-1]==previous[-1]);
                if constexpr(experiment==636)return full || p>anchor;
            }
            return true;
        }
#ifdef LAB_WALK
        if constexpr(packedLab){
            constexpr U32 mask=lowTag?1023u:0xffc00000u;
            const bool tag=((old^now)&mask)==0;
            if constexpr(experiment==617){if(!tag || k<lower)return false;}
            if constexpr(experiment==618){if(!tag || !old)return false;}
            if constexpr(!eager && experiment>=619){if(!tag)return false;}
            // Hash and product tag cover at least 27 contiguous high bits
            // except with the high marker, where the 10th bit is omitted.
            // Use full byte checks on that route.
            auto prev=frame+(k-1);
            if constexpr(experiment>=619 && experiment<=624 && !(experiment&1))
                return bool(tag & (MEM_read32(p)==MEM_read32(prev)));
            return bool(tag & (((MEM_readLE64(p)^MEM_readLE64(prev))&((U64(1)<<keyBits)-1))==0));
        }
        if constexpr(experiment==604){
            ++stats.tagChecks;
            if(((old^now)>>22)==0 && k>=lower && k<position(now))++stats.sourceChecks;
        }
#endif
        if constexpr(wideKey){
            // 18 high product bits alone suffice with 32 low input bits.
            if constexpr(policy==445)return ((old^now)>>32)==0 && k>=lower && k<position(now);
            else return bool((((old^now)>>32)==0) & (k-lower<position(now)-lower));
        }else if constexpr(deltaTest){
            if constexpr(policy<=434){
                if(((old^now)>>22)!=0 || k<lower || k>=position(now))return false;
            }else if constexpr(policy==439 || policy==440){
                if(((old^now)>>22)!=0 || k-lower>=position(now)-lower)return false;
            }else if(!plausible(old,now))return false;
            if constexpr(policy==437 || policy==438)return verify(p,p-(now-old));
            else return verify(p,frame+(k-1));
        }
        // For these one-shot frames a committed position is always older
        // than both upcoming probes. No byte outside the prefix is admitted.
        if constexpr(mode==303 || mode==304){
            if(((old^now)>>22)!=0 || k<lower || k>=position(now))return false;
            mismatch=MEM_readLE64(p)^MEM_readLE64(frame+k-1);
            return (mismatch&0xffffffffffffULL)==0;
        }else if constexpr(tagged){
            return ((old^now)>>22)==0 && k>=lower && k<position(now) &&
                ((MEM_readLE64(p)^MEM_readLE64(frame+k-1))&((U64(1)<<keyBits)-1))==0;
        }else if constexpr(longTag){
            return ((old^now)>>23)==0 && k>=lower && k<position(now);
        }else if constexpr(edges){
            return ((old^now)>>40)==0 && k>=lower && k<position(now);
        }else if constexpr(present){
            return ((old^now)>>32)==0;
        }else if constexpr(mode==220 || mode==222){
            if(((old^now)>>32)!=0 || k<lower || k>=position(now))return false;
            if constexpr(mode==222)if(position(now)-k<=65536)return true;
            return p[5]==frame[k-1+5];
        }else if constexpr(mode==195 || mode>=203){
            return ((old^now)>>32)==0 && k>=lower && k<position(now);
        }else if constexpr(mode==199){
            return ((old^now)>>32)==0 && k && lookahead::six(p,frame+(k-1));
        }else if constexpr(mode==200 || mode==201){
            return ((old^now)>>24)==0 && k && lookahead::six(p,frame+(k-1));
        }else if constexpr(compact){
            return ((old^now)>>24)==0 && k>=lower && k<position(now) &&
                   lookahead::six(p,frame+(k-1));
        }else if constexpr(mode==188){
            return ((old^now)>>32)==0 && k>=lower && k<position(now) &&
                   lookahead::six(p,frame+(k-1));
        }else{
            return (((old^now)>>32)==0) & (k>=lower) & (k<position(now));
        }
    };
    U32 r0=rep[0],r1=rep[1],r2=rep[2];
#ifdef SCOUT_SLOT
#include "scout.inc"
#endif
#ifdef RIDGE_LAB
    ridge::Cursor cursor;
#endif
    auto p=anchor;
    while(end-p>=12){
#if defined(LAB_WALK) && (!defined(WALK_FIXED) || WALK_FIXED==669)
        if constexpr(store==669){
            ++gapLab::audit.count.rows[mode==290][gapLab::Audit::band(p-anchor)][gapLab::Audit::kind(p+2)].probes;
        }
#endif
        // On normalized data sample one more phase of the literal run.
        // Both probes read the previous table before either is installed.
        constexpr unsigned fixedGap=policy==557 || policy==558?3:
            (policy>=552 && policy<=554) || policy==556 || policy==565?2:1;
        U64 x=MEM_readLE64(p);
        constexpr bool split=strideTest>=718 && strideTest<=725;
        constexpr unsigned choices=split?strideTest-718:0;
        unsigned gap=fixedGap;
        if constexpr(choices&1)gap=1+unsigned(BYTE(x>>56)==0);
#ifdef LAB_WALK
        if constexpr(strideTest>=682 && strideTest<=693)gap=gapLab::right<strideTest>(x);
        if constexpr(strideTest>=726 && strideTest<=737)gap=gapLab::tail<strideTest>(x);
#endif
        U64 y=keyBits>56 || fixedGap>1?MEM_readLE64(p+gap):x>>(8*gap);
        if constexpr(strideTest==726)y=BYTE(x>>56)?x>>8:x>>16;
        if constexpr(strideTest==727)y=MEM_readLE64(p+gap);
        U64 h=index(x),g=index(y);
        if constexpr(strideTest==728)g=BYTE(x>>56)?index(x>>8):index(x>>16);
        if constexpr(strideTest==729){
            const U64 shortHash=index(x>>8);
            const U64 longHash=index(x>>16);
            g=shortHash^((shortHash^longHash)&(U64(0)-U64(gap-1)));
        }
        U32 pos=U32(p-frame)+1;
        auto&& a=cellAt(bucket(h));auto&& b=cellAt(bucket(g));
        const Entry l=encode(x,h,pos),r=encode(y,g,pos+gap);
        constexpr bool singleSparse=strideTest>=742 && strideTest<=745;
        constexpr bool partialSparse=strideTest>=746 && strideTest<=749;
        const bool omit=singleSparse || (partialSparse && size_t(p-anchor)>=(strideTest==746?16u:64u))
#ifdef RIDGE_LAB
            || (strideTest==715 && ridge::solo(size_t(p-anchor)))
#endif
            ;
        Entry left=pick(loadCell(a),l),right=omit?Entry(0):pick(loadCell(b),r);
#ifdef ROUTE_SLOT
        if constexpr(route&4)localRoute.drain(tape);
#endif
#ifdef RETAINED_TRACE
        if(observe)observe(pos-1,position(left),position(right),U32(gap),strideTest,log);
        if constexpr(mode==285 && policy==573){
            if(leads){
                auto suggest=[&](U32 at,Entry& old,Entry now,const BYTE* here){
                    U32 d=leads[at-1]-1;
                    if(d && d<=at-lower && at>=lower){
                        if(std::memcmp(here,here-d,6))std::abort();
                        ++offers;
                        if(!hit(old,now,here))++missing;
                        // Change only the local candidate. Normal bounds, six-byte
                        // verification and repeat priority still apply.
                        old=Entry((U32(now)&0xffc00000u)|(at-d));
                    }
                };
                suggest(pos,left,l,p);
                suggest(pos+1,right,r,p+1);
            }
        }
#endif
        // Read both old entries before committing either side. In the
        // single-probe controls the unused load can be optimized away.
        constexpr bool delayed=policy>=366 && policy<=370;
        if constexpr(layout){
            static_assert(probeBits==48 && log>=17 && experiment==650);
            stamp(a,l);stamp(b,r);
        }else if constexpr(centered && policy!=393 && policy!=394 && policy!=401 && policy!=402){
            if constexpr(leftOnly)a=l;
            else b=r;
        }else if constexpr(policy==362 || policy==371)a=l;
        else if constexpr(policy==363)b=r;
        else if constexpr(policy==364 || policy==365 || policy==373){
            bool second=policy==365?BYTE(y)<BYTE(x):U32(g>>16)<U32(h>>16);
            (second?b:a)=second?r:l;
        }else if constexpr(policy==374 || policy==375){
            a=l;
            if(p-anchor<(policy==374?16:32))b=r;
        }else if constexpr(!delayed && mode!=295 && mode!=296 && mode!=297 && mode!=298){
            a=write(a,l);
            if constexpr(split && ((choices&1)!=((choices>>1)&1))){
                // The lookup above saw both old entries. Only the second
                // insertion changes. Preserve left then right on aliases.
                unsigned where=1+unsigned((choices&2) && BYTE(x>>56)==0);
                U64 key=x>>(8*where),hash=index(key);
                table[bucket(hash)]=encode(key,hash,pos+where);
            }else if(!omit)b=write(b,r,1);
        }
        const BYTE* q;
        U32 distance,code;
        size_t known=4;
        bool extendedRight=false;
        bool fixed=false;
        constexpr unsigned ahead=policy==407 || policy==552 || policy==558?1:
            policy==408 || policy==554 || policy==556?3:policy==409?4:2;
        bool repeat=r0<=pos+ahead-lower && MEM_read32(p+ahead)==MEM_read32(p+ahead-r0);
#ifdef SCOUT_COUNT
        if constexpr(route){
            auto* f=routeMeter::counts+4;
            ++f[0];f[1]+=p==anchor;f[2]+=repeat;
            f[3]+=repeat && p==anchor;f[4]+=p-anchor>=16;
        }
#endif
#if defined(LAB_WALK) && (!defined(WALK_FIXED) || WALK_FIXED==762)
        if constexpr(strideTest==762)
            reuseAudit::trace.pair(p,anchor,end,h,g,left?position(left):0,right?position(right):0,
                                   repeat,hit(left,l,p),hit(right,r,p+1));
#endif
#ifdef LAB_WALK
        if constexpr(experiment==626 || experiment==628){
            // P+2 belongs to the already loaded 64-bit input word.
            const auto valid=r0<=pos+ahead-lower;
            auto from=valid?p+ahead-r0:p;
            repeat=valid & (U32(x>>16)==MEM_read32(from));
        }
#endif
#ifdef LAB_WALK
        if constexpr(experiment==629){
            auto& audit=prefixAudit::state;
            constexpr unsigned prefix=keyBits/8-1;
            bool lh=hit(left,l,p),rh=hit(right,r,p+1);
            audit.pair<prefix>(frame,first,p,anchor,end,bucket(h),bucket(g),repeat,lh,rh,
                lh?pos-position(left):pos+1-position(right));
            audit.put<prefix>(p,frame,bucket(h),0);
            audit.put<prefix>(p+1,frame,bucket(g),1);
        }
        if constexpr(experiment==604){
            ++stats.probes;
            stats.alias+=&a==&b;
            stats.stale+=(position(left)!=0 && position(left)<lower)+(position(right)!=0 && position(right)<lower);
            stats.notOlder+=(position(left)>=pos)+(position(right)>=pos+1);
        }
#endif
        if constexpr(mode>=295 && mode<=298){
            if(!repeat){a=l;b=r;}
        }
        if constexpr(mode>=299 && mode<=302){
            // For nonzero 10-bit differences, subtracting one leaves
            // the high bit clear. A zero underflows to all ones.
            const U32 xdiff=U32(left^l)>>22,ydiff=U32(right^r)>>22;
            if(!repeat && !(((xdiff-1)|(ydiff-1))>>31))goto advance;
        }
        if constexpr(tracing){
            const U32 event=repeat?3u:(hit(left,l,p) || hit(right,r,p+1))?2u:1u;
            visits.push_back((event<<30)|(pos-1));
        }
        if constexpr(mode==251 || mode==252){
            if(repeat && p[6]!=(p+6-r0)[0] && hit(left,l,p) &&
               pos-position(left)<(five?64u:4096u))repeat=false;
        }
        if constexpr(mode>=235 && mode<=240){
            // Only price hits already available from this pair of slots.
            // Length is a proxy for avoided literals, with a small penalty
            // for moving the match start past this probe.
            constexpr bool compete=mode>=239;
            constexpr bool shortView=mode<=236;
            constexpr size_t key=five?5:6;
            int best=-1000;
            auto offer=[&](unsigned delta,U32 dist,size_t guaranteed,bool recent){
                auto t=p+delta;
                size_t n;
                if constexpr(shortView){
                    const U64 diff=MEM_readLE64(t)^MEM_readLE64(t-dist);
                    n=std::countr_zero(diff)/8;
                }else{
                    n=guaranteed+ZSTD_count(t+guaranteed,t+guaranteed-dist,end);
                    while(t>anchor && t-dist>first && t[-1]==(t-dist)[-1] &&
                          (!recent || t>anchor+1)){--t;++n;}
                }
                const int price=recent?0:int(std::bit_width(dist+3));
                const int value=int(n)*6-price-int(t-p);
                if(value>best){
                    best=value;q=t;distance=dist;known=n;
                    code=recent?REPCODE1_TO_OFFBASE:OFFSET_TO_OFFBASE(dist);
                }
            };
            if(repeat){
                if constexpr(compete)offer(2,r0,4,true);
                else{
                    q=p+2;distance=r0;code=REPCODE1_TO_OFFBASE;
                    if(q-distance>first && q[-1]==(q-distance)[-1])--q;
                }
            }
            if(compete || !repeat){
                const bool lh=hit(left,l,p);
                const bool rh=hit(right,r,p+1);
                if(!repeat && !(lh || rh))goto advance;
                if(lh)offer(0,pos-position(left),key,false);
                if(rh && (!lh || pos+1-position(right)!=pos-position(left)))
                    offer(1,pos+1-position(right),key,false);
                if constexpr(shortView){
                    while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1]){--q;++known;}
                }else fixed=true;
                if(code!=REPCODE1_TO_OFFBASE){r2=r1;r1=r0;r0=distance;}
            }
        }else if(repeat){
            q=p+ahead;distance=r0;code=REPCODE1_TO_OFFBASE;
            if constexpr(policy==572 || policy==573){
#ifdef LAB_WALK
                if constexpr(experiment==605 || experiment==607 || experiment==609 || experiment==611 || experiment==613 || experiment==616)
                    known=walk::finish<2>(q,distance,end);
                else
#endif
                known=4+ZSTD_count(q+4,q+4-distance,end);
                fixed=true;
            }
            if constexpr(ahead==2){
#ifdef LAB_WALK
                if constexpr(experiment==610 || experiment==611){
                    // Use the probe word for both the key and preceding byte.
                    if(q-distance>first)q-=unsigned(BYTE(x>>8)==(q-distance)[-1]);
                }else
#endif
                if(q-distance>first && q[-1]==(q-distance)[-1])--q;
            }else{
                while(q>anchor+1 && q-distance>first && q[-1]==(q-distance)[-1])--q;
            }
            if constexpr(policy==572 || policy==573)known+=size_t(p+ahead-q);
            if constexpr(mode==304){
                const U64 diff=MEM_readLE64(p+2)^MEM_readLE64(p+2-distance);
                known=std::countr_zero(diff)/8+size_t(p+2-q);
                fixed=diff!=0;
            }
        }else{
            if constexpr(policy>=441 && policy<=444){
                const bool aok=plausible(left,l),bok=plausible(right,r);
                if(!(aok|bok))goto advance;
                if constexpr(policy>=443){
                    q=p+!aok;distance=aok?l-left:r-right;
                    if(!verify(q,q-distance)){
                        if(!aok || !bok || !verify(p+1,p+1-(r-right)))goto advance;
                        q=p+1;distance=r-right;
                    }
                }
            }
            const bool lhit=policy!=443 && policy!=444 && (!centered || leftOnly) && (policy!=373 || U32(g>>16)>=U32(h>>16)) && hit(left,l,p);
            if constexpr(policy==443 || policy==444){
                // Already selected and verified both candidates as needed.
            }else if constexpr(mode==194 || mode==198){
                const bool rhit=hit(right,r,p+1);
                if(!(lhit|rhit))goto advance;
                q=p+!lhit;
                distance=lhit?pos-position(left):pos+1-position(right);
            }else if(lhit){
                q=p;distance=pos-position(left);
                if constexpr(experiment>=591 && experiment<=603){
                    // A full right key plus one continuing byte fits in a
                    // single unaligned word. No second suffix load needed.
                    constexpr unsigned k=keyBits/8;
                    constexpr U64 mask=~U64(0)>>(56-keyBits);
                    const auto alt=pos+1-position(right);
                    const bool tag=((right^r)>>22)==0;
                    const bool valid=position(right)>=lower && position(right)<pos+1;
                    const bool ends=p[k]!=(p-distance)[k];
                    bool eligible;
                    if constexpr(experiment==591 || experiment==592)eligible=ends & plausible(right,r);
                    else if constexpr(experiment==593 || experiment==594)eligible=ends && tag && valid;
                    else if constexpr(experiment==595 || experiment==596)eligible=ends & tag & valid;
                    else if constexpr(experiment==597 || experiment==598)eligible=tag && valid;
                    else if constexpr(experiment==599)eligible=plausible(right,r);
                    else if constexpr(experiment==600)eligible=ends & tag & (alt-1<pos+1-lower);
                    else if constexpr(experiment==601)eligible=tag && valid && alt!=distance;
                    else if constexpr(experiment==602)eligible=(ends & tag) && valid;
                    else eligible=(MEM_read16(p+k)!=MEM_read16(p+k-distance)) & plausible(right,r);
                    if(eligible){
                        const auto source=p+1-alt;
                        const auto diff=(MEM_readLE64(p+1)^MEM_readLE64(source))&mask;
                        bool take=!diff;
                        if constexpr(experiment==597 || experiment==598 || experiment==599 || experiment==601)
                            take&=ends;
                        if(take){q=p+1;distance=alt;extendedRight=true;}
                    }
                }
                // Only the second slot of this pair can replace a short
                // first hit. Never trust the tag without checking the key.
                if constexpr(experiment>=577 && experiment<=585){
                    constexpr unsigned width=keyBits/8;
                    const U32 alt=pos+1-position(right);
                    bool eligible;
                    if constexpr(experiment==577)eligible=true;
                    else if constexpr(experiment==578)eligible=alt<distance;
                    else if constexpr(experiment==579)eligible=alt<(distance>>2);
                    else if constexpr(experiment==580)eligible=p[width]!=(p-distance)[width];
                    else if constexpr(experiment==581)eligible=p[width]!=(p-distance)[width] && alt<distance;
                    else if constexpr(experiment==582)eligible=(p[width]!=(p-distance)[width]) | (alt<(distance>>3));
                    else if constexpr(experiment==583)eligible=MEM_read16(p+width)!=MEM_read16(p+width-distance);
                    else if constexpr(experiment==584)eligible=(p[width]!=(p-distance)[width]) & plausible(right,r);
                    else eligible=(p[width]!=(p-distance)[width]) & (alt<distance);
                    if(eligible && hit(right,r,p+1)){
                        bool choose=true;
                        if constexpr(experiment==583 || experiment==584)
                            choose=p[width+1]==(p+1-alt)[width];
                        if(choose){q=p+1;distance=alt;}
                    }
                }
                if constexpr((mode>=243 && mode<=250) || mode==275 || mode==276){
                    const U32 alt=pos+1-position(right);
                    if(alt!=distance && hit(right,r,p+1)){
                        bool choose=false;
                        if constexpr(mode==243 || mode==244 || mode==275){
                            // Only two distinct valid distances merit a second count.
                            auto worth=[&](const BYTE* start,U32 d){
                                size_t n=width+ZSTD_count(start+width,start+width-d,end);
                                while(start>anchor && start-d>first && start[-1]==(start-d)[-1]){
                                    --start;++n;
                                }
                                return int(n)*6-int(std::bit_width(d+3))-int(start-p);
                            };
                            choose=worth(p+1,alt)>worth(p,distance);
                        }else if constexpr(neighbor){
                            const bool stops=((l^left)&0xff000000u)!=0;
                            const bool continues=((r^right)&0xff000000u)==0;
                            choose=stops && continues;
                            if constexpr(mode==247 || mode==248){
                                if(stops && !continues && p-first>=alt)
                                    choose=*p==*(p-alt) && alt<=distance;
                            }
                        }else{
                            choose=MEM_read32(p+4)!=MEM_read32(p+4-distance) &&
                                   MEM_read32(p+5)==MEM_read32(p+5-alt);
                        }
                        if(choose){q=p+1;distance=alt;}
                    }
                }
            }else if(!omit && !leftOnly && policy!=371 && policy!=372 &&
                     (policy!=373 || U32(g>>16)<U32(h>>16)) && hit(right,r,p+gap)){
                q=p+gap;distance=pos+gap-position(right);
            }else goto advance;
            if constexpr(mode==193 || mode==194 || mode==202)known=6;
            const BYTE* before=q;
            // A verified whole key makes the right boundary independent
            // of the left extension. Do not rescan the confirmed prefix.
            if constexpr(extent && policy%2){
                static_assert(keyBits==48 || keyBits==56);
                constexpr bool extra=(experiment>=591 && experiment<=598 && !(experiment&1)) || experiment==601;
                const auto skip=probeBits/8+unsigned(extra && extendedRight);
#ifdef LAB_WALK
                if constexpr(experiment==606 || experiment==607 || experiment==609 || experiment==611 || experiment==613 || experiment==616)
                    known=walk::finish<3>(q,distance,end);
                else
#endif
                known=skip+ZSTD_count(q+skip,q+skip-distance,end);
                fixed=true;
                if constexpr(experiment>=586 && experiment<=590){
                    constexpr auto width=keyBits/8;
                    constexpr auto delta=experiment<=587?1:experiment==588?2:experiment==589?3:4;
                    if(known==width && (delta>1 || q==p)){
                        const auto t=p+delta;
                        const auto word=MEM_readLE64(t);
                        const auto hash=index(word);
                        const auto old=delta==1?right:table[bucket(hash)];
                        const auto now=delta==1?r:encode(word,hash,pos+delta);
                        if(hit(old,now,t)){
                            const auto alt=pos+delta-position(old);
                            const auto size=width+ZSTD_count(t+width,t+width-alt,end);
                            if(size>=width+(experiment==586?0:delta)){
                                q=t;before=t;distance=alt;known=size;
                            }
                        }
                    }
                }
            }
            if constexpr(edges){
                const U64 diff=lhit?(l^left):(r^right);
                // If both edges differ, no source load is needed.
                fixed=(diff&0xff000000ULL)!=0 && (diff&0xff00000000ULL)!=0;
                if(fixed)known=5;
            }
            if constexpr(mode==215){
                while(q-anchor>=8 && q-distance-first>=8){
                    const U64 diff=MEM_readLE64(q-8)^MEM_readLE64(q-distance-8);
                    if(diff){q-=std::countl_zero(diff)/8;break;}
                    q-=8;
                }
            }
            if constexpr(extent){
                if constexpr(policy==568 || policy==569 || policy==574 || policy==575){
                    // A word can cross the literal anchor but never the
                    // available prefix. Clamp consumption to this literal run.
                    if((policy<574 || q>anchor) && q-distance-first>=8){
                        const U64 diff=MEM_readLE64(q-8)^MEM_readLE64(q-distance-8);
                        q-=std::min(size_t(before-anchor),size_t(std::countl_zero(diff)/8));
                        if(!diff)while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;
                    }else while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;
                }else if constexpr(policy==570 || policy==571){
                    if(q-distance>first){
                        q-=unsigned((q>anchor) & (q[-1]==(q-distance)[-1]));
                        if(q!=before)while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;
                    }
                }else while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;
                if constexpr(policy%2==0)known=keyBits/8;
                known+=size_t(before-q);
            }else if(!fixed)while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;
            if constexpr(mode==218)known=6+size_t(before-q);
            if constexpr(mode==303 || mode==304){
                known=std::countr_zero(mismatch)/8+size_t(before-q);
                fixed=mismatch!=0;
            }
            code=OFFSET_TO_OFFBASE(distance);
            if constexpr(mode==241 || mode==242){
                // A zero literal run shifts the first two history codes
                // and makes the third denote r0-1.
                const unsigned zero=q==anchor;
                if(!zero && distance==r0)code=REPCODE1_TO_OFFBASE;
                else if(distance==r1){
                    code=REPCODE_TO_OFFBASE(2-zero);
                    r1=r0;r0=distance;
                }else{
                    if(distance==r2)code=REPCODE_TO_OFFBASE(3-zero);
                    else if(zero && distance+1==r0)code=REPCODE3_TO_OFFBASE;
                    r2=r1;r1=r0;r0=distance;
                }
            }else{r2=r1;r1=r0;r0=distance;}
        }
        {
            const size_t n=fixed?known:known+ZSTD_count(q+known,q+known-distance,end);
#ifdef SCOUT_COUNT
            if constexpr(route){
                auto* f=routeMeter::counts+4;
                ++f[5];f[6]+=q==p;f[7]+=q<p;f[8]+=q>p;
                f[9]+=p==anchor;f[10]+=n<12;f[11]+=distance>=32768;
                f[12]+=n;f[13]+=q-anchor;
            }
#endif
            if(explicitDistance)code=OFFSET_TO_OFFBASE(distance);
#ifdef LAB_WALK
            if constexpr(experiment==604){
                stats.emptyRuns+=q==anchor;
                if(repeat){
                    ++stats.repeats;
                    stats.repeatShort+=q+n<p+12;
                    stats.back+=p+2-q;
                }else{
                    const bool firstHit=hit(left,l,p);
                    // Do not count the audit's own lookup.
                    --stats.tagChecks;stats.sourceChecks-=firstHit;
                    auto start=p+!firstHit;
                    stats.left+=firstHit;stats.right+=!firstHit;
                    stats.oldNear+=distance<=32768;stats.oldFar+=distance>1048576;
                    stats.directShort+=q+n<start+11;
                    stats.back+=start-q;
                }
            }
            if constexpr(experiment==612 || experiment==613 || experiment==615 || experiment==616){
                // These stores only depend on the end of this match. Keep order
                // even for aliases. No new probes before both have committed.
                if(end-(q+n)>=8){put(p+2);put(q+n-2);}
            }
#endif
#ifdef LAB_SEGMENTS
            if constexpr(experiment==576){
                auto& survey=overlap::data;
                survey.close(U32(q-frame),U32(q+n-frame),repeat?0:std::bit_width(distance+3)-1);
                if(!repeat){
                    constexpr auto width=keyBits/8;
                    const auto start=hit(left,l,p)?p:p+1;
                    auto length=size_t(q+n-start);
                    survey.begin(length==width?0:length==width+1?1:length<=12?2:3,
                                 unsigned(n),distance,U32(q+n-frame));
                    for(unsigned i=1;i<=6 && i<n && end-q>=i+8;++i){
                        const auto t=q+i;
                        auto word=MEM_readLE64(t),hash=index(word);
                        const auto cell=bucket(hash);
                        const auto old=cell==bucket(h)?left:cell==bucket(g)?right:table[cell];
                        const auto at=U32(t-frame)+1;
                        if(!hit(old,encode(word,hash,at),t))continue;
                        auto alt=at-position(old);
                        if(alt==distance)continue;
                        auto limit=t+std::min(size_t(end-t),size_t(256));
                        auto stop=t+width+ZSTD_count(t+width,t+width-alt,limit);
                        auto begin=t;
                        while(begin>q && begin-alt>first && begin[-1]==(begin-alt)[-1])--begin;
                        survey.offer(i,U32(begin-q),U32(stop-frame),alt);
                    }
                }
            }
#endif
            if constexpr(delayed){
                if constexpr(policy!=370)a=l;
                if constexpr(policy!=369)b=r;
            }
#ifdef LAB_SEGMENTS
            if constexpr(policy==347){
                auto& tr=writeAudit::trace;
                ++tr.pairs;
                if(!repeat){
                    ++tr.direct;
                    bool useLeft=hit(left,l,p);
                    unsigned chosen=pos+!useLeft-distance;
                    tr.use(bucket(useLeft?h:g),chosen,lower,unsigned(p+!useLeft-q),n,frame);
                }else ++tr.repeat;
                const unsigned category=(repeat?3:0)+(n<=8?0:n<=16?1:2);
                const unsigned width=mode==262?7:6;
                tr.put(bucket(h),pos,2+2*category,frame,width);
                tr.put(bucket(g),pos+1,3+2*category,frame,width);
                if(end-(q+n)>=8){
                    ++tr.backfills;
                    auto extra=[&](const BYTE* at,unsigned id){
                        tr.put(bucket(index(MEM_readLE64(at))),U32(at-frame)+1,id,frame,width);
                    };
                    extra(p+2,14+(n>8?2:0));
                    extra(q+n-2,15+(n>8?2:0));
                }
            }
#endif
#if defined(LAB_WALK) && (!defined(WALK_FIXED) || WALK_FIXED==669)
            if constexpr(store==669)gapLab::audit.close(U32(q-frame));
#endif
#if defined(LAB_WALK) && (!defined(WALK_FIXED) || WALK_FIXED==762)
            if constexpr(strideTest==762)reuseAudit::trace.close(U32(q-frame));
#endif
#ifdef LINK_SLOT
#ifdef ROUTE_SLOT
            if constexpr(route)localRoute.emit(tape,seq,anchor,end,U32(q-anchor),distance,U32(n));
            else
#endif
            if constexpr(directTape){
                linked::literals(seq,anchor,end,size_t(q-anchor));
                linked::put(tape,U32(q-anchor),distance,U32(n));
            }else
#endif
            if constexpr(store && store!=669){
                // The outer probe requires 12 readable bytes at p. The literal
                // run starts no later than p. The literal workspace has the
                // same tail allowance as the standard store.
                static_assert(WILDCOPY_OVERLENGTH>=16);
                const size_t ll=size_t(q-anchor);
                const size_t ml=n-MINMATCH;
                constexpr unsigned cap=(store&1)?16:8;
                if(ll<=cap && (cap==8 || end-anchor>=16)){
                    ZSTD_memcpy(seq->lit,anchor,cap);
                    seq->lit+=ll;
                    if constexpr(store&2){
                        if(UNLIKELY(ml>65535))ZSTD_storeSeqOnly(seq,ll,code,n);
                        else *seq->sequences++=SeqDef{U32(code),U16(ll),U16(ml)};
                    }else ZSTD_storeSeqOnly(seq,ll,code,n);
                }else ZSTD_storeSeq(seq,ll,anchor,end,code,n);
            }else if constexpr(mode==217){
                if(q-anchor<=16 && end-anchor>=16){
                    ZSTD_copy16(seq->lit,anchor);
                    seq->lit+=q-anchor;
                    ZSTD_storeSeqOnly(seq,size_t(q-anchor),code,n);
                }else ZSTD_storeSeq(seq,size_t(q-anchor),anchor,end,code,n);
            }else ZSTD_storeSeq(seq,size_t(q-anchor),anchor,end,code,n);
            auto probe=p;
            p=q+n;anchor=p;
            if(end-p<8)break;
#ifdef LAB_WALK
            if constexpr(experiment==629){
                constexpr unsigned prefix=keyBits/8-1;
                auto record=[&](const BYTE* t,unsigned id){
                    prefixAudit::state.put<prefix>(t,frame,bucket(index(MEM_readLE64(t))),id);
                };
                record(probe+2,2);record(p-2,3);
            }
            if constexpr(experiment==612 || experiment==613 || experiment==615 || experiment==616){
                // Backfill already committed.
            }else
#endif
            if constexpr(experiment==646 || experiment==647 || experiment==648 || experiment==649){
                if constexpr(experiment==646)put(p-2);
                if constexpr(experiment==647)put(probe+2);
                if constexpr(experiment==648){if(p-probe>8)put(probe+2);put(p-2);}
                if constexpr(experiment==649){put(probe+2);if(p-probe>8)put(p-2);}
            }else if constexpr(policy==395 || policy==396){
                put(probe+unsigned(leftOnly));
                put(probe+2);put(p-2);
            }else if constexpr(policy==397 || policy==398){
                put(probe+2);put(probe+3);put(p-2);put(p-1);
            }else if constexpr(policy>=399 && policy<=402){
                fillMatch<384>(put,probe,p);
            }else if constexpr((policy>=348 && policy<=361) || (policy>=376 && policy<=389)){
                fillMatch<policy>(put,probe,p);
            }else if constexpr(textTest){
                constexpr unsigned fill=policy>=430?3:(policy-418)%4;
                if constexpr(fill==0){put(probe+2);put(p-2);}
                if constexpr(fill==1)fillMatch<384>(put,probe,p);
                if constexpr(fill==2)fillMatch<381>(put,probe,p);
                if constexpr(fill==3)fillMatch<382>(put,probe,p);
            }else if constexpr(mode!=297 && mode!=298 && mode!=301 && mode!=302){
                if constexpr(split)put(probe+2-unsigned((choices&4) && BYTE(x>>56)==0));
                else if constexpr(mode!=224 && mode!=225 && mode!=227 && mode!=229)put(probe+(gap==2?1:2));
                if constexpr(mode!=228 && mode!=230)put(p-2);
            }else if(!repeat){put(probe+2);put(p-2);}
checkNext:
            while(end-p>=8 && r1<=U32(p-first) && MEM_read32(p)==MEM_read32(p-r1)){
                size_t k=4+ZSTD_count(p+4,p+4-r1,end);
#ifdef SCOUT_COUNT
                if constexpr(route){++routeMeter::counts[18];routeMeter::counts[19]+=k;}
#endif
#ifdef LAB_WALK
                if constexpr(experiment==604){++stats.chain;stats.chainShort+=k<8;}
#endif
#ifdef LAB_SEGMENTS
                if constexpr(experiment==576)overlap::data.close(U32(p-frame),U32(p+k-frame),0);
#endif
                const auto offset=explicitDistance?OFFSET_TO_OFFBASE(r1):REPCODE1_TO_OFFBASE;
#ifdef LINK_SLOT
#ifdef ROUTE_SLOT
                if constexpr(route)localRoute.chain(tape,r1,U32(k));
                else
#endif
                if constexpr(directTape)linked::put(tape,0,r1,U32(k));
                else
#endif
                if constexpr(mode==216 || mode==217 || experiment==614 || experiment==616 || (store!=669 && (store&4)))ZSTD_storeSeqOnly(seq,0,offset,k);
                else ZSTD_storeSeq(seq,0,p,end,offset,k);
                auto tmp=r1;r1=r0;r0=tmp;
                p+=k;anchor=p;
            }
            // At the boundary test the recent distance before touching
            // either slot. A positive literal length preserves rep history.
            if constexpr(policy>=410 && policy<=417){
                constexpr unsigned step=policy>=414?1:2;
                constexpr unsigned writes=(policy-410)%4;
                if(end-p>=12 && r0<=U32(p+step-first) &&
                   MEM_read32(p+step)==MEM_read32(p+step-r0)){
                    if constexpr(writes&1){put(p);put(p+1);}
                    auto next=p+step;
                    if constexpr(step==2){
                        if(next-r0>first && next[-1]==(next-r0)[-1])--next;
                    }
                    auto k=4+ZSTD_count(next+4,next+4-r0,end);
                    ZSTD_storeSeq(seq,size_t(next-p),p,end,explicitDistance?OFFSET_TO_OFFBASE(r0):REPCODE1_TO_OFFBASE,k);
                    if constexpr(writes&2){
                        if(end-(next+k)>=8){put(p+2);put(next+k-2);}
                    }
                    p=next+k;anchor=p;
                    goto checkNext;
                }
            }
        }
        continue;
advance:
#ifdef LAB_WALK
        if constexpr(experiment==604)++stats.misses;
#endif
        if constexpr(delayed){
            if constexpr(policy==368){
                bool second=U32(g>>16)<U32(h>>16);
                (second?b:a)=second?r:l;
            }else{
                if constexpr(policy!=367)a=l;
                if constexpr(policy!=366)b=r;
            }
        }
#ifdef LAB_SEGMENTS
        if constexpr(policy==347){
            auto& tr=writeAudit::trace;
            ++tr.pairs;
            tr.put(bucket(h),pos,0,frame,mode==262?7:6);
            tr.put(bucket(g),pos+1,1,frame,mode==262?7:6);
        }
#endif
        constexpr size_t step=policy==403?1:policy>=555 && policy<=558?4:
            (mode==226 || mode==227 || spacing || (extent && mode==290) || (tiled && policy>=481))?3:2;
        size_t skip=step+size_t(p-anchor)/(mode==221?64:128);
#ifdef LAB_WALK
        if constexpr(paced){
            // Pay for a larger index only with probes inside literal runs.
            constexpr unsigned pace=(strideTest-787)%6;
            auto run=size_t(p-anchor);
            if constexpr(pace<=2)skip=3+(run>>(pace+4));
            if constexpr(pace==3)skip=3+((run+20)>>5);
            if constexpr(pace==4)skip=3+((run+26)>>5);
            if constexpr(pace==5)skip=4+(run>>7);
        }
#ifdef RIDGE_LAB
        else if constexpr(strideTest==715){
            static_assert(mode==285 && policy==573 && keyBits==48 && log==18 && fixedGap==1 && ahead==2);
            if(ridge::policy>=162){
                if(p-anchor>=64 && end-p>=73){
#define LEAD_STEP(j) case j:skip=ridge::leadStep<j>(p);break
                    switch((ridge::policy-162)&31){
                        LEAD_STEP(0);LEAD_STEP(1);LEAD_STEP(2);LEAD_STEP(3);
                        LEAD_STEP(4);LEAD_STEP(5);LEAD_STEP(6);LEAD_STEP(7);
                        LEAD_STEP(8);LEAD_STEP(9);LEAD_STEP(10);LEAD_STEP(11);
                        LEAD_STEP(12);LEAD_STEP(13);LEAD_STEP(14);LEAD_STEP(15);
                        LEAD_STEP(16);LEAD_STEP(17);LEAD_STEP(18);LEAD_STEP(19);
                        LEAD_STEP(20);LEAD_STEP(21);LEAD_STEP(22);LEAD_STEP(23);
                        LEAD_STEP(24);LEAD_STEP(25);LEAD_STEP(26);LEAD_STEP(27);
                        LEAD_STEP(28);LEAD_STEP(29);LEAD_STEP(30);LEAD_STEP(31);
                    }
#undef LEAD_STEP
                }
            }else if(ridge::policy>=97){
                unsigned v=ridge::policy>=130?17+((ridge::policy-130)&15):
                           ridge::policy==129?16:(ridge::policy-97)&15;
                if(v && p-anchor>=64 && end-p>=80){
#define PULSE_STEP(j) case j:p=ridge::pulse<j>(p,anchor,end,frame,lower,r0,table,index,bucket,encode);continue
                    switch(v){
                        PULSE_STEP(1);PULSE_STEP(2);PULSE_STEP(3);PULSE_STEP(4);PULSE_STEP(5);
                        PULSE_STEP(6);PULSE_STEP(7);PULSE_STEP(8);PULSE_STEP(9);PULSE_STEP(10);
                        PULSE_STEP(11);PULSE_STEP(12);PULSE_STEP(13);PULSE_STEP(14);PULSE_STEP(15);
                        PULSE_STEP(16);
                        PULSE_STEP(17);PULSE_STEP(18);PULSE_STEP(19);PULSE_STEP(20);
                        PULSE_STEP(21);PULSE_STEP(22);PULSE_STEP(23);PULSE_STEP(24);
                        PULSE_STEP(25);PULSE_STEP(26);PULSE_STEP(27);PULSE_STEP(28);
                        PULSE_STEP(29);PULSE_STEP(30);PULSE_STEP(31);PULSE_STEP(32);
                    }
#undef PULSE_STEP
                }
            }else if(ridge::policy>=25 && size_t(p-anchor)>=ridge::threshold()){
#define RIDGE_WALK(j) case j:p=ridge::walk<j>(p,anchor,end,frame,lower,r0,table,index,bucket,encode);continue
                switch(ridge::traversal()){
                    RIDGE_WALK(0);RIDGE_WALK(1);RIDGE_WALK(2);RIDGE_WALK(3);
                    RIDGE_WALK(4);RIDGE_WALK(5);RIDGE_WALK(6);RIDGE_WALK(7);
                    RIDGE_WALK(8);RIDGE_WALK(9);RIDGE_WALK(10);RIDGE_WALK(11);
                    RIDGE_WALK(12);RIDGE_WALK(13);RIDGE_WALK(14);RIDGE_WALK(15);
                    RIDGE_WALK(16);RIDGE_WALK(17);
                }
#undef RIDGE_WALK
            }
            if(ridge::policy>=162){ /* Key-local selection above. */ }
            else if(ridge::policy>=97 || ridge::bridge())skip=gapLab::marker<757>(p,end,size_t(p-anchor),skip);
            else skip=cursor.step(p,end,size_t(p-anchor),skip);
        }
#endif
        else if constexpr(sparseProbe)skip=gapLab::marker<strideTest>(p,end,size_t(p-anchor),skip);
        else if constexpr(strideTest>=718){ /* Same stride for every arm. */ }
        else if constexpr(strideTest>=706)skip=gapLab::marker<strideTest>(p,end,size_t(p-anchor),skip);
        else if constexpr(strideTest>=694)skip=gapLab::longStep<strideTest>(p,end,size_t(p-anchor),skip);
        else if constexpr(strideTest)skip=gapLab::stride<strideTest>(x)+size_t(p-anchor)/128;
#endif
        if constexpr(experiment==643 || experiment==651)skip=3+size_t(p-anchor)/128;
        if constexpr(experiment==644)++skip;
        if constexpr(experiment==645 && mode==290)++skip;
        if constexpr(experiment==652 || experiment==653)skip+=size_t(p-anchor)>=6;
        if constexpr(policy==559 || policy==560)skip=3+size_t(p-anchor)/(policy==559?16:32);
        if constexpr(policy==561 || policy==562)skip+=size_t(p-anchor)>=(policy==561?3:9);
        if constexpr(policy==563 || policy==564)skip=2+2*(size_t(p-anchor)>=(policy==563?2:6))+size_t(p-anchor)/128;
        if constexpr(policy==565)skip+=size_t(p-anchor)>=3;
#if defined(LAB_WALK) && (!defined(WALK_FIXED) || WALK_FIXED==669)
        if constexpr(store==669){
            auto& audit=gapLab::audit;
            auto& bins=audit.count.rows[mode==290][gapLab::Audit::band(p-anchor)];
            ++bins[gapLab::Audit::kind(p+2)].misses;
            for(size_t i=2;i<skip && i+8<=size_t(end-p);++i){
                auto at=p+i;
                auto& v=bins[gapLab::Audit::kind(at)];
                ++v.tested;
                auto word=MEM_readLE64(at),hash=index(word);
                auto old=table[bucket(hash)];
                auto prior=position(old);
                if(prior<lower || prior>=pos+i || !hit(old,encode(word,hash,pos+U32(i)),at))continue;
                auto d=pos+U32(i)-prior;
                if((word^MEM_readLE64(at-d))&0xffffffffffffULL)std::abort();
                auto start=at;
                while(start>anchor && start-d>first && start[-1]==(start-d)[-1])--start;
                auto stop=at+6+ZSTD_count(at+6,at+6-d,end);
                ++v.found;v.nearHits+=d<=4096;v.extended+=start!=at;
                audit.pending.push_back({&v,U32(start-frame),U32(stop-frame),8u+U32(std::bit_width(d+3))});
            }
        }
#endif
#ifdef RETAINED_TRACE
        if constexpr(mode==285 && policy==573){
            if(leads)for(size_t j=2;j<skip && size_t(end-p)>=j+12;++j){
                if(leads[pos-1+j]){++redirects;skip=j;break;}
            }
        }
#endif
        if(skip>size_t(end-p))break;
        p+=skip;
    }
#if defined(LAB_WALK) && (!defined(WALK_FIXED) || WALK_FIXED==669)
    if constexpr(store==669)gapLab::audit.close(U32(end-frame));
#endif
#if defined(LAB_WALK) && (!defined(WALK_FIXED) || WALK_FIXED==762)
    if constexpr(strideTest==762)reuseAudit::trace.close(U32(end-frame));
#endif
#ifdef LAB_SEGMENTS
    if constexpr(experiment==576)overlap::data.close(U32(end-frame),U32(end-frame),0);
#endif
#ifdef LAB_WALK
    if constexpr(buffered){
        target->lit=seq->lit;
        target->sequences=seq->sequences;
        target->longLengthType=seq->longLengthType;
        target->longLengthPos=seq->longLengthPos;
    }
#endif
#ifdef LINK_AUDIT
    if(explicitDistance)joined::record(seq,mode);
#endif
#ifdef ROUTE_SLOT
    if constexpr(route)localRoute.finish(tape,seq);
#endif
    rep[0]=r0;rep[1]=r1;rep[2]=r2;
    return size_t(end-anchor);
}
#ifdef LAB_ABLATE
#include "ablate-parser.hpp"
#endif
}
extern "C" size_t researchSlot(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,const void* src,size_t len){
#ifdef ROUTE_METER
    routeMeter::Watch watch{0};
    routeMeter::cells[6]+=len;
#endif
#ifdef JOIN_DIRECT
    joined::source=nullptr;
#endif
#ifdef JOIN_TEXT
    if(slots::w.text && slots::w.frame){
        const auto end=static_cast<const BYTE*>(src)+len;
        auto floor=ms->window.base+ZSTD_getLowestPrefixIndex(ms,U32(end-ms->window.base),ms->cParams.windowLog);
        if(len<9 || floor<slots::w.frame || floor>static_cast<const BYTE*>(src) ||
           size_t(end-slots::w.frame)>(1u<<22) || !joined::startDirect(seq))return len;
        return joined::tagged<15,2>(ms,seq,rep,src,len,slots::w.narrow.data(),slots::w.frame);
    }
#endif
#ifdef JOIN_ORBIT
    if(joined::take(len))return joined::run(ms,seq,rep,src,len,slots::w.narrow.data());
#endif
#ifdef LAB_WALK
    if(segment::variant==573){
#define WALK(i) case i:return ms->cParams.targetLength==290-88?slots::parse<290,false,i>(ms,seq,rep,src,len):slots::parse<285,false,i>(ms,seq,rep,src,len)
        switch(slots::walk::method){
#define STORE_TEST(i) case i:return ms->cParams.targetLength==290-88?slots::parse<290,false,650,i-653>(ms,seq,rep,src,len):slots::parse<285,false,573,i-653>(ms,seq,rep,src,len)
            STORE_TEST(661);STORE_TEST(662);STORE_TEST(663);STORE_TEST(664);
            STORE_TEST(665);STORE_TEST(666);STORE_TEST(667);STORE_TEST(668);
            case 669:return ms->cParams.targetLength==290-88?slots::parse<290,false,650,669>(ms,seq,rep,src,len):slots::parse<285,false,573,669>(ms,seq,rep,src,len);
#undef STORE_TEST
#define GAP_TEST(i) case i:if(ms->cParams.targetLength==290-88)return slots::parse<290,false,650,0,i>(ms,seq,rep,src,len);break
            GAP_TEST(670);GAP_TEST(671);GAP_TEST(672);GAP_TEST(673);
            GAP_TEST(674);GAP_TEST(675);GAP_TEST(676);GAP_TEST(677);
            GAP_TEST(678);GAP_TEST(679);GAP_TEST(680);GAP_TEST(681);
            GAP_TEST(682);GAP_TEST(683);GAP_TEST(684);GAP_TEST(685);
            GAP_TEST(686);GAP_TEST(687);GAP_TEST(688);GAP_TEST(689);
            GAP_TEST(690);GAP_TEST(691);GAP_TEST(692);GAP_TEST(693);
            GAP_TEST(718);GAP_TEST(719);GAP_TEST(720);GAP_TEST(721);
            GAP_TEST(722);GAP_TEST(723);GAP_TEST(724);GAP_TEST(725);
            GAP_TEST(726);GAP_TEST(727);GAP_TEST(728);GAP_TEST(729);
            GAP_TEST(730);GAP_TEST(731);GAP_TEST(732);GAP_TEST(733);
            GAP_TEST(734);GAP_TEST(735);GAP_TEST(736);GAP_TEST(737);
            GAP_TEST(762);
            GAP_TEST(763);GAP_TEST(764);GAP_TEST(765);GAP_TEST(766);
            GAP_TEST(767);GAP_TEST(768);GAP_TEST(769);GAP_TEST(770);
            GAP_TEST(771);GAP_TEST(772);GAP_TEST(773);GAP_TEST(774);
            GAP_TEST(775);GAP_TEST(776);GAP_TEST(777);GAP_TEST(778);
            GAP_TEST(779);GAP_TEST(780);GAP_TEST(781);GAP_TEST(782);
            GAP_TEST(783);GAP_TEST(784);GAP_TEST(785);GAP_TEST(786);
            GAP_TEST(787);GAP_TEST(788);GAP_TEST(789);GAP_TEST(790);
            GAP_TEST(791);GAP_TEST(792);GAP_TEST(793);GAP_TEST(794);
            GAP_TEST(795);GAP_TEST(796);GAP_TEST(797);GAP_TEST(798);
#undef GAP_TEST
#define LONG_TEST(i) case i:return ms->cParams.targetLength==290-88?slots::parse<290,false,650>(ms,seq,rep,src,len):slots::parse<285,false,573,0,i>(ms,seq,rep,src,len)
            LONG_TEST(694);LONG_TEST(695);LONG_TEST(696);LONG_TEST(697);
            LONG_TEST(698);LONG_TEST(699);LONG_TEST(700);LONG_TEST(701);
            LONG_TEST(702);LONG_TEST(703);LONG_TEST(704);LONG_TEST(705);
#undef LONG_TEST
#define SPARSE_TEST(i) case i:{ \
                if(ms->cParams.targetLength==290-88)return slots::parse<290,false,650>(ms,seq,rep,src,len); \
                auto start=seq->sequences; \
                auto literals=seq->lit; \
                auto rem=slots::gapLab::sparse?slots::parse<285,false,573,0,i>(ms,seq,rep,src,len):slots::parse<285,false,573>(ms,seq,rep,src,len); \
                slots::gapLab::sparse=slots::gapLab::history.update<i>(len,size_t(seq->lit-literals)+rem,size_t(seq->sequences-start)); \
                return rem; }
            SPARSE_TEST(706);SPARSE_TEST(707);SPARSE_TEST(708);SPARSE_TEST(709);
            SPARSE_TEST(710);SPARSE_TEST(711);SPARSE_TEST(712);SPARSE_TEST(713);
            SPARSE_TEST(714);SPARSE_TEST(715);SPARSE_TEST(716);SPARSE_TEST(717);
            SPARSE_TEST(738);SPARSE_TEST(739);SPARSE_TEST(740);SPARSE_TEST(741);
            SPARSE_TEST(742);SPARSE_TEST(743);SPARSE_TEST(744);SPARSE_TEST(745);
            SPARSE_TEST(746);SPARSE_TEST(747);SPARSE_TEST(748);SPARSE_TEST(749);
            SPARSE_TEST(750);SPARSE_TEST(751);SPARSE_TEST(752);SPARSE_TEST(753);
            SPARSE_TEST(754);SPARSE_TEST(755);SPARSE_TEST(756);SPARSE_TEST(757);
            SPARSE_TEST(758);SPARSE_TEST(759);SPARSE_TEST(760);SPARSE_TEST(761);
#undef SPARSE_TEST
            case 800:case 801:case 802:case 803:case 804:case 805:
            case 806:case 807:case 808:case 809:case 810:case 811:
            case 812:case 813:case 814:case 815:case 816:case 817:
            case 818:case 819:case 820:case 821:case 822:case 823:{
                if(ms->cParams.targetLength!=290-88)break;
                auto processed=size_t(static_cast<const BYTE*>(src)-slots::w.frame);
                auto next=slots::reach::target(slots::walk::method,processed);
                while(slots::reach::level<next)slots::reach::expand(slots::w.narrow);
                if(slots::reach::level==16)return slots::parse<290,false,650,0,800>(ms,seq,rep,src,len);
                if(slots::reach::level==17)return slots::parse<290,false,650>(ms,seq,rep,src,len);
                return slots::parse<290,false,650,0,802>(ms,seq,rep,src,len);
            }
#if !defined(WALK_FIXED) || WALK_FIXED==799
            case 799:{
                if(ms->cParams.targetLength!=290-88)break;
                const auto start=seq->sequences;
                const auto literals=seq->lit;
                auto rem=slots::parse<290,false,650>(ms,seq,rep,src,len);
                slots::reach::stats.record(len,size_t(seq->lit-literals)+rem,start,seq->sequences);
                return rem;
            }
#endif
            case 654:
                if(ms->cParams.targetLength==290-88)return slots::parse<290,false,650>(ms,seq,rep,src,len);
                break;
            case 655:
                if(ms->cParams.targetLength==290-88)return slots::parse<290,false,655>(ms,seq,rep,src,len);
                break;
            case 656:
                if(ms->cParams.targetLength==290-88)return slots::parse<290,false,656>(ms,seq,rep,src,len);
                break;
            case 657:
                if(ms->cParams.targetLength==290-88)return slots::parse<290,false,642>(ms,seq,rep,src,len);
                break;
            WALK(604);WALK(605);WALK(606);WALK(607);WALK(608);WALK(609);
            WALK(610);WALK(611);WALK(612);WALK(613);WALK(614);WALK(615);WALK(616);
            WALK(617);WALK(618);WALK(619);WALK(620);WALK(621);WALK(622);
            WALK(623);WALK(624);WALK(625);WALK(626);WALK(627);WALK(628);
            WALK(629);
            WALK(630);WALK(631);WALK(632);WALK(633);WALK(634);WALK(635);
            WALK(636);WALK(637);WALK(638);WALK(639);WALK(640);WALK(641);
            WALK(642);WALK(643);WALK(644);WALK(645);WALK(646);WALK(647);
            WALK(648);WALK(649);WALK(650);WALK(651);WALK(652);WALK(653);
        }
#undef WALK
    }
#endif
#ifdef LAB_SEGMENTS
    if(segment::variant>=347){
        if(segment::variant>=566 && segment::variant<=603){
#define EXTENT(i) case i:return ms->cParams.targetLength==290-88?slots::parse<290,false,i>(ms,seq,rep,src,len):slots::parse<285,false,i>(ms,seq,rep,src,len)
            switch(segment::variant){
                EXTENT(566);EXTENT(567);EXTENT(568);EXTENT(569);EXTENT(570);
                EXTENT(571);EXTENT(572);EXTENT(573);EXTENT(574);EXTENT(575);
                EXTENT(576);
                EXTENT(577);EXTENT(578);EXTENT(579);EXTENT(580);EXTENT(581);EXTENT(582);EXTENT(583);
                EXTENT(584);EXTENT(585);EXTENT(586);EXTENT(587);EXTENT(588);EXTENT(589);EXTENT(590);
                EXTENT(591);EXTENT(592);EXTENT(593);EXTENT(594);EXTENT(595);EXTENT(596);EXTENT(597);
                EXTENT(598);EXTENT(599);EXTENT(600);EXTENT(601);EXTENT(602);EXTENT(603);
            }
#undef EXTENT
        }
        if((segment::variant>=473 && segment::variant<=484) ||
           (segment::variant>=552 && segment::variant<=565)){
#define TILED(i) case i:return slots::parse<285,false,i>(ms,seq,rep,src,len)
            switch(segment::variant){
                TILED(473);TILED(474);TILED(475);TILED(476);TILED(477);TILED(478);
                TILED(479);TILED(480);TILED(481);TILED(482);TILED(483);TILED(484);
                TILED(552);TILED(553);TILED(554);TILED(555);TILED(556);TILED(557);TILED(558);
                TILED(559);TILED(560);TILED(561);TILED(562);TILED(563);TILED(564);TILED(565);
            }
#undef TILED
        }
        if(segment::variant>=433 && segment::variant<=446){
            if(ms->cParams.targetLength==262-88)return slots::parse<290,false,420>(ms,seq,rep,src,len);
#define PROBE(i) case i:return slots::parse<285,false,i>(ms,seq,rep,src,len)
            switch(segment::variant){
                PROBE(433);PROBE(434);PROBE(435);PROBE(436);PROBE(437);PROBE(438);PROBE(439);
                PROBE(440);PROBE(441);PROBE(442);PROBE(443);PROBE(444);PROBE(445);PROBE(446);
            }
#undef PROBE
        }
#define WRITE_MODE(i) case i:return ms->cParams.targetLength==262-88?slots::parse<262,false,i>(ms,seq,rep,src,len):slots::parse<285,false,i>(ms,seq,rep,src,len)
        switch(segment::variant){
#define TEXT_MODE(i) case i:return ms->cParams.targetLength==262-88?slots::parse<(i<430?290:262),false,i>(ms,seq,rep,src,len):slots::parse<285>(ms,seq,rep,src,len)
            TEXT_MODE(418);TEXT_MODE(419);TEXT_MODE(420);TEXT_MODE(421);
            TEXT_MODE(422);TEXT_MODE(423);TEXT_MODE(424);TEXT_MODE(425);
            TEXT_MODE(426);TEXT_MODE(427);TEXT_MODE(428);TEXT_MODE(429);
            TEXT_MODE(430);TEXT_MODE(431);TEXT_MODE(432);
#undef TEXT_MODE
            WRITE_MODE(347);
            WRITE_MODE(348);WRITE_MODE(349);WRITE_MODE(350);WRITE_MODE(351);
            WRITE_MODE(352);WRITE_MODE(353);WRITE_MODE(354);WRITE_MODE(355);
            WRITE_MODE(356);WRITE_MODE(357);WRITE_MODE(358);WRITE_MODE(359);
            WRITE_MODE(360);WRITE_MODE(361);
            WRITE_MODE(362);WRITE_MODE(363);WRITE_MODE(364);WRITE_MODE(365);
            WRITE_MODE(366);WRITE_MODE(367);WRITE_MODE(368);WRITE_MODE(369);
            WRITE_MODE(370);WRITE_MODE(371);WRITE_MODE(372);WRITE_MODE(373);
            WRITE_MODE(374);WRITE_MODE(375);
            WRITE_MODE(376);WRITE_MODE(377);WRITE_MODE(378);WRITE_MODE(379);
            WRITE_MODE(380);WRITE_MODE(381);WRITE_MODE(382);WRITE_MODE(383);
            WRITE_MODE(384);WRITE_MODE(385);WRITE_MODE(386);WRITE_MODE(387);
            WRITE_MODE(388);WRITE_MODE(389);
#define CENTER(i) case i:return ms->cParams.targetLength==262-88?slots::parse<262,false,384>(ms,seq,rep,src,len):slots::parse<285,false,i>(ms,seq,rep,src,len)
            CENTER(390);CENTER(391);CENTER(392);CENTER(393);CENTER(394);
            CENTER(395);CENTER(396);CENTER(397);CENTER(398);CENTER(399);
            CENTER(400);CENTER(401);CENTER(402);CENTER(403);
            CENTER(407);CENTER(408);CENTER(409);CENTER(410);
            CENTER(411);CENTER(412);CENTER(413);CENTER(414);
            CENTER(415);CENTER(416);CENTER(417);
#undef CENTER
            case 404:case 405:case 406:
                if(ms->cParams.targetLength!=262-88)return slots::parse<285>(ms,seq,rep,src,len);
                if(segment::variant==405)return slots::parse<262,false,382>(ms,seq,rep,src,len);
                if(segment::variant==406)return slots::parse<262,false,381>(ms,seq,rep,src,len);
                return slots::parse<262,false,384>(ms,seq,rep,src,len);
        }
#undef WRITE_MODE
    }
#endif
#ifdef LAB_ABLATE
    if(ablate::data.test<ablate::cases){
        if(ms->cParams.targetLength==285-88)return slots::replayBlock<285>(ms,seq,rep,src,len);
        if(ms->cParams.targetLength==262-88)return slots::replayBlock<262>(ms,seq,rep,src,len);
    }
#endif
#define SLOT(i) case 100+i-188:return slots::parse<i>(ms,seq,rep,src,len)
    switch(ms->cParams.targetLength){
        SLOT(188);SLOT(189);SLOT(190);SLOT(191);SLOT(192);SLOT(193);SLOT(194);
        SLOT(195);SLOT(196);SLOT(197);SLOT(198);SLOT(199);SLOT(200);SLOT(201);SLOT(202);
        SLOT(203);SLOT(205);
        SLOT(215);SLOT(216);SLOT(217);SLOT(218);
        SLOT(219);SLOT(220);SLOT(221);SLOT(222);
        SLOT(223);SLOT(224);SLOT(225);SLOT(226);
        SLOT(227);SLOT(228);SLOT(229);SLOT(230);
        SLOT(235);SLOT(236);SLOT(237);SLOT(238);
        SLOT(239);SLOT(240);SLOT(241);SLOT(242);
        SLOT(243);SLOT(244);SLOT(245);SLOT(246);SLOT(247);
        SLOT(248);SLOT(249);SLOT(250);SLOT(251);SLOT(252);
        SLOT(253);SLOT(254);SLOT(255);SLOT(256);
        SLOT(257);SLOT(258);SLOT(259);SLOT(260);
        SLOT(261);SLOT(262);SLOT(263);SLOT(264);
        SLOT(265);SLOT(266);SLOT(267);SLOT(268);
        SLOT(269);SLOT(270);SLOT(271);SLOT(272);
        SLOT(273);SLOT(274);SLOT(275);SLOT(276);
        SLOT(277);SLOT(278);SLOT(279);
        case 192:return slots::parse<278,true>(ms,seq,rep,src,len);
        SLOT(281);SLOT(282);SLOT(283);SLOT(284);SLOT(285);
        SLOT(286);SLOT(287);SLOT(288);SLOT(289);SLOT(290);
        SLOT(291);SLOT(292);SLOT(293);SLOT(294);SLOT(295);SLOT(296);
        SLOT(297);SLOT(298);SLOT(299);SLOT(300);SLOT(301);SLOT(302);
        SLOT(303);SLOT(304);SLOT(305);SLOT(306);SLOT(307);
        SLOT(308);SLOT(309);SLOT(310);SLOT(311);SLOT(312);
        case 314-88:{
            // Charge the first block to the normal six-byte parser.
            // Change width at most once. Old entries are harmless because
            // every tag hit verifies the full current key against the source.
            if(src!=slots::w.frame)
                return slots::w.longRuns?slots::parse<290>(ms,seq,rep,src,len):
                                         slots::parse<285>(ms,seq,rep,src,len);
            const auto literals=seq->lit;
            const auto commands=seq->sequences;
            const size_t tail=slots::parse<285>(ms,seq,rep,src,len);
            const size_t plain=tail+size_t(seq->lit-literals);
            const size_t matches=size_t(seq->sequences-commands);
            slots::w.longRuns=plain*8<len && matches*16<len-plain;
            return tail;
        }
    }
#undef SLOT
    return len;
}
