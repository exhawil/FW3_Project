#pragma once
#ifdef SHORT_VECTOR
#include "short-extend.hpp"
#endif
// Compact specialization of Orbit 570. All alternatives must publish every
// entry, including a short candidate bypassed by a higher priority match.
namespace orbit {
template<unsigned bits,unsigned policy>
size_t shortSearch(ZSTD_MatchState_t* m,SeqStore_t* seq,U32* rep,const void* src,size_t n){
    const auto base=m->window.base;
    const auto start=static_cast<const BYTE*>(src),end=start+n;
    const U32 lo=ZSTD_getLowestPrefixIndex(m,U32(end-base),m->cParams.windowLog);
    const auto floor=base+lo;
    auto wide=m->hashTable,slim=m->chainTable;
    constexpr bool hint=policy>=7 && policy<=10;
    constexpr bool packed=policy==11 || policy==12;
    alignas(64) BYTE first[hint?8192:1]{};
    const U32 origin=U32(start-base);
    // Top bit marks a local write, low 17 bits are the block position.
    // Refuse the alternate representation if any initial entry is ambiguous.
    if constexpr(packed){
        U32 used=0;
        for(unsigned j=0;j<8192;++j)used|=slim[j];
        if((used>>31) || n>131072)return shortSearch<bits,0>(m,seq,rep,src,n);
    }
    auto big=[](U64 w){return ZSTD_hash8(w,bits,0);};
    auto key=[](U64 w){return bits==15?ZSTD_hash6(w,13,0):ZSTD_hash5(w,13,0);};
    const auto record=[&](size_t k,U64 w,U32 pos){
        if constexpr(hint)first[k]=BYTE(w);
        if constexpr(packed)slim[k]=0x80000000u|((U32(w)&0x3fff)<<17)|(pos-origin);
        else slim[k]=pos;
    };
    const auto publish=[&](const BYTE* p){
        const auto w=MEM_readLE64(p);
        wide[big(w)]=U32(p-base);record(key(w),w,U32(p-base));
    };
    auto count=[&](const BYTE* x,const BYTE* y){
#ifdef SHORT_VECTOR
        if constexpr(policy>=13 && policy<=20)return measureRun<policy>(x,y,end);
#endif
        return fw3::ast::engine::detail::prefixLength(x,y,end);
    };
    auto p=start+(start==floor),anchor=start;
    U32 a=rep[0]<=size_t(p-floor)?rep[0]:0;
    U32 b=rep[1]<=size_t(p-floor)?rep[1]:0;
    const auto absent=a?0:rep[0];
    while(end-p>=9){
        const U32 pos=U32(p-base),span=pos-lo;
        const auto w=MEM_readLE64(p),look=MEM_readLE64(p+1);
        const auto h=big(w),k=key(w);
        // Keep the load address independent of the final distance whenever
        // possible. The floor itself is readable but not a permitted match.
        constexpr auto form=(policy-32)%4;
        auto address=[&](U32 slot){
            if constexpr(form==0)return base+(pos-slot<span?slot:pos);
            if constexpr(form==1)return floor+std::min(slot-lo,span);
            if constexpr(form==2)return floor+(slot-lo<span?slot-lo:0);
            return base+(slot-lo-1<span-1?slot:lo);
        };
        auto candidate=[&](U32 slot){
            const U32 d=pos-slot;
            if constexpr(policy>=32 && form==0)return d;
            if constexpr(policy>=32 && form==3)return d;
            return d<span?d:0;
        };
        constexpr bool addrWide=policy>=32 && policy<40;
        constexpr bool addrSlim=policy>=36;
        const U32 sx=wide[h],dx=pos-sx;
        const U32 rx=addrWide?candidate(sx):(dx<span?dx:0);
        const bool recent=(U32(look)==MEM_readLE32(p+1-a)) & (a!=0);
        const auto source=addrWide?address(sx):p-rx;
        const U64 longWord=MEM_readLE64(source);
        const bool full=addrWide && (form==0 || form==3)?
            ((w==longWord)&(sx-lo-1<span-1)):(w==longWord?rx:0)!=0;
        const auto narrow=[&](U32 dy){
            U32 ry=dy<span?dy:0;
            if constexpr(policy==3)if(!ry)return U32(0);
            if constexpr(policy==6)if(rx==ry)return U32(w)==U32(longWord)?ry:0;
            return U32(w)==MEM_readLE32(p-ry)?ry:0;
        };
        U32 ry=0;
        if constexpr(addrSlim){
            const auto sy=slim[k];
            const auto word=MEM_readLE32(address(sy));
            if constexpr(form==0 || form==3)
                ry=((U32(w)==word)&(sy-lo-1<span-1))?pos-sy:0;
            else ry=U32(w)==word?candidate(sy):0;
        }else if constexpr(hint){
            const auto tag=first[k];
            const bool possible=(tag==0)|(tag==BYTE(w));
            const auto dy=pos-slim[k];
            if constexpr(policy==7)ry=narrow(possible?dy:0);
            if constexpr(policy==8){if(possible)ry=narrow(dy);}
            if constexpr(policy==9){if(possible && !full && !recent)ry=narrow(dy);}
            if constexpr(policy==10)ry=narrow((possible && !full)?dy:0);
        }else if constexpr(packed){
            const U32 entry=slim[k];
            const bool local=entry>>31;
            const bool possible=(!local)|(((entry>>17)&0x3fff)==(U32(w)&0x3fff));
            const U32 dy=pos-(local?origin+(entry&131071):entry);
            if constexpr(policy==11)ry=narrow(possible?dy:0);
            else if(possible)ry=narrow(dy);
        }else if constexpr(policy==2){
            if(!recent && !full)ry=narrow(pos-slim[k]);
        }else{
            const U32 dy=pos-slim[k];
            if constexpr(policy==1 || policy==3){
                if(!recent && !full)ry=narrow(dy);
            }else if constexpr(policy==4){
                if(p!=anchor || !(recent|full))ry=narrow(dy);
            }else if constexpr(policy==5){
                if(!full)ry=narrow(dy);
            }else ry=narrow(dy);
        }
        wide[h]=pos;record(k,w,pos);
        const BYTE* stop;
        auto left=p;
        const BYTE* from;
        // Decide a literal without serial branches on each candidate.
        // Preserve the same index writes and adaptive step on every miss.
        if constexpr(policy>=21 && policy<=28){
            const U32 ready=U32(recent)|U32(full)|ry;
            const bool miss=(policy&1)?!ready:!(recent|full|(ry!=0));
            if constexpr(policy<=22){
                if(miss)goto literal;
            }else if constexpr(policy<=24){
                if((p!=anchor)&miss)goto literal;
            }else if constexpr(policy<=26){
                if(miss && p-anchor<256){++p;continue;}
            }else{
                if(full & !recent)goto direct;
                if(miss)goto literal;
            }
        }
        if(recent){
            stop=p+5+count(p+5,p+5-a);
            ZSTD_storeSeq(seq,size_t(p+1-anchor),anchor,end,REPCODE1_TO_OFFBASE,size_t(stop-p-1));
        }else if(full){
direct:
            b=a;a=rx;from=source;
            stop=p+8+count(p+8,from+8);
            if(p==anchor){
                ZSTD_storeSeqOnly(seq,0,OFFSET_TO_OFFBASE(a),size_t(stop-p));
                goto sent;
            }
            goto back;
        }else if(ry){
            from=p-ry;
            const auto z=wide[big(look)];
            stop=p+4+count(p+4,from+4);
            if(z>lo && z<=pos && MEM_readLE64(base+z)==look){
                const auto next=p+9+count(p+9,base+z+8);
                if(next-stop>1){left=p+1;from=base+z;stop=next;}
            }
            b=a;a=U32(left-from);
            goto back;
        }else goto literal;
        goto sent;
literal:
        {
            const auto step=1+((p-anchor)>>8);
            if(end-p<=step)break;
            p+=step;continue;
        }
back:
        while(left>anchor && from>floor && left[-1]==from[-1]){--left;--from;}
        ZSTD_storeSeq(seq,size_t(left-anchor),anchor,end,OFFSET_TO_OFFBASE(a),size_t(stop-left));
sent:
        anchor=stop;
        if(end-stop<8)break;
        wide[big(look)]=pos+1;record(key(look),look,pos+1);
        publish(p+2);
        const auto tail=MEM_readLE64(stop-2);
        wide[big(tail)]=U32(stop-base)-2;
        record(key(tail>>8),tail>>8,U32(stop-base)-1);
        while(end-anchor>=8 && ((MEM_read32(anchor)==MEM_read32(anchor-b)) & (b!=0))){
            auto len=4+count(anchor+4,anchor+4-b);
            publish(anchor);std::swap(a,b);
            ZSTD_storeSeqOnly(seq,0,REPCODE1_TO_OFFBASE,len);
            anchor+=len;
        }
        p=anchor;
    }
    if constexpr(packed){
        for(unsigned j=0;j<8192;++j){
            U32 v=slim[j];
            slim[j]=(v>>31)?origin+(v&131071):v;
        }
    }
    if(b)rep[1]=b;else if(absent && a)rep[1]=absent;
    if(a)rep[0]=a;
    return size_t(end-anchor);
}
}
