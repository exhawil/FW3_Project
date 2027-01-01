#pragma once
#include "cmd-state.hpp"
#include "echo.hpp"
#include "fold.hpp"
#include "tier.hpp"
#ifdef CHANNEL_POOL
#include "channel.hpp"
#endif
#ifdef CMD_JOINT
#include "joint.hpp"
#endif
namespace streamlab {
#ifdef CMD_ECHO_GATE
// Values above the maximum possible match count signal a different
// distance alphabet without adding bytes to ordinary sections.
inline constexpr U echoMark=maxCmd+1,probeCount=128;
inline bool hasEcho(const B* p,size_t n){return n>=2 && p[0]+256u*p[1]>=echoMark;}
#endif
// Commands use shared models and retain the single global distance
// history. Only their tANS states are striped by command ordinal.
// A separate bypass stream is optional. No state crosses a block.
template<U lanes,bool side,bool split=false>struct Weave:Codec<29,8,4,true>{
    static_assert(lanes>0 && lanes<=4);
    static_assert(!split || !side);
    static constexpr U headerBytes=std::max(8u,2+3*lanes+3*U(side)+3*(lanes-1)*U(split));
    struct Writer{U a=M,b=M,c=M,delayed=0,len=0;};
    struct Reader{U a,b,c;Item gap;};
#ifdef CMD_ECHO_GATE
    template<class Commands>static bool useful(Commands cmd,U n){
        if(n<probeCount || n>65535-echoMark)return false;
        History h;U gross=0;
        for(U i=0;i<probeCount;++i){
            U d=cmd[i].distance;
            bool closeBy=(d+16-h.a<32)|(d+16-h.b<32)|(d+16-h.c<32);
            bool hit=closeBy & (d>=256) & (d!=h.a) & (d!=h.b) & (d!=h.c);
            gross+=hit?std::bit_width(d+3)-6:0;
            if((d!=h.a)&(d!=h.b))h.c=h.b;
            if(d!=h.a)h.b=h.a;
            h.a=d;
        }
        return gross>=32;
    }
    template<class Commands>U selected(B* dst,Entry* tmp,Commands cmd,U n){
        if(!useful(cmd,n))return write(dst,tmp,cmd,n);
        U z=write<1605>(dst,tmp,cmd,n);
        dst[0]=B(n+echoMark);dst[1]=B((n+echoMark)>>8);
        return z;
    }
#endif
    template<U prediction=0,U stage=0,U cut=folded::selected,U fit=folded::fitMode,U layout=tier::selected,class Commands>U write(B* dst,Entry* tmp,Commands cmd,U n){
        using R=folded::Code<cut>;
        using Shape=tier::Layout<layout>;
        static_assert(!layout || (cut==3 && (stage==0 || (stage&4))));
        static_assert(cut==1 || (!prediction && !split && !side && lanes==2 && !(stage&50)));
        static_assert(!stage || (!prediction && !split && !side && lanes==2));
#if !defined(CMD_FUSE) || !defined(CMD_RANK)
        static_assert(!stage);
#endif
        using Predictor=Echo<prediction>;
        constexpr U symbols=cut==1?Predictor::symbols:R::symbols;
        static_assert(!prediction || (lanes==2 && !split && !side));
        Predictor predictor;
#ifdef CMD_METER
        CMD_START;
#endif
        if(n>maxCmd)return ~0u;
        dst[0]=B(n);dst[1]=B(n>>8);if(!n)return 2;
        std::memset(dst+2,0,headerBytes-2);
        U tailBits=0;
        if constexpr(requires{cmd.prepare(*this);}){
            cmd.prepare(*this);
        }else{
        constexpr U banks=1u<<((stage>>4)&3);
        alignas(64) U freq[banks][320];
        if constexpr(banks>1)std::memset(freq,0,sizeof(freq));
        else{
            for(auto& t:ml)std::fill_n(t.count,53,0);
            for(auto& t:off)std::fill_n(t.count,symbols,0);
#ifdef CMD_JOINT
            std::fill_n(ll.count,jointgap::size,0);
#else
            std::fill_n(ll.count,36,0);
#endif
        }
        History hist;
        for(U j=0;j<n;++j){
            auto&& x=cmd[j];
            U l,m;
            if constexpr(layout){
                l=B(Shape::gap.classify(x.literal));m=B(Shape::match(x.literal,x.match-3));
            }else if constexpr(stage&64){
                U a=x.literal,b=x.match-3;
                l=a<64?ZSTD_LLcode(a&63):18+std::bit_width(a);
                m=b<128?ZSTD_MLcode(b&127):35+std::bit_width(b);
            }else{l=ZSTD_LLcode(x.literal);m=ZSTD_MLcode(x.match-3);}
#ifdef CMD_RANK
            U dist=x.distance;
            U r=dist==hist.c?3:dist+3;
            r=dist==hist.b?2:r;
            r=dist==hist.a?1:r;
            U raw=r;
            if constexpr(prediction)r=predictor.encode(hist,r,dist,x.literal,x.match);
            U d=std::bit_width(r)-1;
            if constexpr(stage&1){
                if((dist!=hist.a)&(dist!=hist.b))hist.c=hist.b;
                if(dist!=hist.a)hist.b=hist.a;
            }else{
                if(raw>2)hist.c=hist.b;
                if(raw>1)hist.b=hist.a;
            }
            hist.a=dist;
#else
            U r=hist.rank(x.distance);
            if constexpr(prediction)r=predictor.encode(hist,r,x.distance,x.literal,x.match);
            U d=std::bit_width(r)-1;
            advance(hist,x.distance);
#endif
            U residueBits=0;
            if constexpr(cut>1){
                residueBits=r>R::direct?d:0;
                d=r>R::direct?d+R::bias:r-1;
            }
#ifdef CMD_CHANNEL
            static_assert(banks==1 && layout==10 && cut==3 && stage==644);
            U g=std::min(l,3u);
            ++ll.count[l];++ml[g].count[m];++off[g].count[d];
#elif defined(CMD_JOINT)
            static_assert(banks==1 && layout==10 && cut==3 && stage==644);
            l=jointgap::symbol(l,r);
            ++ll.count[l];++ml[jointgap::mg(l)].count[m];++off[jointgap::dg(l)].count[d];
#else
            if constexpr(banks>1){
                U* v=freq[j&(banks-1)];
                ++v[l];++v[64+mgroup(l)*64+m];++v[192+dgroup(l,m)*32+d];
            }else{
                ++ll.count[l];++ml[mgroup(l)].count[m];++off[dgroup(l,m)].count[d];
            }
#endif
            if constexpr(stage&2){
                U L=LL_bits[l],P=ML_bits[m],len=L+P+d;
                // Every raw length class starts at a multiple of its
                // residual range. Match lengths are biased by three.
                U a=(stage&4)?_bzhi_u32(x.literal,L):x.literal-llBase[l];
                U b=(stage&4)?_bzhi_u32(x.match-3,P):x.match-mlBase[m];
                U t=a|(b<<L)|((r-(1u<<d))<<((L+P)&31));
                tmp[j]={len>32?r:t,B(l),B(m),B(d),B(len)};
            }else tmp[j]={r,B(l),B(m),B(d),B(prediction?Predictor::bits(d):residueBits)};
            if constexpr(side)tailBits+=LL_bits[l]+ML_bits[m]+d;
        }
#ifdef CMD_METER
        CMD_MARK(0);
#endif
        if constexpr(banks>1){
            auto join=[&](U* out,U first,U size){
                for(U j=0;j<size;++j){
                    U value=0;
                    for(U k=0;k<banks;++k)value+=freq[k][first+j];
                    out[j]=value;
                }
            };
            join(ll.count,0,36);
            for(U i=0;i<2;++i)join(ml[i].count,64+i*64,53);
            for(U i=0;i<4;++i)join(off[i].count,192+i*32,23);
        }
        }
        B buf[2048];Stack header{buf};
#ifdef CHANNEL_POOL
        static_assert(channel::Mark==maxCmd && Shape::zero.size==42);
        const U a=ll.count[1],b=ll.count[2],c=n-ll.count[0]-a-b;
        const bool pool=n<=channel::Limit && channel::gain<16>(ml,a,b,c)<224*16;
        if(pool){
            // Reserve counts above the greatest physically possible
            // count for sections sharing a positive-gap length table.
            dst[0]=B(n+channel::Mark);dst[1]=B((n+channel::Mark)>>8);
            for(U j=0;j<Shape::zero.size;++j)ml[1].count[j]+=ml[2].count[j]+ml[3].count[j];
        }
#endif
#ifdef ROUTE_METER
        auto t0=routeMeter::now();
#ifdef SCOUT_COUNT
        unsigned aux;
        auto clock0=__rdtscp(&aux);
#endif
#endif
#ifdef CMD_JOINT
        ll.setup<jointgap::size>(header);
#else
        ll.setup<Shape::gap.size,fit==6?0:fit>(header);
#endif
#ifdef ROUTE_FLAT
        // Keep each normalized model, but concatenate all six inverse
        // state ranges and move its range offset into the symbol rate.
        constexpr bool flat=requires{cmd.token(0);};
        alignas(64) Rate rates[256];
        alignas(64) uint16_t states[6*M+15];
        if constexpr(flat){
            static_assert(layout && M==256 && symbols<=32 && lanes==2 && !split && !side);
            ml[0].template setup<Shape::zero.size,fit==6?0:fit,true>(header,rates,states,0);
            ml[1].template setup<Shape::positive.size,fit==6?0:fit,true>(header,rates+64,states+M,M);
            for(U j=0;j<4;++j)off[j].template setup<symbols,fit,true>(
                header,rates+128+j*32,states+(j+2)*M,(j+2)*M);
        }else{
#endif
#ifdef CMD_CHANNEL
        static_assert(layout==10 && cut==3 && stage==644 && !fit);
#ifdef CHANNEL_POOL
        for(U j=0;j<(pool?2u:4u);++j)ml[j].template setup<Shape::zero.size>(header);
        if(pool){
            std::memcpy(&ml[2].enc,&ml[1].enc,sizeof(ml[1].enc));
            std::memcpy(&ml[3].enc,&ml[1].enc,sizeof(ml[1].enc));
        }
#else
        for(auto& t:ml)t.template setup<Shape::zero.size>(header);
#endif
#else
        if constexpr(layout){
            ml[0].template setup<Shape::zero.size,fit==6?0:fit>(header);
            ml[1].template setup<Shape::positive.size,fit==6?0:fit>(header);
        }else for(auto& t:ml)t.template setup<53,fit==6?0:fit>(header);
#endif
#ifdef CMD_JOINT
        ml[2].template setup<Shape::positive.size>(header);
        for(U j=0;j<4;++j)off[j].template setup<symbols,fit>(header);
        // Both implied symbols consume zero bits, leaving the lane's
        // distance state unchanged. No table for this is put on wire.
        static_assert(M==256 && symbols==27 && layout==10);
        off[4].enc.rate[0]=off[4].enc.rate[1]={0,-256};
        for(U j=0;j<256;++j)off[4].enc.index[j]=uint16_t(256+j);
#else
        for(auto& t:off)t.template setup<symbols,fit>(header);
#endif
#ifdef ROUTE_FLAT
        }
#endif
        U extra=side?(tailBits/8+1):0;
        if constexpr(side)wide::store24(dst+2+3*lanes,extra);
        Stack tail{dst+headerBytes},bits{dst+headerBytes+extra};
#ifdef CMD_METER
        CMD_MARK(1);
#endif
        Writer lane[lanes];
#ifdef ROUTE_METER
#ifdef SCOUT_COUNT
        auto clock1=__rdtscp(&aux);
        if(n<=32){
            ++routeMeter::counts[0];
            routeMeter::counts[1]+=n;
            routeMeter::counts[2]+=clock1-clock0;
        }
        routeMeter::counts[3]+=clock1-clock0;
#endif
        auto t1=routeMeter::now();
#ifdef SCOUT_COUNT
        if(n<=32)routeMeter::cells[10]+=t1-t0;
#endif
        routeMeter::cells[2]+=t1-t0;
#endif
#ifdef CMD_FUSE
        if constexpr(lanes==2 && !split && !side){
            U cursor=0;
            constexpr U flow=(stage>>8)&3;
            if constexpr(flow==2)bits.dst[0]=0;
            auto append=[&](W word,U length) __attribute__((always_inline)){
                U offset=cursor&7;
                B* address=bits.dst+(cursor>>3);
                cursor+=length;
                W shifted=word<<offset;
                W full=shifted|(flow==2?W(*address):bits.value);
                std::memcpy(address,&full,8);
                if constexpr(flow==1)bits.value=full>>((offset+length)&~7u);
                if constexpr(flow==3){
                    W last=length<7?full:shifted;
                    bits.value=last>>((offset+length)&~7u);
                }
            };
            auto put=[&](U j,Writer& s) __attribute__((always_inline)){
                auto [r,l,m,d,pad]=[&]{
                    if constexpr(requires{cmd.token(j);})return cmd.token(j);
                    else return tmp[j];
                }();
                U tailLen=pad;
                W extraBits=r;
                if constexpr(requires{cmd.upper();}){
                    if(pad>32)[[unlikely]]extraBits|=W(cmd.upper())<<32;
                }else if(!(stage&2) || pad>32){
                    auto&& lengths=[&]() -> decltype(auto) {
                        if constexpr(requires{cmd.low(j);})return cmd.low(j);
                        else if constexpr(stage&128){
                            static_assert(stage&4);
                            auto& seq=cmd.store->sequencesStart[j];
                            return Cmd{seq.litLength,U(seq.mlBase)+3,0};
                        }else if constexpr(requires{cmd.lengths(j);})return cmd.lengths(j);
                        else return cmd[j];
                    }();
                    U L=layout?Shape::gap.bits[l]:LL_bits[l];
                    U P=layout?(l?Shape::positive:Shape::zero).bits[m]:ML_bits[m];
                    tailLen=L+P+(prediction || cut>1?pad:d);
                    U a=(layout || (stage&4))?_bzhi_u32(lengths.literal,L):lengths.literal-llBase[l];
                    U b=(layout || (stage&4))?_bzhi_u32(lengths.match-3,P):lengths.match-mlBase[m];
                    extraBits=W(a)|(W(b)<<L)|(W(cut>1?_bzhi_u32(r,pad):r-(1u<<d))<<(L+P));
                }
                U A=s.a,B0=s.b,C=s.c;
#ifdef ROUTE_FLAT
                auto push=[&](U& state,U key){
                    auto rate=rates[key];
                    U n=(state+rate.delta)>>9;
                    state=states[int(state>>n)+rate.start];return n;
                };
                U u=ll.push(s.a,l),v,w;
                if constexpr(flat){
#if ROUTE_FLAT>=2
                    v=push(s.b,m);w=push(s.c,128+d);
#else
                    v=push(s.b,m+mgroup(l)*64);w=push(s.c,128+d+dgroup(l,m)*32);
#endif
                }else{
                    v=ml[mgroup(l)].push(s.b,m);w=off[dgroup(l,m)].push(s.c,d);
                }
#else
#ifdef CMD_CHANNEL
                U g=std::min(3u,U(l));
                U u=ll.push(s.a,l),v=ml[g].push(s.b,m),w=off[g].push(s.c,d);
#elif defined(CMD_JOINT)
#ifdef JOINT_KEYS
                constexpr bool tape=requires{cmd.token(j);};
                U g=tape?m>>6:jointgap::mg(l),h=tape?d>>5:jointgap::dg(l);
                U u=ll.push(s.a,l),v=ml[g].push(s.b,m&63),w=off[h].push(s.c,d&31);
#else
                U u=ll.push(s.a,l),v=ml[jointgap::mg(l)].push(s.b,m),w=off[jointgap::dg(l)].push(s.c,d);
#endif
#else
                U u=ll.push(s.a,l),v=ml[mgroup(l)].push(s.b,m),w=off[dgroup(l,m)].push(s.c,d);
#endif
#endif
                U t;
                if constexpr(stage&8)t=s.delayed|((_bzhi_u32(B0,v)|(_bzhi_u32(C,w)<<v))<<s.len);
                else t=s.delayed|((B0&((1u<<v)-1))<<s.len)|((C&((1u<<w)-1))<<(s.len+v));
                U count=s.len+v+w;
                s.delayed=A&((1u<<u)-1);s.len=u;
                // Leave room for seven pending bits and avoid a shift by 64.
                if constexpr(flow){
                    if(tailLen+count>56)[[unlikely]]{
                        append(extraBits,tailLen);append(t,count);
                    }else append(extraBits|(W(t)<<tailLen),tailLen+count);
                }else if(tailLen+count>56)[[unlikely]]{
                    bits.push(extraBits,tailLen);bits.push(t,count);
                }else{
                    bits.value|=(extraBits|(W(t)<<tailLen))<<bits.used;
                    bits.used+=tailLen+count;
                    std::memcpy(bits.dst+bits.bytes,&bits.value,8);
                    bits.bytes+=bits.used/8;bits.value>>=bits.used&~7u;bits.used&=7;
                }
            };
            U i=n;
            if(i&1)put(--i,lane[0]);
            while(i){put(i-1,lane[1]);put(i-2,lane[0]);i-=2;}
            if constexpr(flow){
                bits.bytes=cursor>>3;bits.used=cursor&7;
                if constexpr(flow==2)bits.value=bits.dst[bits.bytes];
            }
        }else
#endif
        for(U part=0;part<(split?lanes:1);++part){
        U start=split && part<n?part+1+(n-1-part)/lanes*lanes:split?0:n;
        for(U i=start;i;){
            U j=i-1;i=i>(split?lanes:1)?i-(split?lanes:1):0;
            auto [r,l,m,d,pad]=tmp[j];
            auto& s=lane[j%lanes];
            auto&& lengths=[&]() -> decltype(auto) {
                if constexpr(requires{cmd.lengths(j);})return cmd.lengths(j);
                else return cmd[j];
            }();
            auto& matchBook=l?Shape::positive:Shape::zero;
            W x=lengths.literal-(layout?Shape::gap.base[l]:llBase[l]);
            W y=lengths.match-(layout?matchBook.base[m]:mlBase[m]);
            W z=cut>1?r&((1u<<pad)-1):r-(1u<<d);
            U L=layout?Shape::gap.bits[l]:LL_bits[l],P=layout?matchBook.bits[m]:ML_bits[m];
            W value=x|(y<<L)|(z<<(L+P));
            if constexpr(side){
                if(tail.bytes+8<=extra)tail.push(value,L+P+d);
                else{
                    tail.value|=value<<tail.used;tail.used+=L+P+d;
                    while(tail.used>=8){
                        tail.dst[tail.bytes++]=B(tail.value);tail.value>>=8;tail.used-=8;
                    }
                }
            }
            else bits.push(value,L+P+(prediction || cut>1?pad:d));
            U A=s.a,B0=s.b,C=s.c;
            U u=ll.push(s.a,l),v=ml[mgroup(l)].push(s.b,m),w=off[dgroup(l,m)].push(s.c,d);
            bits.push(s.delayed|((B0&((1u<<v)-1))<<s.len)|(C<<(s.len+v)),s.len+v+w);
            s.delayed=A&((1u<<u)-1);s.len=u;
        }
        if constexpr(split){
            bits.push(lane[part].delayed,lane[part].len);
            if(part+1<lanes){
                U size=bits.finish();
                wide::store24(dst+2+3*lanes+3*part,size);
                bits=Stack{bits.dst+size};extra+=size;
            }
        }
        }
#ifdef CMD_METER
        CMD_MARK(2);
#endif
#ifdef ROUTE_METER
        auto elapsed=routeMeter::now()-t1;
        routeMeter::cells[3]+=elapsed;
#ifdef SCOUT_COUNT
        if(n<=32)routeMeter::cells[11]+=elapsed;
#endif
        routeMeter::cells[8]+=n;
#endif
        // No speculative stores beyond the reserved bypass region.
        if constexpr(side){
            if(tail.finish()!=extra)return ~0u;
        }
        for(U j=lanes;j-->0;){
            auto s=lane[j];
            dst[2+3*j]=B(s.a);dst[3+3*j]=B(s.b);dst[4+3*j]=B(s.c);
            if constexpr(!split)bits.push(s.delayed,s.len);
        }
#ifdef CMD_LADDER_FAST
        // At most seven bits are pending. A 56-bit chunk always fits.
        // Fully initialize the last unaligned load, even if the final
        // count advanced the header cursor by more than one byte.
        static_assert(CMD_LADDER==11 && layout==10 && cut==3);
        static_assert((33+2*42+4*27)*17/8+8<=sizeof(buf));
        std::memcpy(buf+header.bytes,&header.value,sizeof(header.value));
        U at=0;
        for(;at+7<=header.bytes;at+=7){
            W v;std::memcpy(&v,buf+at,8);
            bits.push(v,56);
        }
        W v;std::memcpy(&v,buf+at,8);
        bits.push(v,8*(header.bytes-at)+header.used);
#else
        for(U j=0;j<header.bytes;++j)bits.push(buf[j],8);
        bits.push(header.value,header.used);
#endif
        auto total=headerBytes+extra+bits.finish();
#ifdef CMD_METER
        CMD_MARK(3);
#endif
        return total;
    }
    template<U policy=0,class Emit>U read(const B* src,U bytes,Emit&& emit){
        static_assert(!split);
        if(bytes<2 || bytes>maxWire)return ~0u;
        U n=src[0]+256*src[1];
        if(!n)return bytes==2?0:~0u;
        if(n>maxCmd || bytes<=headerBytes || !src[bytes-1])return ~0u;
        U extra=0;
        Source tail{};
        if constexpr(side){
            extra=wide::load24(src+2+3*lanes);
            if(!extra || extra>=bytes-headerBytes || !src[headerBytes+extra-1])return ~0u;
            tail={src+headerBytes,U((extra-1)*8+std::bit_width(src[headerBytes+extra-1])-1)};
        }else{
            for(U j=2+3*lanes;j<headerBytes;++j)if(src[j])return ~0u;
        }
        Source bits{src+headerBytes+extra,U((bytes-headerBytes-extra-1)*8+std::bit_width(src[bytes-1])-1)};
        for(U i=dc;i-->0;)if(!off[i].template load<23>(bits))return ~0u;
        for(U i=mc;i-->0;)if(!ml[i].template load<53>(bits))return ~0u;
        if(!ll.load<36>(bits))return ~0u;
        Reader lane[lanes]{};
        for(U j=0;j<lanes;++j){
            auto& s=lane[j];s.a=src[2+j*3];s.b=src[3+j*3];s.c=src[4+j*3];
            if(j<n){
                s.gap=ll.dec.slot[s.a];
                s.a=s.gap.base+bits.pop(s.gap.bits);
            }
        }
        History hist;
        auto step=[&](U j,Reader& s,bool last)
#if defined(CMD_INLINE) && defined(__clang__)
            __attribute__((always_inline))
#endif
        {
            auto x=s.gap;
            auto y=ml[mgroup(x.symbol)].dec.slot[s.b],z=off[dgroup(x.symbol,0)].dec.slot[s.c];
            if(last && s.a)return false;
            auto next=last?Item{}:ll.dec.slot[s.a];
            s.gap=next;
            U u=next.bits,v=y.bits,w=z.bits,k=u+v+w;
            U L=LL_bits[x.symbol],P=ML_bits[y.symbol],d=z.symbol,sum=L+P+d;
            W value;U val;
            if constexpr(side){
                if(k>bits.bits || sum>tail.bits)return false;
                val=U(bits.top()>>1>>(63-k));bits.bits-=k;
                value=tail.top()>>1>>(63-sum);tail.bits-=sum;
            }else{
                U total=sum+k;
                if(total>bits.bits)return false;
                W window=bits.top();
                val=U(window>>1>>(63-k));
                if(total<=56)value=(window<<k)>>1>>(63-sum);
                else{
                    auto rest=bits;rest.bits-=k;
                    value=rest.top()>>1>>(63-sum);
                }
                bits.bits-=total;
            }
            s.a=next.base+(val&((1u<<u)-1));
            s.b=y.base+((val>>u)&((1u<<v)-1));
            s.c=z.base+(val>>(u+v));
            U l=llBase[x.symbol]+(U(value)&((1u<<L)-1));
            U m=mlBase[y.symbol]+(U(value>>L)&((1u<<P)-1));
            U r=(1u<<d)+U(value>>(L+P)),dist=hist.resolve(r);
            if constexpr(policy&1){
                hist.c=r>2?hist.b:hist.c;hist.b=r>1?hist.a:hist.b;hist.a=dist;
            }else advance(hist,dist);
            emit(j,l,m,dist);return true;
        };
        U j=0;
        for(;j+2*lanes<=n;j+=lanes){
            #pragma unroll
            for(U k=0;k<lanes;++k)if(!step(j+k,lane[k],false))return ~0u;
        }
        for(;j<n;++j)if(!step(j,lane[j%lanes],j+lanes>=n))return ~0u;
        for(auto& s:lane)if(s.a|s.b|s.c)return ~0u;
        return (tail.bits|bits.bits)?~0u:n;
    }
};
}
