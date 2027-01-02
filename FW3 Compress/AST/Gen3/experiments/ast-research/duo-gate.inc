// Scratch-only method 214. Train once, before the first token block.
// Keep the book in a trailer so the consumer never needs the source.
#ifdef WIDE_LEAN
#include "yield-lean.inc"
#else
#include <algorithm>
#include <array>
#include <bit>
#ifdef WIDE_HYBRID
#include "wide-hybrid.h"
extern "C" {
__declspec(thread) unsigned wideChoice;
FWEXPORT void setWideChoice(unsigned k){wideChoice=k;}
}
#endif
#ifdef DUO_CLOCK
#include <chrono>
namespace meter {
using Word=uint64_t;
static thread_local Word stats[16];
static inline Word now(){return std::chrono::duration_cast<std::chrono::nanoseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count();}
struct Scope{
    unsigned slot;
    Word start=now();
    ~Scope(){stats[slot]+=now()-start;}
};
extern "C" FWEXPORT void takeDuo(Word* dest){
    std::memcpy(dest,stats,sizeof stats);std::memset(stats,0,sizeof stats);
}
}
#endif
extern "C" {
__declspec(thread) unsigned duoMode;
}
static thread_local unsigned selected;
extern "C" FWEXPORT void setDuo(unsigned m){selected=m;}
namespace duo {
constexpr size_t k=64,bytes=1+3*k;
struct Book {
    Byte header[bytes],token[65536],single[256],special[256];
    unsigned atom[256],hist[65536];
    bool ready;
#ifdef WIDE_LAZY
    const Byte* source=nullptr;
    size_t length=0;
    void ensure(){
        if(!ready)train(source,length,true);
    }
#endif
    void train(const Byte* input,size_t n,bool sample){
#ifdef DUO_CLOCK
        meter::Scope measured{0};
#endif
        unsigned count[256]{};
        std::memset(hist,0,sizeof hist);
        std::memset(token,0,sizeof token);
        size_t step=sample?std::max<size_t>(1024,n/128):1024,total=0;
        for(size_t i=0;i<n;i+=step){
            size_t stop=std::min(n,i+1024);
            total+=stop-i;
            for(size_t j=i;j<stop;++j){
                ++count[input[j]];
                if(j>i)++hist[input[j-1]+256*input[j]];
            }
        }
        std::array<unsigned,256> order;
        for(unsigned j=0;j<256;++j)order[j]=j;
#ifdef WIDE_LAZY
        // Direct pair symbols never displace any of the 256 singles.
        if(duoMode!=4)
#endif
        std::sort(order.begin(),order.end(),[&](unsigned a,unsigned b){return count[a]!=count[b]?count[a]<count[b]:a<b;});
        std::pair<unsigned,unsigned> winners[k]{};
        for(unsigned w=0;w<65536;++w){
            unsigned c=hist[w];if(c<2)continue;
            int bits=int(std::bit_width(uint64_t(c)*total))-int(std::bit_width(uint64_t(count[w&255])*count[w>>8]))-1;
            if(bits<=0)continue;
            auto score=unsigned(bits)*c;
            if(score<=winners[0].first)continue;
            std::pop_heap(winners,winners+k,std::greater<>{});
            winners[k-1]={score,w};std::push_heap(winners,winners+k,std::greater<>{});
        }
        header[0]=Byte(order[k]);
        for(unsigned j=0;j<256;++j){
            special[order[j]]=j<=k;
            single[order[j]]=j<=k?header[0]:Byte(order[j]);
        }
        for(unsigned j=0;j<k;++j){
            unsigned w=winners[j].second;
            header[1+3*j]=Byte(order[j]);header[2+3*j]=Byte(w);header[3+3*j]=Byte(w>>8);
            if(winners[j].first)token[w]=Byte(1+j);
        }
        ready=true;
    }
    bool open(Input h){
        for(unsigned j=0;j<256;++j)atom[j]=j;
        atom[h[0]]=0x20000;
        for(unsigned j=0;j<k;++j){
            auto id=h[1+3*j];if(atom[id]!=id)return false;
            atom[id]=0x10000+h[2+3*j]+256*h[3+3*j];
        }
        return true;
    }
};
static thread_local Book book;
struct Scope{
    explicit Scope(unsigned m){duoMode=m;book.ready=false;}
    ~Scope(){
#ifdef WIDE_LAZY
        book.source=nullptr;book.length=0;
#endif
        duoMode=0;
    }
};
}
extern "C" size_t duoPack(const Byte* v,size_t n,Byte* tokens,Byte* side,size_t* m){
    auto& b=duo::book;
    if(!b.ready)b.train(v,n,false);
    size_t i=0,t=0,s=0;
    while(i<n){
        auto x=v[i++];
        if(i<n){
            if(auto code=b.token[x+256*v[i]]){
                tokens[t++]=b.header[1+3*(code-1)];++i;continue;
            }
        }
        tokens[t++]=b.single[x];side[s]=x;s+=b.special[x];
    }
    *m=s;return t;
}
#ifdef DUO_KERNELS
#include "duo-kernels.hpp"
#endif
#ifdef DUO_MERGE
#include "duo-merge.hpp"
#endif
#ifdef DUO_WIDE
#include "duo-wide.hpp"
#ifdef WIDE_POLICY
#include "wide-policy.hpp"
#endif
#ifdef WIDE_HYBRID
static constexpr Byte wideTag=218;
#elif defined(WIDE_TABLES)
static constexpr Byte wideTag=217;
#else
static constexpr Byte wideTag=216;
#endif
static thread_local wide::Encoder wideWriter;
static thread_local wide::Decoder wideReader;
#ifdef WIDE_DEFER
#include "yield-compact.hpp"
#endif
extern "C" size_t wideWrite(Byte* out,size_t cap,const Byte* in,size_t n){
#ifdef WIDE_DEFER
    return pending::stage(out,cap,in,n);
#else
#ifdef WIDE_HYBRID
#ifdef WIDE_FIXED
    constexpr unsigned strategy=WIDE_FIXED>>2;
#else
    const unsigned strategy=wideChoice>>2;
#endif
    if(!duo::book.ready && strategy==1)duo::book.train(in,n,false);
#endif
#ifdef WIDE_LAZY
    duo::book.ensure();
#endif
#ifdef DUO_CLOCK
    meter::Scope measured{1};meter::stats[8]++;meter::stats[9]+=n;
#endif
#ifdef WIDE_IMPL
    return wideWriter.write<WIDE_IMPL>(out,cap,in,n,duo::book.token);
#else
    return wideWriter.write(out,cap,in,n,duo::book.token);
#endif
#endif
}
extern "C" size_t wideRead(Byte* out,size_t* count,const Byte* in,size_t n){
#ifdef DUO_CLOCK
    meter::Scope measured{2};meter::stats[10]++;
#endif
#ifdef WIDE_READ
    switch(duo::kernel){
#define WREAD(K,R,F) case K:return wideReader.read<R,F>(out,*count,in,n)
        WREAD(0,4,0);WREAD(1,4,1);WREAD(2,4,2);WREAD(3,4,3);
        WREAD(4,4,4);WREAD(5,5,1);WREAD(6,5,2);WREAD(7,5,3);
#undef WREAD
        default:return size_t(-1);
    }
#else
    switch(duo::kernel){
        case 1:return wideReader.read<1>(out,*count,in,n);
        case 2:return wideReader.read<2>(out,*count,in,n);
        case 3:return wideReader.read<3>(out,*count,in,n);
        case 5:return wideReader.read<5>(out,*count,in,n);
        default:return wideReader.read<4>(out,*count,in,n);
    }
#endif
}
#endif
extern "C" size_t duoExpand(Byte* out,const Byte* tokens,size_t n,const Byte* escapes,size_t m){
#ifdef DUO_KERNELS
    switch(duo::kernel){
#define EMIT(K,N,B) case K:return duo::emit<N,B>(out,tokens,n,escapes,m)
        EMIT(1,1,false);EMIT(2,2,false);EMIT(3,4,false);EMIT(4,8,false);
        EMIT(5,1,true);EMIT(6,4,true);EMIT(7,8,true);
#undef EMIT
    }
#endif
    auto atom=duo::book.atom;
    size_t i=0,s=0,o=0;
    for(;i+8<=n;i+=8){
        unsigned a[8],offset[8],counts=0;
        for(unsigned j=0;j<8;++j)a[j]=atom[tokens[i+j]];
        for(unsigned j=0;j<8;++j){
            offset[j]=counts;
            counts+=((a[j]>>16)&1)+((a[j]>>17)<<8);
        }
        for(unsigned j=0;j<8;++j){
            auto src=escapes[s+(offset[j]>>8)];
            auto x=uint16_t(a[j]==0x20000?src:a[j]);
            std::memcpy(out+o+j+Byte(offset[j]),&x,2);
        }
        o+=8+Byte(counts);s+=counts>>8;
        if(s>m)return size_t(-1);
    }
    for(;i<n;++i){
        auto a=atom[tokens[i]];auto word=uint16_t(a==0x20000?escapes[s]:a);
        std::memcpy(out+o,&word,2);o+=1+((a>>16)&1);s+=a>>17;
    }
    return s==m?o:size_t(-1);
}
FWEXPORT int64_t ac(char* in,size_t n,char* out,size_t cap,codec_options_t* opt){
    if(!selected || n<4096)return baseCompress(in,n,out,cap,opt);
#ifdef DUO_WIDE
    if((selected>2 && selected!=4) || n>limit || !in || !out)return 0;
#elif defined(DUO_MERGE)
    if(selected>3 || n>limit || !in || !out)return 0;
#else
    if(selected>2 || n>limit || !in || !out)return 0;
#endif
#ifdef WIDE_POLICY
    if(selected==4 && !wide::allowed(reinterpret_cast<const Byte*>(in),n))
        return baseCompress(in,n,out,cap,opt);
#endif
    duo::Scope scope(selected);
#ifdef WIDE_LAZY
    // Synchronous frame. Keep the original input live until the
    // first literal request. Flat frames do not consult the book.
    if(selected==4){
        duo::book.source=reinterpret_cast<const Byte*>(in);
        duo::book.length=n;
    }else
#endif
    if(selected>=2)duo::book.train(reinterpret_cast<const Byte*>(in),n,true);
    auto bytes=baseCompress(in,n,out,cap,opt);
    if(bytes<10)return 0;
    auto p=reinterpret_cast<Byte*>(out);
    auto at=p[0]==243?9+targets::mapBytes(466,n):9;
    if(at>=size_t(bytes))return 0;
    if(p[at]==139)return bytes;
#ifdef DUO_WIDE
    if(selected==4){
#ifdef WIDE_DEFER
#ifdef WIDE_FIXED
        constexpr unsigned config=WIDE_FIXED;
#else
        unsigned config=wideChoice;
#endif
        if(p[at]!=175 || config>7)return 0;
        size_t actual=pending::compact(p+at+1,bytes-at-1,config);
        if(!actual)return 0;
        bytes=at+1+actual;
#endif
#ifdef WIDE_HYBRID
        if(!duo::book.ready)return p[at]==175?bytes:0;
#endif
        if(p[at]!=175 || size_t(bytes)+128>cap)return 0;
#ifdef WIDE_LAZY
        // Maintain deterministic dictionaries on all-raw Zstd frames.
        duo::book.ensure();
#endif
        p[at]=wideTag;
        for(unsigned i=0;i<64;++i)std::memcpy(out+bytes+2*i,duo::book.header+2+3*i,2);
        return bytes+128;
    }
#endif
    if(p[at]!=175 || size_t(bytes)+duo::bytes>cap)return 0;
    if(!duo::book.ready)duo::book.train(nullptr,0,false);
    p[at]=selected==3?215:214;std::memcpy(out+bytes,duo::book.header,duo::bytes);
    return bytes+duo::bytes;
}
FWEXPORT int64_t ad(char* in,size_t n,char* out,size_t cap,codec_options_t* opt){
    if(n<=10 || cap>limit || !opt || !opt->work_mem || !in || !out)return 0;
    Input s{reinterpret_cast<Byte*>(in),n};
    auto mapped=(s[0]==243 || s[0]==130);
    auto at=mapped?9+targets::mapBytes(466,cap):9;
    if(at>=n)return 0;
#ifdef DUO_WIDE
    if(s[at]!=214 && s[at]!=wideTag)return baseRestore(in,n,out,cap,opt);
#elif defined(DUO_MERGE)
    if(s[at]!=214 && s[at]!=215)return baseRestore(in,n,out,cap,opt);
#else
    if(s[at]!=214)return baseRestore(in,n,out,cap,opt);
#endif
    if(!mapped && s[0]!=151)return 0;
    duo::Scope scope(s[at]==215?3:s[at]==214?1:4);
#ifdef DUO_WIDE
    if(s[at]==wideTag){
        if(n<=at+1+128)return 0;
        wideReader.open(s.data()+n-128);s=s.first(n-128);
    }else
#endif
    {
    if(n<=at+1+duo::bytes)return 0;
    if(!duo::book.open(s.last(duo::bytes)))return 0;
#ifdef DUO_KERNELS
    if(duo::kernel>=1 && duo::kernel<=4)duo::book.atom[s[n-duo::bytes]]=0x1000000;
#endif
    s=s.first(n-duo::bytes);
    }
    auto* c=reinterpret_cast<Context*>(opt->work_mem);
    Output dst{reinterpret_cast<Byte*>(out),cap};
    auto data=s.subspan(at+1);
    try{
        uint64_t digest;
        if(mapped){
            expect(checked(ZSTD_decompressDCtx(c->dec,out,cap,data.data(),data.size()))==cap);
            digest=targets::striped<true>(dst,dst,s.subspan(9,at-9),534);
        }else digest=mix::restoreFrame<131072>(c->dec,data,dst);
        for(unsigned i=0;i<8;++i)expect(Byte(digest>>(8*i))==s[i+1]);
        return cap;
    }catch(...){return 0;}
}
#endif
