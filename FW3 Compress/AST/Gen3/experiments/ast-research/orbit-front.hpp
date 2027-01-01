#pragma once
#include "lead-chain.hpp"
#include "gap-anchor.hpp"
#ifdef GAP_ISLAND
extern unsigned gapVisits;
#endif
#ifdef GAP_SURVEY
#include "gap-survey.hpp"
#endif
#ifdef SHORT_AUDIT
#include "short-audit.hpp"
#endif
#ifdef LEAD_STATS
#include "lead-stats.hpp"
#endif
// Boundary-first parser. Validate repeat distances once, never per probe.
// The hot path issues independent loads for both candidate widths.
namespace orbit {
static __declspec(noinline) void gapSlow(SeqStore_t* seq,size_t literals,const BYTE* p,
                                         const BYTE* end,U32 code,size_t length){
    ZSTD_storeSeq(seq,literals,p,end,code,length);
}
template<unsigned bits,unsigned opt,unsigned lead=0,unsigned stride=0,bool absolute=false>
size_t front(ZSTD_MatchState_t* m,SeqStore_t* seq,U32* rep,const void* src,size_t n){
    const BYTE* const base=m->window.base;
    const BYTE* const start=static_cast<const BYTE*>(src);
    const BYTE* const end=start+n;
    const U32 lo=ZSTD_getLowestPrefixIndex(m,U32(end-base),m->cParams.windowLog);
    const BYTE* const floor=base+lo;
    auto p=start+(start==floor);
    auto anchor=start;
    auto wide=m->hashTable,slim=m->chainTable;
    auto big=[](U64 w){return ZSTD_hash8(w,bits,0);};
    auto small=[](U64 w){return bits==15?ZSTD_hash6(w,13,0):ZSTD_hash5(w,13,0);};
    auto put=[&](const BYTE* q){
        const auto w=MEM_readLE64(q);wide[big(w)]=slim[small(w)]=U32(q-base);
    };
    auto count=[&](const BYTE* x,const BYTE* y){
        if constexpr(lead>=16 && lead<32 && (lead&4)){
            if(end-x>=16){
                const auto mask=unsigned(_mm_movemask_epi8(fw3::ast::engine::detail::same16(x,y)))^65535u;
                if(mask){
#if defined(_MSC_VER)
                    unsigned long place;
                    _BitScanForward(&place,mask);
                    return size_t(place);
#else
                    return size_t(std::countr_zero(mask));
#endif
                }
                return 16+fw3::ast::engine::detail::countRemainder(x+16,y+16,end);
            }
            return fw3::ast::engine::detail::countRemainder(x,y,end);
        }
        if constexpr(opt&4)return fw3::ast::engine::detail::prefixLength(x,y,end);
        else return ZSTD_count(x,y,end);
    };
    const auto direct=[&](U32 code,size_t len){
        if constexpr(lead>=16 && (lead&1)){
            static_assert(sizeof(SeqDef)==8 && offsetof(SeqDef,mlBase)==6 && offsetof(SeqDef,offBase)==0);
            static_assert(std::endian::native==std::endian::little);
            if(len-MINMATCH<=65535){
                const U64 record=U64(code)|(U64(len-MINMATCH)<<48);
                std::memcpy(seq->sequences++,&record,sizeof record);
                return;
            }
        }
        ZSTD_storeSeqOnly(seq,0,code,len);
    };
    U32 a=rep[0]<=size_t(p-floor)?rep[0]:0;
    const auto gap=[&](size_t bytes,const BYTE* src,U32 code,size_t length){
        if constexpr(lead>=32 && (lead&2)){
            // anchor <= probe, and every probe still has at least nine bytes.
            // The pinned literal arena reserves the wild-copy padding.
            if(bytes<=8 && length-MINMATCH<=65535){
                static_assert(sizeof(SeqDef)==8 && offsetof(SeqDef,litLength)==4 && offsetof(SeqDef,mlBase)==6);
                static_assert(std::endian::native==std::endian::little && WILDCOPY_OVERLENGTH>=8);
                const auto record=U64(code)|(U64(bytes)<<32)|(U64(length-MINMATCH)<<48);
                std::memcpy(seq->lit,src,8);seq->lit+=bytes;
                std::memcpy(seq->sequences++,&record,8);
            }else gapSlow(seq,bytes,src,end,code,length);
        }else ZSTD_storeSeq(seq,bytes,src,end,code,length);
    };
    U32 b=rep[1]<=size_t(p-floor)?rep[1]:0;
    unsigned boost=0;
    const U32 absent=a?0:rep[0];
#ifdef SHORT_AUDIT
    ShortAudit<bits> audit;
#endif
    constexpr unsigned entries=(lead==3?256:lead==4?8192:lead==1 || lead==2?1024:1);
    alignas(64) U32 predicted[entries]{};
    const auto warm=[&](const BYTE* q){
        auto hash=big(MEM_readLE64(q));
        if constexpr(lead==1 || lead==5 || lead==7){
            _mm_prefetch(reinterpret_cast<const char*>(wide+hash),_MM_HINT_T0);
        }else{
            const auto index=wide[hash];
            const auto valid=index>lo && index<U32(q-base);
            _mm_prefetch(reinterpret_cast<const char*>(base+(valid?index:lo)),_MM_HINT_T0);
        }
    };
#ifdef LEAD_STATS
    Leads<bits> stats;
#endif
    while(end-p>=9){
#ifdef GAP_ISLAND
        ++gapVisits;
#endif
#ifdef LEAD_STATS
        ++stats.sums[0];
#endif
        const U32 pos=U32(p-base);
        const auto word=MEM_readLE64(p);
        constexpr bool late=lead>=24 && lead<32 && (lead&4);
        const auto look=late?word>>8:MEM_readLE64(p+1);
        const auto h=big(word),k=small(word);
        const U32 x=wide[h],y=slim[k];
#ifdef GAP_SURVEY
        if constexpr(bits==17)gaplab::mark(U32(p-start),x,y,U32(p-anchor));
#endif
        // p starts strictly above floor and moves only forward.
        constexpr bool relative=lead>=24;
        constexpr bool range=lead>=32 || (lead>=16 && (lead&2));
        const U32 dx=pos-x,dy=pos-y,span=pos-lo;
        // Invalid entries and self-references map to zero distance.
        // Unsigned subtraction sends positions beyond p outside the span.
        const U32 rx=dx<span?dx:0,ry=dy<span?dy:0;
        const bool ok=relative?rx!=0:range?U32(x-lo-1)<U32(pos-lo-1):(x>lo)&(x<pos);
        const bool good=relative?ry!=0:range?U32(y-lo-1)<U32(pos-lo-1):(y>lo)&(y<pos);
        const BYTE* from=relative?p-rx:base+(ok?x:lo);
        const BYTE* alt=relative?p-ry:base+(good?y:lo);
        constexpr bool gated=lead>=32 && (lead&4);
        const bool same=gated?(U32(look)==MEM_readLE32(p+1-a)?a:0)!=0:
            (U32(look)==MEM_readLE32(p+1-a)) & (a!=0);
        wide[h]=slim[k]=pos;
        const bool full=relative && range?(word==MEM_readLE64(from)?rx:0)!=0:
            (opt&8)?ok && word==MEM_readLE64(base+x):(word==MEM_readLE64(from)) & ok;
        const bool part=relative && range?(U32(word)==MEM_readLE32(alt)?ry:0)!=0:
            (opt&8)?!full && good && U32(word)==MEM_readLE32(base+y):(U32(word)==MEM_readLE32(alt)) & good;
#ifdef SHORT_AUDIT
        audit.add(p==anchor,same,full,part,ok?dx:0,good?dy:0,U32(word),a,base,pos,U32(start-base));
#endif
        const auto seed=[&](){
            wide[big(late?MEM_readLE64(p+1):look)]=pos+1;
            if constexpr(!(opt&1))slim[small(look)]=pos+1;
            if(end-p>=10)put(p+2);
        };
        const BYTE* stop;
        auto left=p;
        if(same){
            if constexpr(opt&16)seed();
            stop=p+5+count(p+5,p+5-a);
            gap(size_t(p+1-anchor),anchor,absolute?OFFSET_TO_OFFBASE(a):REPCODE1_TO_OFFBASE,size_t(stop-p-1));
        }else if(full){
            const auto bucket=lead==3?unsigned(BYTE(word)):unsigned(h)&(entries-1);
            if constexpr(lead>=1 && lead<=4){
                const U32 len=predicted[bucket];
                if(p==anchor && len && size_t(end-p)>=len+9)warm(p+len);
            }
            if constexpr(lead==5)if(end-p>=17)warm(p+8);
            if constexpr(opt&16)seed();
            stop=p+8+count(p+8,from+8);
            if constexpr(lead>=1 && lead<=4)if(p==anchor)predicted[bucket]=U32(stop-p);
            if constexpr(lead==6 || lead==7)if(end-stop>=9)warm(stop);
            b=a;a=relative?rx:pos-x;
            if(anchor==p){
                direct(OFFSET_TO_OFFBASE(a),size_t(stop-p));
                goto sent;
            }
            goto back;
        }else if(part){
            U32 z;z=wide[big(late?MEM_readLE64(p+1):look)];
            if constexpr(opt&16)seed();
            from=alt;
            stop=p+4+count(p+4,from+4);
            if(z>lo && z<=pos && MEM_readLE64(base+z)==(late?MEM_readLE64(p+1):look)){
                const auto next=p+9+count(p+9,base+z+8);
                if(next-stop>1){left=p+1;from=base+z;stop=next;}
            }
            b=a;a=U32(left-from);
back:
            while(left>anchor && from>floor && left[-1]==from[-1]){--left;--from;}
            gap(size_t(left-anchor),anchor,OFFSET_TO_OFFBASE(a),size_t(stop-left));
        }else{
            auto skip=1+((p-anchor)>>8);
            if constexpr(stride>=1 && stride<=10){
                constexpr int caps[]={0,4,8,12,16,24,32,48,64,96,128};
                skip=std::min(skip,decltype(skip)(caps[stride]));
            }
            if constexpr(stride==11)skip=std::bit_width(unsigned(skip));
            if constexpr(stride==12)skip=1+((p-anchor)>>9);
            if constexpr(stride==13)skip=1+((p-anchor)>>10);
            if constexpr(stride==14)skip=1+(((p-anchor)>>8)&31);
            if constexpr(stride==15)skip=1+(((p-anchor)>>8)&63);
            // Avoid locking on one phase of a short periodic structure.
            if constexpr(stride>=16 && stride<=19){
                constexpr int cap=8<<(stride-16);
                if(skip>=cap)skip=cap+((word>>13)&3);
            }
            if constexpr(stride==20)skip=1+(((p-anchor)>>8)&15);
            if constexpr(stride==21)skip=1+(((p-anchor)>>8)&7);
            if constexpr(stride==22)skip=std::min(skip,decltype(skip)(17));
            if constexpr(stride==23)skip=std::min(skip,decltype(skip)(31));
            if constexpr(stride>=32){
                if(skip>16)skip=markerStep<stride-32>(p,anchor,end);
            }else if constexpr(stride>=24 && stride<=31){
                if(skip>16){
                    // A low-cost hint can temporarily return the search to
                    // contiguous positions. Never accept a match on a hint.
                    constexpr U64 ones=0x0101010101010101ull,hi=ones<<7;
                    auto adjacent=word^(word>>8);
                    auto zeros=[](U64 w){return (w-0x0101010101010101ull)&~w&0x8080808080808080ull;};
                    bool hint;
                    if constexpr(stride%4==0)hint=bool(zeros(word)) || !(word&hi);
                    if constexpr(stride%4==1)hint=bool(zeros(adjacent)&(hi>>8)) || !(word&hi);
                    if constexpr(stride%4==2)hint=bool(zeros(adjacent)&(hi>>8)) || bool(zeros(word));
                    if constexpr(stride%4==3)hint=bool((zeros(adjacent)&(hi>>8))|zeros(word)) || !(word&hi);
                    if(boost){--boost;skip=2;}
                    else if(hint){boost=stride<28?7:15;skip=1;}
                    else if constexpr(stride>=28)skip=std::min(skip,decltype(skip)(64));
                }
            }
            if(end-p<=skip)break;
            p+=skip;continue;
        }
sent:
        if constexpr(stride>=24 && stride<=31)boost=0;
#ifdef LEAD_STATS
        stats.note(p,end,stop,anchor,base,wide,lo,a,unsigned(h),unsigned(k),full && !same);
#endif
        anchor=stop;
        if(end-stop<8)break;
        if constexpr(!(opt&16))seed();
        if constexpr(opt&2)put(stop-1);
        else {
            const auto tail=MEM_readLE64(stop-2);
            wide[big(tail)]=U32(stop-base)-2;
            slim[small(tail>>8)]=U32(stop-base)-1;
        }
        if constexpr(lead>=8 && lead<14){
            if((lead&1) || (full && !same))
                anchor=follow<bits,lead-8>(base,anchor,end,lo,wide,slim,seq,a,b);
        }
        while(end-anchor>=8 && (gated?(MEM_read32(anchor)==MEM_read32(anchor-b)?b:0)!=0:
                                    ((MEM_read32(anchor)==MEM_read32(anchor-b)) & (b!=0)))){
            auto len=4+count(anchor+4,anchor+4-b);
            put(anchor);std::swap(a,b);
            direct(absolute?OFFSET_TO_OFFBASE(a):REPCODE1_TO_OFFBASE,len);
#ifdef LEAD_STATS
            stats.pending=false;
#endif
            anchor+=len;
        }
        p=anchor;
    }
    if(b)rep[1]=b;else if(absent && a)rep[1]=absent;
    if(a)rep[0]=a;
    return size_t(end-anchor);
}
}
