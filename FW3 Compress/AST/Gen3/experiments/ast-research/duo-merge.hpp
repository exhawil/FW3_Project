// Internal reader for study format 215. Four Huffman streams contain
// alternating token positions instead of contiguous quarters. A group
// of four therefore has one output cursor and one escape cursor.
extern "C" size_t HUF_readStats(Byte*,size_t,unsigned*,unsigned*,unsigned*,const void*,size_t);
namespace duo {
static thread_local unsigned reader;
extern "C" FWEXPORT void setMerged(unsigned k){reader=k;kernel=4;}
extern "C" unsigned duoReader(){return reader;}
extern "C" void duoSplit(const Byte* src,size_t n,Byte* dst){
    size_t stride=(n+3)/4,rows=n-3*stride;
    size_t j=0;
    for(;j<rows;++j)for(unsigned a=0;a<4;++a)dst[stride*a+j]=src[j*4+a];
    for(;j<stride;++j)for(unsigned a=0;a<3;++a)dst[stride*a+j]=src[rows+3*j+a];
}
extern "C" size_t duoJoin(Byte* out,const Byte* src,size_t n,const Byte* escapes,size_t m){
    static thread_local Byte ordered[131072];
    size_t stride=(n+3)/4,rows=n-3*stride;
    size_t j=0;
    for(;j<rows;++j)for(unsigned a=0;a<4;++a)ordered[j*4+a]=src[stride*a+j];
    for(;j<stride;++j)for(unsigned a=0;a<3;++a)ordered[rows+3*j+a]=src[stride*a+j];
    return emit<8,false>(out,ordered,n,escapes,m);
}
namespace merge {
using U=unsigned;
constexpr U width=11;
struct Table{
    alignas(64) U values[1<<width];
    size_t init(const Byte* src,size_t n){
        Byte weight[256];U freq[32]{},start[32],symbols,log;
        size_t h=HUF_readStats(weight,256,freq,&symbols,&log,src,n);
        if(!h || h>n || !log || log>width || symbols>256)return 0;
        U slot=0;
        for(U i=1;i<=log;++i){
            start[i]=slot;
            slot+=freq[i]<<(width-log+i-1);
        }
        if(slot!=(1<<width))return 0;
        for(U i=0;i<symbols;++i){
            U w=weight[i];if(!w)continue;
            if(w>log)return 0;
            U count=1u<<(width-log+w-1);
            auto v=book.atom[i];
            // Bits 0..15 output word, bit 16 pair, bit 20 escape.
            U entry=(v==0x1000000?1u<<20:v)|((log+1-w)<<24);
            if(start[w]+count>slot)return 0;
            std::fill_n(values+start[w],count,entry);
            start[w]+=count;
        }
        return h;
    }
};
struct Lane{
    const Byte* base;
    U bits;
    bool init(const Byte* p,size_t n){
        if(!n || !p[n-1])return false;
        base=p;bits=U(8*(n-1)+std::bit_width(U(p[n-1]))-1);
        return true;
    }
    // Seven bytes precede even the first lane (tree plus jump table).
    // Prefix replicas make any unused low bits irrelevant. At least
    // 56 usable bits per refill unless we're decoding the checked tail.
    __forceinline uint64_t load()const{
        uint64_t word;
        std::memcpy(&word,base+(bits>>3)-7,8);
        return word<<(8-(bits&7));
    }
};
template<unsigned rounds,bool branch>
static size_t decode(Byte* out,const Byte* src,size_t len,size_t n,const Byte* escapes,size_t m){
    Table table;
    const auto h=table.init(src,len);
    if(!h || len-h<10)return size_t(-1);
    const auto jumps=src+h;
    auto p=jumps+6;size_t left=len-h-6;
    Lane lane[4];
    for(unsigned a=0;a<4;++a){
        size_t bytes=a==3?left:size_t(jumps[a*2])+256*jumps[a*2+1];
        if(bytes>left || !lane[a].init(p,bytes))return size_t(-1);
        p+=bytes;left-=bytes;
    }
    size_t stride=(n+3)/4,rows=n-3*stride,j=0,s=0,o=0;
    while(j+rounds<=rows){
        if(std::min(std::min(lane[0].bits,lane[1].bits),std::min(lane[2].bits,lane[3].bits))<rounds*width)break;
        uint64_t w[4];U used[4]{};
        for(unsigned a=0;a<4;++a)w[a]=lane[a].load();
        for(unsigned k=0;k<rounds;++k){
            U entries[4];
            for(unsigned a=0;a<4;++a){
                U v=table.values[w[a]>>(64-width)];entries[a]=v;
                U bits=v>>24;
                used[a]+=bits;w[a]<<=bits;
            }
            if constexpr(branch){
                for(unsigned a=0;a<4;++a){
                    U v=entries[a];
                    if(v&(1u<<20))v=escapes[s++];
                    uint16_t x=uint16_t(v);
                    std::memcpy(out+o,&x,2);o+=1+((v>>16)&1);
                }
            }else{
                U count=0;
                for(unsigned a=0;a<4;++a){
                    U v=entries[a];
                    U ext=escapes[s+(count>>4)];
                    auto val=uint16_t((v&(1u<<20))?ext:v);
                    std::memcpy(out+o+a+(count&15),&val,2);
                    count+=(v>>16)&255;
                }
                o+=4+(count&15);s+=count>>4;
            }
            if(s>m)return size_t(-1);
        }
        for(unsigned a=0;a<4;++a)lane[a].bits-=used[a];
        j+=rounds;
    }
    for(;j<stride;++j)for(unsigned a=0;a<3+unsigned(j<rows);++a){
        U v=table.values[lane[a].load()>>(64-width)];
        if(lane[a].bits<(v>>24))return size_t(-1);
        lane[a].bits-=v>>24;
        if(v&(1u<<20)){
            if(s==m)return size_t(-1);
            v=escapes[s++];
        }
        out[o++]=Byte(v);
        if(v&(1u<<16))out[o++]=Byte(v>>8);
    }
    for(auto d:lane)if(d.bits)return size_t(-1);
    return s==m?o:size_t(-1);
}
}
extern "C" size_t duoMerge(Byte* out,const Byte* src,size_t len,size_t n,const Byte* side,size_t m){
    switch(reader){
#define READ4(k,r,b) case k:return merge::decode<r,b>(out,src,len,n,side,m)
        READ4(1,1,false);READ4(2,3,false);READ4(3,4,false);READ4(4,5,false);
        READ4(5,3,true);READ4(6,4,true);READ4(7,5,true);
#undef READ4
    }
    return size_t(-1);
}
}
