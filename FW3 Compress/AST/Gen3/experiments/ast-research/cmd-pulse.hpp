#pragma once
#include "cmd-window.hpp"
#include "pulse-order.hpp"
#ifdef CMD_PEAK
#include "pulse-meta.hpp"
#endif
namespace streamlab {
// A pair of commands shares one backwards stream. Both lanes' widths
// are known before either lane consumes a bit. The states remain local
// to the lane, and ranks are executed later in original order.
struct Pulse{
    // Research flags only. The command stream and state numbering stay fixed.
    static constexpr U packed=1u<<25,lookup=1u<<26,early=1u<<27;
    static constexpr auto rates=[]{
        std::array<U,512> a{};
        for(U v=1;v<512;++v){
            U n=9-std::bit_width(v);
            a[v]=(((v<<n)-256)<<16)+n;
        }
        return a;
    }();
    struct Table{W slot[256];};
#ifdef CMD_CHANNEL
    Table ll,ml[4],off[4];
#elif defined(CMD_JOINT)
    Table ll,ml[3],off[6];
#else
    Table ll,ml[2],off[4];
#endif
    struct Lane{U a,b,c;W gap;};
    struct Plan{W x,y,z,next;U total,k;};
    template<U opt,U alphabet,U cut=1,const tier::Book* book=nullptr,bool gap=alphabet==36>
    static bool load(Table& t,Source& s,bool pool=false){
        static_assert(!((opt&32) && (opt&1)));
        static_assert(!((opt&4096) && (opt&(1|16|32))));
        auto record=[pool](U base,U sym,U n)->W{
            U extra=book!=nullptr?book->bits[sym]:gap?LL_bits[sym]:alphabet==53?ML_bits[sym]:folded::Code<cut>::bits(sym);
            U value=book!=nullptr?book->base[sym]:gap?llBase[sym]:alphabet==53?mlBase[sym]:folded::Code<cut>::base(sym);
            U kind=gap?std::min(3u,sym):0;
#ifdef CHANNEL_INDEX
            if constexpr(gap)kind|=(pool?U(kind!=0):kind)<<2;
#endif
#ifdef CMD_JOINT
            if constexpr(gap)kind=jointgap::kind(sym);
#endif
            U stride=gap?extra:extra+n;
            if constexpr(opt&packed){
                static_assert(!(opt&(1|16|4096)) && (opt&(16u<<17)));
                // Low two bytes sum independently into transition bits
                // and total bits. Only the preceding gap supplies extras.
                W tag=gap?(W(kind)<<24)|(W(extra)<<56):(W(extra)<<24)|(W(extra)<<8);
                return (W(value)<<32)|tag|(base<<16)|(n*257u);
            }
            if constexpr(opt&4096){
                return n|(extra<<8)|(base<<16)|(((1u<<n)-1)<<24)|(W(value)<<32)|(W(kind)<<56);
            }else if constexpr((opt&16) && !gap)
                return stride|(n<<8)|(base<<16)|(extra<<24)|(W(value)<<32);
            else return n|(extra<<8)|(base<<16)|(kind<<24)|((opt&1)?stride<<26:0)|(W(value)<<32);
        };
        auto save=[&](U j,U base,U sym,U n){t.slot[j]=record(base,sym,n);};
        if constexpr(opt&(16u<<17)){
            // The reader encounters symbols in descending order. Their
            // intervals can be assigned from the end of the state space.
            constexpr U flags=opt>>17;
            U left=256;
#ifdef CMD_LADDER
            static_assert(CMD_LADDER==11 && !(flags&32));
            U previous=0;
#endif
#ifdef CMD_LADDER_FAST
            // Only the leading run is guaranteed to start at order 0.
            // The residual frequency at index 0 has no encoded bits.
            U prefix=std::min(alphabet-1,U(std::countl_one(s.top())));
            if(prefix>s.bits)return false;
            s.bits-=prefix;
            for(U i=alphabet-prefix;i;){
#else
            for(U i=alphabet;i;){
#endif
#ifdef CMD_LADDER
                U count=left;
                if(--i){
                    W next=s.top();
                    U k=std::bit_width(previous+1)-1;
                    U zeros=std::countl_zero(next),n=2*zeros+k+1;
                    if(zeros>8 || n>s.bits)return false;
                    count=U(next>>(64-n))-(1u<<k);
                    previous=count;
                    s.bits-=n;
                }
#else
                W next=s.top();
                if constexpr(flags&32){
                    U zeros=std::min(i,U(std::countl_one(next)));
                    if(zeros>s.bits)return false;
                    i-=zeros;s.bits-=zeros;
                    if(!i)break;
                    next=zeros>39?s.top():next<<zeros;
                }
                --i;
                U k=std::countl_zero(next);
                if(k>8 || 2*k+1>s.bits)return false;
                U count=U(next>>(63-2*k))-1;
                s.bits-=2*k+1;
#endif
                if(!count)continue;
                if(count>left)return false;
                left-=count;
                W flat=record(0,i,0);
                U minWidth=8-std::bit_width(count-1),threshold=(256>>minWidth)-count;
                order::enumerate<(opt>>14)&7>(left,count,[&](U rank,U pos){
                    U v=count+rank;
                    U n=(flags&64)?minWidth+U(rank<threshold):9-std::bit_width(v);
                    U rate=(opt&lookup)?rates[v]:(((v<<n)-256)<<16)+n;
                    if constexpr(opt&packed)t.slot[pos]=flat+rate+(U(B(rate))<<8);
                    else t.slot[pos]=flat+rate+((opt&16) && !gap?n<<8:0);
                });
            }
            return !left;
        }
        if constexpr(opt&8192){
#ifdef CMD_PEAK
            U f[alphabet];
            if(!meta::decode<1,alphabet>(s,f))return false;
#else
            U f[alphabet],sum=0;
            for(U i=alphabet;i-->0;){f[i]=s.frequency();sum+=f[i];}
            if(sum!=256)return false;
#endif
            U at=0;
            for(U i=0;i<alphabet;++i){
                U count=f[i];
                if(!count)continue;
                W flat=record(0,i,0);
                order::enumerate<(opt>>14)&7>(at,count,[&](U rank,U pos){
                    U v=count+rank,n=9-std::bit_width(v);
                    t.slot[pos]=flat+(((v<<n)-256)<<16)+n+((opt&16) && !gap?n<<8:0);
                });
                at+=count;
            }
            return true;
        }
        if constexpr(opt&32){
            // The normalized transition only depends on the current
            // frequency counter. Cache all 511 possibilities.
            static constexpr auto rate=[]{
                std::array<U,512> a{};
                for(U v=1;v<512;++v){
                    U n=9-std::bit_width(v);
                    a[v]=(((v<<n)-256)<<16)+(((opt&16) && !gap)?257*n:n);
                }
                return a;
            }();
            U f[alphabet],sum=0;
            for(U i=alphabet;i-->0;){f[i]=s.frequency();sum+=f[i];}
            if(sum!=256)return false;
            U at=0;B labels[256];W flat[alphabet];
            for(U i=0;i<alphabet;++i){
                if(!f[i])continue;
                flat[i]=record(0,i,0);
                for(U j=0;j<f[i];++j)labels[State<8,4>::position(at++)]=B(i);
            }
            for(U j=0;j<256;++j){
                U sym=labels[j];t.slot[j]=flat[sym]+rate[f[sym]++];
            }
            return true;
        }
        if constexpr(!(opt&8))return State<8,4>::unpack<alphabet>(s,save);
        U f[alphabet],sum=0;
        for(U i=alphabet;i-->0;){f[i]=s.frequency();sum+=f[i];}
        if(sum!=256)return false;
        static constexpr auto rev=[]{
            std::array<B,256> a{};
            for(U i=0;i<256;++i)a[i]=B(State<8,4>::position(i));
            return a;
        }();
        B symbols[256];U start=0;
        for(U i=0;i<alphabet;++i){
            std::memset(symbols+start,int(i),f[i]);start+=f[i];
        }
        for(U j=0;j<256;++j){
            U sym=symbols[rev[j]],v=f[sym]++,n=9-std::bit_width(v);
            save(j,(v<<n)-256,sym,n);
        }
        return true;
    }
    template<U opt>Plan plan(const Lane& s,bool last)const{
        W x=s.gap;
        U g=(opt&4096)?U(x>>56):(opt&1)?U(x>>24)&3:B(x>>24);
#ifdef CHANNEL_INDEX
        static_assert(!(opt&(4096|1|16)));
        W y=ml[g>>2].slot[s.b],z=off[g&3].slot[s.c],next=last?0:ll.slot[s.a];
#elif defined(CMD_CHANNEL)
        W y=ml[g].slot[s.b],z=off[g].slot[s.c],next=last?0:ll.slot[s.a];
#elif defined(CMD_JOINT)
        static_assert(!(opt&(1|4096|16)));
        W y=ml[g>>3].slot[s.b],z=off[g&7].slot[s.c],next=last?0:ll.slot[s.a];
#else
        W y=ml[g!=0].slot[s.b],z=off[g].slot[s.c],next=last?0:ll.slot[s.a];
#endif
        if constexpr(opt&packed){
            U widths=U(next)+U(y)+U(z);
            if constexpr(opt&early)widths+=U(x>>48)&0xff00u;
            return {x,y,z,next,U(B(widths>>8))+((opt&early)?0:U(x>>56)),B(widths)};
        }
        if constexpr(opt&16){
            if constexpr(opt&64){
                U widths=U(y)+U(z)+B(next)*257u+B(x>>8);
                return {x,y,z,next,B(widths),B(widths>>8)};
            }
            return {x,y,z,next,B(U(y)+U(z)+U(next)+B(x>>8)),U(B(next)+B(y>>8)+B(z>>8))};
        }
        U k=B(next)+B(y)+B(z);
        if constexpr(opt&1){
            U total=(U(x)>>26)+(U(y)>>26)+(U(z)>>26)+B(next);
            return {x,y,z,next,total,k};
        }else{
            U widths=U(next&255)+U(x&0xff00)+U(y)+U(z);
            return {x,y,z,next,B(widths)+U(B(widths>>8)),B(widths)};
        }
    }
    template<U opt,class Emit>static void issue(U j,Lane& s,Source bits,Plan p,Emit& emit)
#ifdef __clang__
        __attribute__((always_inline))
#endif
    {
        auto [x,y,z,next,total,k]=p;
        U u=B(next),v=(opt&16)?B(y>>8):B(y),L=(opt&packed)?U(x>>56):B(x>>8),
          P=(opt&(16|packed))?B(y>>24):B(y>>8),sum=total-k;
        W tail;U val;
        if constexpr((opt>>17)&15){
            // Low-end loads. By the first symbol, all 234 frequency
            // fields are behind us. Even the shortest header provides
            // more than the seven lookahead bytes used here.
            constexpr U flags=opt>>17;
            static_assert((opt&128) && !(opt&4096));
            U lo=bits.bits-total,split=bits.bits-k;
            auto bottom=[&]{
                W t;std::memcpy(&t,bits.data+(lo>>3),8);
                return t>>(lo&7);
            };
            auto upper=[&]{
                U a;std::memcpy(&a,bits.data+(split>>3),4);
                return a>>(split&7);
            };
            if constexpr(flags&2){
                tail=bottom();
                val=total<=57?U(tail>>sum):upper();
            }else if constexpr(flags&4){
                W word;std::memcpy(&word,bits.data+(bits.bits>>3)-7,8);
                val=U(word>>(56+(bits.bits&7)-k));
                tail=bottom();
            }else{
                tail=bottom();
                val=upper();
            }
            if constexpr(!(flags&8))val=_bzhi_u32(val,k);
        }else if constexpr(opt&128){
            // Exact-width extraction from the top without combining
            // the shifts used by transitions and by bypass fields.
            W word;std::memcpy(&word,bits.data+(bits.bits>>3)-7,8);
            U top=56+(bits.bits&7);
            val=_bzhi_u32(U(word>>(top-k)),k);
            if(total<=56)tail=word>>(top-total);
            else{bits.bits-=k;tail=bits.top()>>1>>(63-sum);}
        }else if constexpr(opt&2){
            // The word ends in the byte containing the first unread
            // bit. The 8-byte state prefix covers the low boundary.
            W word;std::memcpy(&word,bits.data+(bits.bits>>3)-7,8);
            U top=56+(bits.bits&7);
            val=_bzhi_u32(U(word>>(top-k)),k);
            if(total<=56)tail=_bzhi_u64(word>>(top-total),sum);
            else{bits.bits-=k;tail=bits.top()>>1>>(63-sum);}
        }else{
            W word=bits.top();
            val=U(word>>1>>(63-k));
            if(total<=56)tail=(word<<k)>>1>>(63-sum);
            else{bits.bits-=k;tail=bits.top()>>1>>(63-sum);}
        }
        s.gap=next;
        if constexpr(opt&4096){
            U mask=(U(next)>>24)|((U(y)>>24)<<8)|((U(z)>>24)<<16);
            U t=_pdep_u32(val,mask);
            s.a=B(next>>16)+B(t);
            s.b=B(y>>16)+B(t>>8);
            s.c=B(z>>16)+(t>>16);
        }else{
            s.a=B(next>>16)+_bzhi_u32(val,u);
            s.b=B(y>>16)+_bzhi_u32(val>>u,v);
            U last=val>>(u+v);
            if constexpr(opt&(8u<<17))last=_bzhi_u32(last,(opt&16)?B(z>>8):B(z));
            s.c=B(z>>16)+last;
        }
        U l=(U(x>>32)&((opt&(4096|packed))?0xffffff:~0u))+_bzhi_u32(U(tail),L);
        U m=U(y>>32)+_bzhi_u32(U(tail>>L),P);
        U r=U(tail>>(L+P));
        if constexpr(opt&128)r=_bzhi_u32(r,(opt&(16|packed))?B(z>>24):B(z>>8));
        r+=U(z>>32);
        emit(j,l,m,r);
    }
    template<U opt,U cut=folded::selected,U layout=tier::selected,class Emit>U read(const B* src,U bytes,Emit emit){
#ifdef CMD_LADDER
        static_assert((opt&(16u<<17)) && layout==10 && cut==3);
#endif
#ifdef CMD_METER
        CMD_START;
#endif
        if(bytes<2 || bytes>maxWire)return ~0u;
        U n=src[0]+256*src[1];
        if(!n)return bytes==2?0:~0u;
#ifdef CHANNEL_POOL
        const bool pool=n>channel::Mark;
        if(pool)n-=channel::Mark;
#endif
        if(n>maxCmd || bytes<=8 || !src[bytes-1])return ~0u;
        Source bits{src+8,U((bytes-9)*8+std::bit_width(src[bytes-1])-1)};
        for(U i=4;i-->0;)if(!load<opt,folded::Code<cut>::symbols,cut>(off[i],bits))return ~0u;
        if constexpr(layout){
            using Shape=tier::Layout<layout>;
#ifdef CMD_CHANNEL
#ifdef CHANNEL_POOL
            for(U i=pool?2u:4u;i-->0;)if(!load<opt,Shape::zero.size,1,&Shape::zero,false>(ml[i],bits))return ~0u;
#ifndef CHANNEL_INDEX
            if(pool){ml[2]=ml[1];ml[3]=ml[1];}
#endif
#else
            for(U i=4;i-->0;)if(!load<opt,Shape::zero.size,1,&Shape::zero,false>(ml[i],bits))return ~0u;
#endif
#else
#ifdef CMD_JOINT
            for(U i=0;i<256;++i){
                off[4].slot[i]=(W(1)<<32)|(i<<16);
                off[5].slot[i]=(W(2)<<32)|(i<<16);
            }
            if(!load<opt,Shape::positive.size,1,&Shape::positive,false>(ml[2],bits))return ~0u;
#endif
            if(!load<opt,Shape::positive.size,1,&Shape::positive,false>(ml[1],bits))return ~0u;
            if(!load<opt,Shape::zero.size,1,&Shape::zero,false>(ml[0],bits))return ~0u;
#endif
#ifdef CHANNEL_INDEX
            if(!load<opt,Shape::gap.size,1,&Shape::gap,true>(ll,bits,pool))return ~0u;
#elif defined(CMD_JOINT)
            if(!load<opt,jointgap::size,1,&jointgap::book,true>(ll,bits))return ~0u;
#else
            if(!load<opt,Shape::gap.size,1,&Shape::gap,true>(ll,bits))return ~0u;
#endif
        }else{
            for(U i=2;i-->0;)if(!load<opt,53>(ml[i],bits))return ~0u;
            if(!load<opt,36>(ll,bits))return ~0u;
        }
        if constexpr((opt>>17)&15)if((bits.bits>>3)+8>bytes-8)return ~0u;
#ifdef CMD_METER
        CMD_MARK(7);
#endif
        Lane lane[2]{};
        for(U j=0;j<2;++j){
            auto& s=lane[j];s.a=src[2+j*3];s.b=src[3+j*3];s.c=src[4+j*3];
            if(j<n){
                s.gap=ll.slot[s.a];s.a=B(s.gap>>16)+bits.pop(B(s.gap));
            }
        }
        U j=0;
        if constexpr(opt&256){
            #pragma clang loop unroll(disable)
            for(;j+2<n;++j){
                Lane& s=lane[(opt&512)?0:j&1];
                auto a=plan<opt>(s,false);
                if(a.total>bits.bits)return ~0u;
                issue<opt>(j,s,bits,a,emit);
                bits.bits-=a.total;
                if constexpr(opt&512)std::swap(lane[0],lane[1]);
            }
            if constexpr(opt&512)if(j&1)std::swap(lane[0],lane[1]);
        }else if constexpr(requires {emit.batch;}){
            static_assert((opt&4) && !(opt&256));
            while(j+4<=n){
                const U end=std::min(emit.batch,(n-j-2)&~1u);
                for(U i=0;i<end;i+=2){
                    auto a=plan<opt>(lane[0],false),b=plan<opt>(lane[1],false);
                    U need=a.total+b.total;
                    if(need>bits.bits)return ~0u;
                    issue<opt>(i,lane[0],bits,a,emit);
                    issue<opt>(i+1,lane[1],Source{bits.data,bits.bits-a.total},b,emit);
                    bits.bits-=need;
                }
                if(!emit.drain(end))return ~0u;
                j+=end;
            }
        }else
        for(;j+4<=n;j+=2){
            if constexpr(opt&4){
                auto a=plan<opt>(lane[0],false),b=plan<opt>(lane[1],false);
                U need=a.total+b.total;
                if(need>bits.bits)return ~0u;
                issue<opt>(j,lane[0],bits,a,emit);
                issue<opt>(j+1,lane[1],Source{bits.data,bits.bits-a.total},b,emit);
                bits.bits-=need;
            }else{
                #pragma unroll
                for(U k=0;k<2;++k){
                    auto a=plan<opt>(lane[k],false);
                    if(a.total>bits.bits)return ~0u;
                    issue<opt>(j+k,lane[k],bits,a,emit);
                    bits.bits-=a.total;
                }
            }
        }
        U tail=j;
        for(;j<n;++j){
            Lane& s=lane[j&1];bool last=j+2>=n;
            if(last && s.a)return ~0u;
            auto a=plan<opt>(s,last);
            if(a.total>bits.bits)return ~0u;
            if constexpr(requires {emit.batch;})issue<opt>(j-tail,s,bits,a,emit);
            else issue<opt>(j,s,bits,a,emit);
            bits.bits-=a.total;
        }
        for(auto& s:lane)if(s.a|s.b|s.c)return ~0u;
#ifdef CMD_METER
        CMD_MARK(8);
#endif
        if constexpr(requires {emit.batch;})if(!emit.drain(n-tail))return ~0u;
        return bits.bits?~0u:n;
    }
};
}
