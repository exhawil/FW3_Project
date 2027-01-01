#pragma once
// Research command codec, private wire. Three states share one stack.
// The next table can change on each transition, the state range cannot.
#include "cmd-core.hpp"
#include "fold-fit.hpp"
#ifdef CHANNEL_VEC
#include "channel-vec.hpp"
#endif
#ifdef CMD_ORDER
#include "pulse-order.hpp"
#endif
namespace streamlab {
#ifdef CMD_COST
struct Meter{double ideal=0,scaled=0;size_t head=0,tail=0;};
static Meter meter;
#endif
constexpr U maxCmd=131072/3,maxWire=maxCmd*12+2048;
struct Stack{
    B* dst;U bytes=0,used=0;
    W value=0;
    void push(W x,U n){
        value|=(x&((W(1)<<n)-1))<<used;
        used+=n;
        std::memcpy(dst+bytes,&value,8);bytes+=used/8;
        value>>=used&~7u;used&=7;
    }
    U finish(){dst[bytes]=B(value|(1u<<used));return bytes+1;}
};
struct Source{
    const B* data;U bits;
    W top()const{
        // All coded stacks have an eight-byte prefix available.
        W word;std::memcpy(&word,data+(bits>>3)-7,8);
        return word<<(8-(bits&7));
    }
    U pop(U n){
        if(n>bits)throw std::runtime_error("short stack");
        U x=U(top()>>1>>(63-n));bits-=n;return x;
    }
    U frequency(){
        U k=std::countl_zero(top());
        if(k>10)throw std::runtime_error("frequency");
        return pop(2*k+1)-1;
    }
};
#ifdef CMD_RATE
struct Rate{uint16_t delta;int16_t start;};
#else
struct Rate{U cut,shift;int start;};
#endif
struct Item{uint16_t base;B symbol,bits;};
template<U log,U layout>struct State{
    static_assert(log>=7 && log<=10);
    static constexpr U M=1u<<log;
    static constexpr U step=layout==2?(U(0.61803398875*M)|1):layout==3?1:M/2+M/8+3;
    static constexpr U position(U head){
        if constexpr(layout==4){
            U v=0;
            for(U i=0;i<log;++i){v=2*v+(head&1);head>>=1;}
            return v;
        }
        return (head*step)&(M-1);
    }
    U count[53];
    struct Write{Rate rate[53];uint16_t index[M];};
    struct Read{Item slot[M];};
    union {Write enc;Read dec;};
    template<U K,U fit=0,bool flat=false>void setup(Stack& dst,Rate* rates=nullptr,uint16_t* states=nullptr,U bias=0){
        static_assert(!fit || log==8);
        U total=0,top=0;
        for(U i=0;i<K;++i){
            total+=count[i];if(count[i]>count[top])top=i;
        }
        if(!total){count[0]=1;total=1;}
        [[maybe_unused]] U raw[K];
#ifdef CMD_COST
        std::copy_n(count,K,raw);
#else
        if constexpr(fit)std::copy_n(count,K,raw);
#endif
#ifdef CHANNEL_VEC
        static_assert(!fit && log==8 && K<=53);
        U sum=channel::normalize<K>(count,total);
#else
        U sum=0;
        for(U i=0;i<K;++i)if(count[i]){
            U f=std::max(1u,(count[i]*M+(fit==3?0:total/2))/total);
            count[i]=f;sum+=f;
        }
#endif
#ifdef CMD_PEAK
        static_assert(log==8);
        bool adjusted=sum>M;
#endif
        if constexpr(fit)folded::redistribute<fit>(raw,count,sum);
        else{
        if(sum<M)count[top]+=M-sum;
        while(sum>M){
            U take=std::min(sum-M,count[top]-1);
            count[top]-=take;sum-=take;
            if(sum>M)for(U i=0;i<K;++i)if(count[i]>count[top])top=i;
        }
        }
#ifdef CMD_PEAK
        static_assert(!fit);
        // Only an overshoot can change which symbol has first
        // maximum frequency. Reuse the maximum found during counting.
        if(adjusted){
            top=0;for(U i=1;i<K;++i)if(count[i]>count[top])top=i;
        }
#endif
        U head=0,at[K];B labels[M];
#ifdef CMD_ORDER
        constexpr bool mapOrder=log==8 && layout==4;
#else
        constexpr bool mapOrder=false;
#endif
        for(U i=0;i<K;++i){
#ifdef CMD_COST
            if(raw[i]){
                meter.ideal+=raw[i]*std::log2(double(total)/raw[i]);
                meter.scaled+=raw[i]*std::log2(double(M)/count[i]);
            }
#endif
            U f=count[i];
#ifdef CMD_LADDER
            static_assert(log==8 && CMD_LADDER==11);
            // Last frequency on the wire is the residual of 256.
            // Higher symbols have already been read by the decoder.
            if(i){
                U k=i+1<K?std::bit_width(count[i+1]+1)-1:0;
                U x=f+(1u<<k);
                dst.push(x,2*std::bit_width(x)-1-k);
            }
#else
            U x=f+1;
#ifdef CMD_PEAK
            if(i!=top)
#endif
                dst.push(x,2*std::bit_width(x)-1);
#endif
            if(!f)continue;
            U shift=log-std::bit_width(f-1);
#ifdef CMD_RATE
            // z in [M,2M). Adding 2M-cut carries exactly when z>=cut.
            Rate value{uint16_t(((shift+1)<<(log+1))-(2*f<<shift)),int16_t(int(head)-int(f)+int(bias))};
            if constexpr(flat)rates[i]=value;
            else enc.rate[i]=value;
#else
            static_assert(!flat);
            enc.rate[i]={2*f<<shift,shift,int(head)-int(f)};
#endif
#ifdef CMD_ORDER
            if constexpr(mapOrder){
                order::enumerate<CMD_ORDER>(head,f,[&](U rank,U pos){
                    enc.index[head+rank]=uint16_t(M+pos);
                });
                head+=f;continue;
            }
#endif
            at[i]=head;
            for(U j=0;j<f;++j,++head){
                if constexpr(layout)labels[position(head)]=B(i);
                else enc.index[head]=uint16_t(M+position(head));
            }
        }
        if constexpr(flat){
            static_assert(layout && !mapOrder && M==256);
            for(U j=0;j<M;++j)states[at[labels[j]]++]=uint16_t(M+j);
        }else if constexpr(layout && !mapOrder)for(U j=0;j<M;++j)enc.index[at[labels[j]]++]=uint16_t(M+j);
#ifdef CMD_PEAK
        dst.push(top,std::bit_width(K-1));
#endif
    }
    template<U K,class Save>static bool unpack(Source& src,Save&& save){
        U f[K],sum=0;
#ifdef CMD_LADDER
        static_assert(log==8 && CMD_LADDER==11);
        for(U i=K;i-->1;){
            U order=i+1<K?std::bit_width(f[i+1]+1)-1:0;
            U zeros=std::countl_zero(src.top());
            if(zeros>8)return false;
            f[i]=src.pop(2*zeros+1+order)-(1u<<order);
            sum+=f[i];if(sum>M)return false;
        }
        f[0]=M-sum;
#elif defined(CMD_PEAK)
        U top=src.pop(std::bit_width(K-1));if(top>=K)return false;
        for(U i=K;i-->0;)if(i!=top){f[i]=src.frequency();sum+=f[i];}
        if(sum>=M)return false;
        f[top]=M-sum;
#else
        for(U i=K;i-->0;){f[i]=src.frequency();sum+=f[i];}
        if(sum!=M)return false;
#endif
        U head=0;
        auto set=[&](U i,U j,U slot){
            U n=log+1-std::bit_width(j);
            save(slot,(j<<n)-M,i,n);
        };
        if constexpr(layout){
            B labels[M];
            for(U i=0;i<K;++i)for(U j=0;j<f[i];++j)labels[position(head++)]=B(i);
            for(U j=0;j<M;++j){U i=labels[j];set(i,f[i]++,j);}
        }else{
            for(U i=0;i<K;++i)for(U j=f[i];j<2*f[i];++j)set(i,j,position(head++));
        }
        return true;
    }
    template<U K>bool load(Source& src){
        return unpack<K>(src,[this](U slot,U base,U i,U n){
            dec.slot[slot]={uint16_t(base),B(i),B(n)};
        });
    }
    U push(U& z,U i)const{
#ifdef CMD_RATE
        auto r=enc.rate[i];U n=(z+r.delta)>>(log+1);
#else
        auto r=enc.rate[i];U n=r.shift+(z>=r.cut);
#endif
        z=enc.index[int(z>>n)+r.start];return n;
    }
};
constexpr auto bases(auto& bits,U first){
    std::array<U,std::extent_v<std::remove_reference_t<decltype(bits)>>> a{};
    for(size_t j=0;j<a.size();++j){a[j]=first;first+=1u<<bits[j];}
    return a;
}
inline const auto llBase=bases(LL_bits,0);
inline const auto mlBase=bases(ML_bits,3);
struct Entry{U tail;B l,m,d,pad;};
template<U config,U log=9,U layout=0,bool ahead=false>struct Codec{
    using T=State<log,layout>;
    static constexpr U M=T::M;
    static constexpr U mc=(config&1)?2:1,dc=(config&4)?4:(config&2)?2:1;
#ifdef CMD_CHANNEL
    T ll,ml[4],off[dc];
#elif defined(CMD_JOINT)
    T ll,ml[mc+1],off[dc+1];
#else
    T ll,ml[mc],off[dc];
#endif
    static void advance(History& h,U d){
        if constexpr(config&16){
            if(h.a==d)return;
            if(h.b==d){h.b=h.a;h.a=d;return;}
        }
        h.insert(d);
    }
    static U mgroup(U l){return mc>1?U(l!=0):0;}
    static U dgroup(U l,U m){
        if constexpr(dc==4){
            if constexpr(config&8)return std::min(3u,l);
            return U(l!=0)+2*U(m>=4);
        }
        if constexpr(dc==2)return U(l!=0);
        return 0;
    }
    U encode(B* dst,Entry* tmp,const Cmd* cmd,U n){
        if(!n){
#ifdef CMD_COST
            meter.head+=16;
#endif
            dst[0]=0;dst[1]=0;return 2;
        }
        for(auto& t:ml)std::fill_n(t.count,53,0);
        for(auto& t:off)std::fill_n(t.count,23,0);
        std::fill_n(ll.count,36,0);
        History hist;
        for(U j=0;j<n;++j){
            auto& c=cmd[j];
            U l=ZSTD_LLcode(c.literal),m=ZSTD_MLcode(c.match-3);
            U r=hist.rank(c.distance),d=std::bit_width(r)-1;
            advance(hist,c.distance);
            ++ll.count[l];++ml[mgroup(l)].count[m];++off[dgroup(l,m)].count[d];
            tmp[j]={r,B(l),B(m),B(d),0};
        }
        // Leave eight readable bytes before stack, including three
        // 16-bit initial states. The decoder needs no external tables.
        Stack bits{dst+8};
        U a=M,b=M,c=M,next=0,nb=0;
        // Save frequency stacks after the command stack so a decoder
        // can build models before taking command bits.
        B buf[2048];Stack header{buf};
        ll.template setup<36>(header);
        for(auto& t:ml)t.template setup<53>(header);
        for(auto& t:off)t.template setup<23>(header);
        for(U j=n;j-->0;){
            auto [r,l,m,d,pad]=tmp[j];
            W x=cmd[j].literal-llBase[l],y=cmd[j].match-mlBase[m],z=r-(1u<<d);
            U L=LL_bits[l],P=ML_bits[m];
#ifdef CMD_COST
            meter.tail+=L+P+d;
#endif
            bits.push(x|(y<<L)|(z<<(L+P)),L+P+d);
            U A=a,B0=b,C=c;
            U u=ll.push(a,l),v=ml[mgroup(l)].push(b,m),w=off[dgroup(l,m)].push(c,d);
            if constexpr(ahead){
                std::swap(A,next);std::swap(u,nb);
            }
            bits.push((A&((1u<<u)-1))|((B0&((1u<<v)-1))<<u)|(C<<(u+v)),u+v+w);
        }
        if constexpr(ahead)bits.push(next,nb);
#ifdef CMD_COST
        meter.head+=64+8*header.bytes+header.used;
#endif
        for(U j=0;j<header.bytes;++j)bits.push(buf[j],8);
        bits.push(header.value,header.used);
        uint16_t init[]={uint16_t(n),uint16_t(a-M),uint16_t(b-M),uint16_t(c-M)};
        std::memcpy(dst,init,8);
        return 8+bits.finish();
    }
    template<bool fast=false,class Emit>U expand(const B* src,U bytes,Emit&& emit){
        if(bytes<2 || bytes>maxWire)return ~0u;
        U n=src[0]+256*src[1];
        if(!n)return bytes==2?0:~0u;
        if(n>maxCmd || bytes<9 || !src[bytes-1])return ~0u;
        uint16_t init[4];std::memcpy(init,src,8);
        U a=init[1],b=init[2],c=init[3];
        if(a>=M || b>=M || c>=M)return ~0u;
        Source s{src+8,U((bytes-9)*8+std::bit_width(src[bytes-1])-1)};
        for(U i=dc;i-->0;)if(!off[i].template load<23>(s))return ~0u;
        for(U i=mc;i-->0;)if(!ml[i].template load<53>(s))return ~0u;
        if(!ll.template load<36>(s))return ~0u;
        History hist;
        Item pending{};
        if constexpr(ahead){
            pending=ll.dec.slot[a];
            a=pending.base+s.pop(pending.bits);
        }
        for(U j=0;j<n;++j){
            Item current=ll.dec.slot[a],x=ahead?pending:current;
            Item y=ml[mgroup(x.symbol)].dec.slot[b],z=off[dgroup(x.symbol,y.symbol)].dec.slot[c];
            if constexpr(ahead){
                if(j+1==n){
                    if(a)return ~0u;
                    current={};
                }
                pending=current;
            }
            U u=current.bits,v=y.bits,w=z.bits;
            U L=LL_bits[x.symbol],P=ML_bits[y.symbol],d=z.symbol;
            U sum=L+P+d;
            U val;W tail;
            if constexpr(fast){
                U k=u+v+w,total=k+sum;
                if(total>s.bits)return ~0u;
                W window=s.top();
                val=U((window>>1)>>(63-k));
                if(total<=56){
                    tail=((window<<k)>>1)>>(63-sum);
                }else{
                    Source next=s;next.bits-=k;tail=next.top()>>1>>(63-sum);
                }
                s.bits-=total;
            }else{
                val=s.pop(u+v+w);
                if(sum>s.bits)return ~0u;
                tail=s.top()>>1>>(63-sum);s.bits-=sum;
            }
            a=current.base+(val&((1u<<u)-1));
            b=y.base+((val>>u)&((1u<<v)-1));
            c=z.base+(val>>(u+v));
            U l=llBase[x.symbol]+(U(tail)&((1u<<L)-1));
            U m=mlBase[y.symbol]+(U(tail>>L)&((1u<<P)-1));
            U r=(1u<<d)+U(tail>>(L+P)),dist=hist.resolve(r);advance(hist,dist);
            emit(j,l,m,dist);
        }
        return (a|b|c|s.bits)?~0u:n;
    }
    U decode(Cmd* out,const B* src,U bytes){
        return expand(src,bytes,[&](U j,U l,U m,U dist){
            out[j].literal=l;out[j].match=m;out[j].distance=dist;
        });
    }
};
}
