#pragma once
// Private 320-symbol prefix code for a packed literal stream. No OS APIs.
// Each coded symbol emits either one byte or a complete dictionary pair.
// Widths are explicit, ties at equal width follow ascending symbol number.
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <cstddef>
#ifdef WIDE_HYBRID
#include "wide-hybrid.h"
#endif
#ifdef WIDE_SCAN
#include <immintrin.h>
#endif
namespace wide {
using B=uint8_t;
using U=uint32_t;
using W=uint64_t;
static_assert(std::endian::native==std::endian::little);
constexpr U width=11,alpha=320,limit=131072,slots=1<<width;
// Valid decoded bytes and 64 bytes for short stores and copy padding.
constexpr U phraseSpace=limit+64;
constexpr U header=6+alpha/2+8;
constexpr size_t fail=size_t(-1);
static inline void store24(B* p,U x){p[0]=B(x);p[1]=B(x>>8);p[2]=B(x>>16);}
static inline U load24(const B* p){return p[0]+(U(p[1])<<8)+(U(p[2])<<16);}
static inline void writeSize(B* p,U n,bool raw){
#ifdef WIDE_HYBRID
    store24(p,WIDE_MARK|(n<<4)|(raw?WIDE_RAW:0));
#else
    store24(p,n|(raw?0x800000:0));
#endif
}
struct Code {U bits,len;};
#ifdef LITERAL_PLAN
#include "literal-plan.inc"
#ifdef PLAN_RACE
#include "plan-race.inc"
#endif
#endif
#include "stride-tree.hpp"
#ifdef WIDE_TABLES
#include "wide-tables.hpp"
#endif
#ifdef WIDE_SCAN
#include "wide-scan.hpp"
#endif
struct Encoder{
    uint16_t symbols[limit];
    alignas(64) B lanes[4][limit/4*width/8+16];
    // Two sorted queues give the unbounded tree. Clip deep leaves,
    // then split one shorter leaf and retire one maximum-length leaf
    // per excess table cell. The alphabet size and final Kraft sum
    // are invariant under reassignment to ascending frequencies.
    template<U variant,U tree=0>
    static bool build(const U* freq,Code* code){
        U keys[alpha],n=0;
        if constexpr(variant&2){
            U starts[257]{};
            for(U i=0;i<alpha;++i)if(freq[i])++starts[std::min(256u,freq[i])];
            for(auto& c:starts){U v=c;c=n;n+=v;}
            U tail=starts[256];
            for(U i=0;i<alpha;++i)if(freq[i])keys[starts[std::min(256u,freq[i])]++]=(freq[i]<<9)|i;
            std::sort(keys+tail,keys+n);
        }else{
            for(U i=0;i<alpha;++i)if(freq[i])keys[n++]=(freq[i]<<9)|i;
            std::sort(keys,keys+n);
        }
        if(n<2)return false;
        U count[width+1]{},total=0;
        if constexpr(tree){
            if(!levels<tree>(keys,n,count,total))return false;
        }else{
        U mass[alpha*2],parent[alpha*2],head=0,mid=n;
        for(U i=0;i<n;++i)mass[i]=keys[i]>>9;
        for(U i=n;i<2*n-1;++i){
            auto pull=[&](){
                U j=(head<n && (mid>=i || mass[head]<=mass[mid]))?head++:mid++;
                parent[j]=i;return mass[j];
            };
            U a=pull();mass[i]=a+pull();
        }
        parent[2*n-2]=0;
        for(U j=2*n-2;j-->0;){
            U depth=1+parent[parent[j]];parent[j]=depth;
            if(j<n){
                U b=std::min(width,depth);++count[b];total+=slots>>b;
            }
        }
        }
        while(total>slots){
            U b=width-1;
            while(b && !count[b])--b;
            if(!b || !count[width])return false;
            --count[b];count[b+1]+=2;--count[width];--total;
        }
        if(total!=slots)return false;
        U start[width+1]{};
        for(U b=2;b<=width;++b)start[b]=(start[b-1]+count[b-1])<<1;
        U at=0;
        for(U b=width;b;--b)for(U j=0;j<count[b];++j)code[keys[at++]&511].len=b;
        for(U i=0;i<alpha;++i)if(U b=code[i].len)code[i].bits=start[b]++;
        return at==n;
    }
    template<U variant=0,bool quarters=false,U group=4,U tree=0,bool directWrite=false,class Tokenizer=std::nullptr_t>
    size_t write(B* dst,size_t cap,const B* v,size_t n,const B* lookup,Tokenizer tokenize=nullptr
#ifdef LITERAL_PLAN
                 ,Plan plan={}
#endif
                 ){
#ifdef LITERAL_PLAN
        U prefix=0;
#endif
        if(n>limit || cap<3)return fail;
        auto raw=[&]()->size_t{
            if(cap<n+3)return fail;
            writeSize(dst,U(n),true);
#ifdef WIDE_DEFER
            if(n)std::memmove(dst+3,v,n);
#else
            if(n)std::memcpy(dst+3,v,n);
#endif
            return n+3;
        };
        if(n<header+2)return raw();
#ifdef DUO_CLOCK
        auto beforeScan=meter::now();
#endif
        U freq[alpha+1]{},t=0;
        U boundary[5]{};
        size_t cursor=0;
        if constexpr(!std::is_same_v<Tokenizer,std::nullptr_t>){
            static_assert(!quarters && variant<16);
            t=tokenize(v,U(n),symbols,freq);
            cursor=n;
        }
#ifdef WIDE_SCAN
        if constexpr(quarters){
            // Four contiguous output ranges. Do not form a pair across
            // a range boundary. No output offsets need to be stored.
            for(U a=0;a<4;++a){
                U first=a*U(n)/4,last=(a+1)*U(n)/4;
                t+=scan::group<1>(v+first,last-first,lookup,symbols+t,freq);
                boundary[a+1]=t;
            }
            cursor=n;
        }else
#else
        static_assert(!quarters);
#endif
#ifdef WIDE_SCAN
        if constexpr(variant>=16){
            constexpr U algorithm=variant>>4;
            if constexpr(algorithm<=2)t=scan::group<algorithm>(v,U(n),lookup,symbols,freq);
            else if constexpr(algorithm==3)t=scan::stripe<2,false>(v,U(n),lookup,symbols,freq);
            else if constexpr(algorithm==4)t=scan::stripe<3,false>(v,U(n),lookup,symbols,freq);
            else if constexpr(algorithm==5)t=scan::stripe<4,false>(v,U(n),lookup,symbols,freq);
            else if constexpr(algorithm==6)t=scan::stripe<4,true>(v,U(n),lookup,symbols,freq);
            else if constexpr(algorithm==7)t=scan::stripe<6,false>(v,U(n),lookup,symbols,freq);
            else static_assert(algorithm<=7);
            cursor=n;
        }
#endif
        if constexpr(variant&4){
            // Independent lookups even when a preceding pair overlaps.
            // The skipped symbol writes a scratch counter and its output
            // position is overwritten by the next committed symbol.
            for(;cursor+8<n;){
                U keys[8];
                for(U j=0;j<8;++j)keys[j]=lookup[v[cursor+j]+256*v[cursor+j+1]];
                U consumed=0;
                for(U j=0;j<8;++j){
                    U a=keys[j];
                    U sym=a?255+a:v[cursor+j];
                    ++freq[consumed?alpha:sym];
                    symbols[t]=uint16_t(sym);t+=1-consumed;
                    consumed=(1-consumed)&U(a!=0);
                }
                cursor+=8+consumed;
            }
        }
        for(size_t j=cursor;j<n;){
            U sym=v[j++];
            if(j<n){
                U pair=lookup[sym+256*v[j]];
                if constexpr(variant&8){
                    // Keep the common next position independent of the
                    // dictionary load. A hit must consume exactly two.
                    if(pair)[[unlikely]]{
                        sym=255+pair;++j;
#if defined(__clang__) || defined(__GNUC__)
                        __asm__ volatile("" : "+r"(sym));
#endif
                    }
                }else if(pair){sym=255+pair;++j;}
            }
            symbols[t++]=uint16_t(sym);++freq[sym];
        }
#ifdef DUO_CLOCK
        auto beforeTree=meter::now();
        meter::stats[3]+=beforeTree-beforeScan;meter::stats[11]+=t;
#endif
        Code code[alpha]{};
        if(!build<variant,tree>(freq,code))return raw();
#ifdef DUO_CLOCK
        auto beforeBits=meter::now();meter::stats[4]+=beforeBits-beforeTree;
#endif
        U head=header;
#ifdef WIDE_TABLES
        B packedLengths[alpha/2+8],lengths[alpha/2];
        for(U j=0;j<alpha;j+=2)lengths[j/2]=B(code[j].len|(code[j+1].len<<4));
        U selector=0;
        auto tableSize=widths::pack(packedLengths,lengths,selector);
        head=14+tableSize;
#endif
        bool direct=false;
        if constexpr(directWrite){
            // The sum of four floors lies between floor(total/8)-3
            // and floor(total/8). Each lane adds a stop byte.
            U total=0;
            for(U j=0;j<alpha;++j)total+=freq[j]*code[j].len;
            U base=head+total/8;
            if(base+1>=n+3)return raw();
#ifdef LITERAL_PLAN
            if(plan.mode){
#ifdef LITERAL_LAZY
                const auto gain=n+3-base;
                const auto policy=plan.mode>=8?5:plan.mode;
                if(((policy==5 || policy==6)?64:32)*(gain-1)<=n)return raw();
                if(policy>=4 && gain*((policy==5 || policy==7)?6:8)<=n){
#else
                if(plan.mode!=2 && 32*(n+3-base-1)<=n)return raw();
                if(plan.mode>=2){
#endif
                    static_assert(sizeof(lanes)>=limit+3);
#ifdef PLAN_RACE
                    race(plan,cap,v,U(n),symbols,t,code,head,total);
#endif
#ifdef PLAN_BASELINE
                    if(plan.mode==11)
                        prefix=plan.execute<0>(dst,cap,v,n,symbols,t,code,head,total,reinterpret_cast<B*>(&lanes));
                    else
#endif
                    prefix=plan.execute(dst,cap,v,n,symbols,t,code,head,total,reinterpret_cast<B*>(&lanes));
                    base=head+total/8;
                }
            }
#endif
            // Finish scanning before emitting anything. Reserve room
            // for a final eight-byte store even on in-place compaction.
            direct=base+4+7<=std::min(cap,n+3);
        }
        U length[4],sum=head;
        W alignedCode[alpha];
        if constexpr(group>=8){
            // Left-align bits, leave the count in the low six bits.
            // The two fields never meet for a group of <=5 symbols.
            for(U i=0;i<alpha;++i){
                auto c=code[i];
                alignedCode[i]=(W(c.bits)<<((-c.len)&63))|c.len;
            }
        }
        for(U a=0;a<4;++a){
            auto lane=direct?dst+sum:lanes[a];
            W bits=0;U avail=0,bytes=0;
            auto stream=symbols+(quarters?boundary[a]:a);
            constexpr U step=quarters?1:4;
            U j=quarters?boundary[a+1]-boundary[a]:(t+3-a)/4;
            if constexpr(group>=8){
                constexpr U count=group&1?5:4;
                static_assert(count*width<=58);
                while(j>=count){
                    auto y=stream+step*(j-count);
                    W a0=alignedCode[y[0]],a1=alignedCode[y[step]];
                    W a2=alignedCode[y[2*step]],a3=alignedCode[y[3*step]];
                    W a4=count==5?alignedCode[y[4*step]]:0;
                    W x=a0|(a1>>(a0&63));
                    W z=a2|(a3>>(a2&63));
                    W s01=a0+a1,s23=a2+a3;
                    W five=s01+s23+a4;
                    W word;
                    if constexpr(group==11){
                        W second=a3|(a4>>(a3&63));
                        word=x|((a2|(second>>(a2&63)))>>(s01&63));
                    }else{
                        word=x|(z>>(s01&63));
                        if constexpr(count==5)word|=a4>>((s01+s23)&63);
                    }
                    bits|=(word>>((-five)&63))<<avail;
                    avail+=U(five)&63;
                    std::memcpy(lane+bytes,&bits,8);
                    bytes+=avail/8;bits>>=avail&~7u;avail&=7;
                    j-=count;
                }
            }else if constexpr(group==5){
                // Five 11-bit words plus seven pending bits fit in 64.
                while(j>=5){
                    auto x=code[stream[step*(j-1)]],y=code[stream[step*(j-2)]];
                    auto z=code[stream[step*(j-3)]],w=code[stream[step*(j-4)]],q=code[stream[step*(j-5)]];
                    U left=x.bits|(y.bits<<x.len),right=w.bits|(q.bits<<w.len);
                    U shift=x.len+y.len;
                    bits|=(left|((z.bits|(W(right)<<z.len))<<shift))<<avail;
                    avail+=shift+z.len+w.len+q.len;
                    std::memcpy(lane+bytes,&bits,8);
                    bytes+=avail/8;bits>>=avail&~7u;avail&=7;
                    j-=5;
                }
            }else if constexpr(group==3){
                while(j>=3){
                    auto x=code[stream[step*(j-1)]],y=code[stream[step*(j-2)]],z=code[stream[step*(j-3)]];
                    U right=y.bits|(z.bits<<y.len);
                    bits|=(x.bits|(W(right)<<x.len))<<avail;
                    avail+=x.len+y.len+z.len;
                    std::memcpy(lane+bytes,&bits,8);
                    bytes+=avail/8;bits>>=avail&~7u;avail&=7;
                    j-=3;
                }
            }else if constexpr(variant&1){
                // Pack two independent pairs of codes into the same
                // accumulator. At most 7+4*11 bits are live.
                while(j>=4){
                    auto x=code[stream[step*(j-1)]],y=code[stream[step*(j-2)]];
                    auto z=code[stream[step*(j-3)]],w=code[stream[step*(j-4)]];
                    U left=x.bits|(y.bits<<x.len),right=z.bits|(w.bits<<z.len);
                    U shift=x.len+y.len;
                    bits|=(left|(W(right)<<shift))<<avail;
                    avail+=shift+z.len+w.len;
                    std::memcpy(lane+bytes,&bits,8);
                    bytes+=avail/8;bits>>=avail&~7u;avail&=7;
                    j-=4;
                }
            }
            while(j-->0){
                Code x=code[stream[j*step]];
                bits|=W(x.bits)<<avail;avail+=x.len;
                if(avail>=48){
                    std::memcpy(lane+bytes,&bits,8);
                    bytes+=6;avail-=48;bits>>=48;
                }
            }
            bits|=W(1)<<avail;
            std::memcpy(lane+bytes,&bits,8);
            length[a]=bytes+avail/8+1;sum+=length[a];
        }
#ifdef DUO_CLOCK
        meter::stats[5]+=meter::now()-beforeBits;
#endif
        if(sum>=n+3)return raw();
        if(sum>cap)return fail;
#ifdef WIDE_TABLES
        writeSize(dst,U(n),false);store24(dst+3,t|(selector<<22));
        std::memcpy(dst+6,packedLengths,tableSize);
#else
        writeSize(dst,U(n),false);store24(dst+3,t);
        for(U j=0;j<alpha;j+=2)dst[6+j/2]=B(code[j].len|(code[j+1].len<<4));
#endif
        U off=head;
        for(U a=0;a<4;++a){
            dst[head-8+2*a]=B(length[a]);dst[head-7+2*a]=B(length[a]>>8);
            if(!direct)std::memcpy(dst+off,lanes[a],length[a]);
            off+=length[a];
        }
#ifdef LITERAL_PLAN
        return off+prefix;
#else
        return off;
#endif
    }
};
struct Lane{
    const B* base;
    U bits;
    W load()const{
        // Header precedes the four streams. The final lookup may
        // overlap it, but can consume only remaining bits of its lane.
        W word;std::memcpy(&word,base+(bits>>3)-7,8);
        return word<<(8-(bits&7));
    }
};
struct Decoder{
    alignas(64) U table[slots];
    U atom[alpha];
    void open(const B* pairs){
        for(U i=0;i<256;++i)atom[i]=i;
        for(U i=0;i<64;++i)atom[256+i]=65536+pairs[2*i]+256*pairs[2*i+1];
    }
    template<U format,U packed=0>
    bool build(const B* headerBytes){
        U counts[16]{},offset[width+1],len[alpha];
        for(U i=0;i<alpha/2;++i){
            U b=headerBytes[i];
            ++counts[len[i*2]=b&15];++counts[len[i*2+1]=b>>4];
        }
        if(counts[12]|counts[13]|counts[14]|counts[15])return false;
        U sum=0;
        for(U i=1;i<=width;++i){offset[i]=sum;sum+=counts[i]<<(width-i);}
        if(sum!=slots)return false;
        for(U i=0;i<alpha;++i)if(U b=len[i]){
            U span=slots>>b;
            U x=atom[i]|(b<<24);
            if constexpr(format==5){
                if constexpr(packed==1)x=(atom[i]&0xffffffu)|((atom[i]>>24)<<30)|(b<<24);
                else if constexpr(packed==2)x=(atom[i]<<8)|((atom[i]>>24)<<6)|b;
                else x=atom[i]|(b<<28);
            }else if constexpr(format){
                U len=1+(atom[i]>>16);
                if constexpr(format==1)x=uint16_t(atom[i])|(len<<18)|(b<<24);
                else x=(U(uint16_t(atom[i]))<<8)|(len<<28)|b;
            }
            std::fill_n(table+offset[b],span,x);offset[b]+=span;
        }
        return true;
    }
    // Caller reserves 2*limit+1 bytes (phraseSpace for format 5).
    // All block outputs must
    // equal their declared length, all four bit counts must reach zero.
    template<U rounds,U format=0,U grouping=0,U packed=0,U cursor=0>
    size_t read(B* out,size_t& count,const B* src,size_t bytes){
        static_assert(!cursor || (format==5 && cursor<=2 && rounds*width<=56));
        static_assert(!packed || (format==5 && packed<=2 && rounds*width<64));
        static_assert(rounds>=1 && rounds<=5);
        if(bytes<3)return fail;
        U h=load24(src);
#ifdef WIDE_HYBRID
        if((h&WIDE_MARK)!=WIDE_MARK)return fail;
        h=((h&WIDE_LEN)>>4)|((h&WIDE_RAW)<<1);
#endif
        U n=h&0x7fffff;
        if(n>limit)return fail;
        if(h>>23){
            if(n>bytes-3)return fail;
#ifdef DUO_CLOCK
            meter::stats[15]+=n+3;
#endif
            std::memcpy(out,src+3,n);count=n;return n+3;
        }
        if(bytes<6)return fail;
#ifdef DUO_CLOCK
        auto before=meter::now();
#endif
        U t=load24(src+3),head=header;
        auto codeLengths=src+6;
#ifdef WIDE_TABLES
        B lengths[alpha/2];
        if(U selector=t>>22){
            U len=widths::unpack(lengths,src+6,bytes-6,selector);
            if(!len)return fail;
            t&=0x3fffff;head=14+len;codeLengths=lengths;
        }
#endif
        static_assert(format!=5 || !grouping);
        if(bytes<head || !t || t>n || (format==5?3:2)*t<n || !build<format,packed>(codeLengths))return fail;
        Lane lane[4];U off=head;
        for(U a=0;a<4;++a){
            auto z=src+head-8+2*a;U size=z[0]+256*z[1];
            if(!size || size>bytes-off || !src[off+size-1])return fail;
            lane[a]={src+off,U(8*(size-1)+std::bit_width(U(src[off+size-1]))-1)};
            off+=size;
        }
#ifdef DUO_CLOCK
        auto after=meter::now();meter::stats[6]+=after-before;meter::stats[12]+=t;
        meter::stats[13]+=n;meter::stats[14]+=off;
#endif
        U o=0,j=0;
        auto length=[](U x){return packed==1?(x>>24)&63:packed==2?x&63:format==5?x>>28:format>=2?U(B(x)):x>>24;};
        auto data=[](U x){return uint16_t(format>=2?x>>8:x);};
        // Four packed sums cannot carry across the unused bits
        // between data and length. Prefixes give four store positions
        // and the next base without serially advancing a pointer.
        auto advance=[](U x){
            if constexpr(packed==1)return x>>30;
            if constexpr(packed==2)return U(B(x))>>6;
            if constexpr(format==5)return (x>>24)&3;
            if constexpr(format==1)return (x>>18)&15;
            if constexpr(format>=2)return x>>28;
            return 1+((x>>16)&1);
        };
        if constexpr(grouping){
#include "quarter-read.inc"
        }else{
        for(;j+4*rounds<=t;j+=4*rounds){
            if constexpr(format==5){
                // Even a corrupt group can overrun by at most 60 + 1.
                static_assert(rounds*4*3+1<=phraseSpace-limit);
                if(o>=n)return fail;
            }
            if(std::min(std::min(lane[0].bits,lane[1].bits),std::min(lane[2].bits,lane[3].bits))<width*rounds)break;
            W w[4];U used[4]{};
            // The top 56 bits are available. An extra one below the
            // window records the total shift distance for this refill.
            for(U a=0;a<4;++a)w[a]=lane[a].load()|W(cursor!=0);
            for(U k=0;k<rounds;++k){
                U v[4];
                for(U a=0;a<4;++a){
                    U item=table[w[a]>>(64-width)];v[a]=item;
                    U b=length(item);w[a]<<=b;
                    if constexpr(!cursor)used[a]+=packed?(packed==1?item>>24:item):b;
                }
                if constexpr(cursor==2){
                    static_assert((rounds*4-2)*3+8<=phraseSpace-limit);
                    U a=advance(v[0]),b=advance(v[1]),c=advance(v[2]),d=advance(v[3]);
                    auto unpack=[](U x){return packed==2?x>>8:x&0xffffffu;};
                    W lo=W(unpack(v[0]))|(W(unpack(v[1]))<<(8*a));
                    W hi=W(unpack(v[2]))|(W(unpack(v[3]))<<(8*c));
                    std::memcpy(out+o,&lo,8);
                    std::memcpy(out+o+a+b,&hi,8);
                    o+=(a+b)+(c+d);
                }else if constexpr(packed){
                    // Six bits hold even four maximum-width codes. Adding
                    // descriptors gives all output offsets without a carry
                    // from the low bit count into the high byte count.
                    static_assert(4*width<64);
                    auto desc=[](U x){return packed==1?x>>24:U(B(x));};
                    U a=desc(v[0]),b=desc(v[1]),c=desc(v[2]),d=desc(v[3]);
                    if constexpr(packed==2)for(auto& x:v)x>>=8;
                    std::memcpy(out+o,v,4);
                    std::memcpy(out+o+(a>>6),v+1,4);
                    std::memcpy(out+o+((a+b)>>6),v+2,4);
                    std::memcpy(out+o+((a+b+c)>>6),v+3,4);
                    o+=((a+b)+(c+d))>>6;
                }else if constexpr(format==5){
                    U a=advance(v[0]),b=advance(v[1]),c=advance(v[2]),d=advance(v[3]);
                    std::memcpy(out+o,v,4);
                    std::memcpy(out+o+a,v+1,4);
                    std::memcpy(out+o+a+b,v+2,4);
                    std::memcpy(out+o+a+b+c,v+3,4);
                    o+=(a+b)+(c+d);
                }else if constexpr(format==0){
                    for(U a=0;a<4;++a){
                        auto val=data(v[a]);std::memcpy(out+o,&val,2);
                        o+=advance(v[a]);
                    }
                }else{
                    U ab=v[0]+v[1],cd=v[2]+v[3];
                    if constexpr(format>=3){
                        U x=U(data(v[0]))|(U(data(v[1]))<<(advance(v[0])*8));
                        U y=U(data(v[2]))|(U(data(v[3]))<<(advance(v[2])*8));
                        if constexpr(format==3){
                            std::memcpy(out+o,&x,4);
                            std::memcpy(out+o+advance(ab),&y,4);
                        }else{
                            W both=W(x)|(W(y)<<(advance(ab)*8));
                            std::memcpy(out+o,&both,8);
                        }
                    }else{
                        auto a=data(v[0]),b=data(v[1]),c=data(v[2]),d=data(v[3]);
                        std::memcpy(out+o,&a,2);
                        std::memcpy(out+o+advance(v[0]),&b,2);
                        std::memcpy(out+o+advance(ab),&c,2);
                        std::memcpy(out+o+advance(ab+v[2]),&d,2);
                    }
                    o+=advance(ab+cd);
                }
            }
            for(U a=0;a<4;++a)lane[a].bits-=cursor?U(std::countr_zero(w[a])):packed?used[a]&63:used[a];
        }
        for(;j<t;++j){
            auto& r=lane[j&3];U item=table[r.load()>>(64-width)];
            if(r.bits<length(item))return fail;
            r.bits-=length(item);
            if constexpr(format==5){
                if(o>=n)return fail;
                U val=packed==2?item>>8:item;
                std::memcpy(out+o,&val,4);o+=advance(item);
            }else{
                out[o++]=B(data(item));
                if(advance(item)==2)out[o++]=B(data(item)>>8);
            }
        }
        }
        for(auto r:lane)if(r.bits)return fail;
        if(o!=n)return fail;
#ifdef DUO_CLOCK
        meter::stats[7]+=meter::now()-after;
#endif
        count=o;return off;
    }
};
}
