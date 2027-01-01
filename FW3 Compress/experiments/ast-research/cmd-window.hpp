#pragma once
#include "cmd-weave.hpp"
namespace streamlab {
// A transition record is a single 64-bit load. Low byte is the transition
// width, next is the bypass width, then the destination and gap classes.
// Both width sums fit in their own byte, including three transitions.
struct Windows{
    using T=State<8,4>;
    struct Table{
        W slots[256];
        template<U alphabet,U prediction=0,const tier::Book* book=nullptr,bool gap=alphabet==36>bool load(Source& s){
            return T::unpack<alphabet>(s,[&](U slot,U base,U sym,U n){
                U extra,value;
                if constexpr(book!=nullptr){
                    extra=book->bits[sym];value=book->base[sym];
                }else if constexpr(gap){value=llBase[sym];extra=LL_bits[sym];}
                else if constexpr(alphabet==53){value=mlBase[sym];extra=ML_bits[sym];}
                else if constexpr(folded::selected>1){
                    constexpr U first=(1u<<folded::selected)-1;
                    extra=sym<first?0:sym-first+folded::selected;
                    value=sym<first?sym+1:1u<<extra;
                }else {value=1u<<sym;extra=Echo<prediction>::bits(sym);}
                U kind=gap?std::min(3u,sym):0;
                slots[slot]=n|(extra<<8)|(base<<16)|(kind<<24)|(W(value)<<32);
            });
        }
    };
    Table ll,ml[2],off[4];
    struct Lane{U a,b,c;W gap;};
    template<U lanes,bool split,U opt,U prediction=0,bool marked=false,class Emit>
    U read(const B* src,U bytes,Emit&& emit){
        static_assert(!prediction || (opt&2));
        constexpr U head=Weave<lanes,false,split>::headerBytes;
        if(bytes<2 || bytes>maxWire)return ~0u;
        U n=src[0]+256*src[1];
#ifdef CMD_ECHO_GATE
        if constexpr(marked){
            static_assert(prediction==1605);
            if(n<echoMark+probeCount)return ~0u;
            n-=echoMark;
        }
#else
        static_assert(!marked);
#endif
        if(!n)return bytes==2?0:~0u;
        if(n>maxCmd || bytes<=head)return ~0u;
        if constexpr(lanes==1)if(src[5]|src[6]|src[7])return ~0u;
        Source streams[lanes]{};
        U cursor=head;
        for(U i=0;i<(split?lanes:1);++i){
            U len=split && i+1<lanes?wide::load24(src+2+3*lanes+3*i):bytes-cursor;
            if(!len || len>bytes-cursor || !src[cursor+len-1])return ~0u;
            streams[i]={src+cursor,U((len-1)*8+std::bit_width(src[cursor+len-1])-1)};
            cursor+=len;
        }
        auto& header=streams[split?lanes-1:0];
#ifdef CMD_METER
        CMD_START;
#endif
        constexpr U symbols=prediction?Echo<prediction>::symbols:folded::Code<folded::selected>::symbols;
        for(U i=4;i-->0;)if(!off[i].load<symbols,prediction>(header))return ~0u;
        if constexpr(tier::selected){
            using Shape=tier::Layout<tier::selected>;
            if(!ml[1].load<Shape::positive.size,0,&Shape::positive,false>(header))return ~0u;
            if(!ml[0].load<Shape::zero.size,0,&Shape::zero,false>(header))return ~0u;
            if(!ll.load<Shape::gap.size,0,&Shape::gap,true>(header))return ~0u;
        }else{
            for(U i=2;i-->0;)if(!ml[i].load<53>(header))return ~0u;
            if(!ll.load<36>(header))return ~0u;
        }
#ifdef CMD_METER
        CMD_MARK(7);
#endif
        Lane stripe[lanes]{};
        for(U j=0;j<lanes;++j){
            auto& s=stripe[j];s.a=src[2+j*3];s.b=src[3+j*3];s.c=src[4+j*3];
            if(j<n){
                s.gap=ll.slots[s.a];
                s.a=B(s.gap>>16)+streams[split?j:0].pop(B(s.gap));
            }
        }
        History hist;
        auto step=[&](U j,Lane& s,Source& bits,bool last)
#if defined(CMD_INLINE) && defined(__clang__)
            __attribute__((always_inline))
#endif
        {
            W x=s.gap;
            U kind=B(x>>24);
            W y=ml[kind!=0].slots[s.b],z=off[kind].slots[s.c];
            if(last && s.a)return false;
            W next=last?0:ll.slots[s.a];s.gap=next;
            U u=B(next),v=B(y),L=B(x>>8),P=B(y>>8);
            U widths=U(next&255)+U(x&0xff00)+U(y)+U(z);
            U k=B(widths),sum=B(widths>>8),total=k+sum;
            if(total>bits.bits)return false;
            W word=bits.top(),tail;
            U val;
            if constexpr(opt&1){
                if(total<=56){
                    W both=word>>1>>(63-total);
                    tail=_bzhi_u64(both,sum);val=U(both>>sum);
                }else{
                    val=U(word>>1>>(63-k));Source rest=bits;
                    rest.bits-=k;tail=rest.top()>>1>>(63-sum);
                }
            }else{
                val=U(word>>1>>(63-k));
                if(total<=56)tail=(word<<k)>>1>>(63-sum);
                else{Source rest=bits;rest.bits-=k;tail=rest.top()>>1>>(63-sum);}
            }
            bits.bits-=total;
            s.a=B(next>>16)+_bzhi_u32(val,u);
            s.b=B(y>>16)+_bzhi_u32(val>>u,v);
            s.c=B(z>>16)+(val>>(u+v));
            U l=U(x>>32)+_bzhi_u32(U(tail),L);
            U m=U(y>>32)+_bzhi_u32(U(tail>>L),P);
            U r=U(z>>32)+U(tail>>(L+P));
            if constexpr(opt&2){
                emit(j,l,m,r);
            }else{
                U dist;
                if(r>3){
                    dist=r-3;hist.insert(dist);
                }else if(r==1)dist=hist.a;
                else{
                    dist=r==2?hist.b:hist.c;
                    if(r==3)hist.c=hist.b;
                    hist.b=hist.a;hist.a=dist;
                }
                emit(j,l,m,dist);
            }
            return true;
        };
        U j=0;
        for(;j+2*lanes<=n;j+=lanes){
            #pragma unroll
            for(U k=0;k<lanes;++k)if(!step(j+k,stripe[k],streams[split?k:0],false))return ~0u;
        }
        for(;j<n;++j)if(!step(j,stripe[j%lanes],streams[split?j%lanes:0],j+lanes>=n))return ~0u;
        for(U i=0;i<lanes;++i)if(stripe[i].a|stripe[i].b|stripe[i].c|streams[i].bits)return ~0u;
#ifdef CMD_METER
        CMD_MARK(8);
#endif
        return n;
    }
};
template<class Triple>void resolveRanks(Triple* out,U n){
    History h;
    for(U j=0;j<n;++j){
        U r=out[j].d;U d=h.resolve(r);out[j].d=d;
        if(r>2)h.c=h.b;
        if(r>1)h.b=h.a;
        h.a=d;
    }
}
}
