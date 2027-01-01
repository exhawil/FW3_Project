// R288 private packet. A tile is described by its row width, a varying
// lane bit mask and a reference row. Row order is never permuted.
namespace lanes {
constexpr size_t tile=32768;
inline __m128i fetch(const B* p){return _mm_loadu_si128((const __m128i*)p);}
inline void store(B* p,__m128i v){_mm_storeu_si128((__m128i*)p,v);}
inline U varying(const B* p,size_t stop,U width){
    auto ref=fetch(p),bits=_mm_setzero_si128();
    for(size_t at=width;at+16<=stop;at+=width)
        bits=_mm_or_si128(bits,_mm_xor_si128(ref,fetch(p+at)));
    return ((1u<<width)-1)&~U(_mm_movemask_epi8(_mm_cmpeq_epi8(bits,_mm_setzero_si128())));
}
inline unsigned guess(View x){
    // No complete input scan on a miss. Fit the fewest active lanes.
    auto p=x.data();
    unsigned best=0,rate=9;
    for(unsigned d:{16,15,12,14}){
        U mask=varying(p,128,d);
        unsigned used=std::popcount(mask);
        if(used*2>d || !used)continue;
        unsigned cost=16*used/d;
        if(cost<rate){best=d;rate=cost;}
    }
    return best;
}
inline bool dispersed(View x,unsigned d,U mask){
    auto at=std::countr_zero(mask);
    uint64_t observed=0;
    for(unsigned i=0;i<96;++i)observed|=uint64_t(1)<<(x[at+d*i]>>2);
    return std::popcount(observed)>=38;
}
inline size_t pack(View x,Out out){
    size_t pos=8;
    while(!x.empty()){
        auto part=x.first(std::min(tile,x.size()));x=x.subspan(part.size());
        if(part.size()<2048){
            std::memcpy(out.data()+pos,part.data(),part.size());pos+=part.size();break;
        }
        auto d=guess(part);
        if(!d)return 0;
        auto mask=varying(part.data(),part.size(),d);
        unsigned width=std::popcount(mask);
        if(!width || 2*width>d || !dispersed(part,d,mask))return 0;
        // Every tile shrinks by at least 900 bytes, leaving slack for
        // the final vector store. Raw tails are at most fifteen bytes.
        out[pos++]=B(d);put(out.data()+pos,uint16_t(mask));pos+=2;
        std::memcpy(out.data()+pos,part.data(),d);pos+=d;
        B tab[16];std::memset(tab,0x80,16);
        for(unsigned j=0,k=0;j<d;++j)if(mask&(1u<<j))tab[k++]=B(j);
        auto shuffle=fetch(tab);
        size_t i=0;
        for(;i+16<=part.size();i+=d){
            store(out.data()+pos,_mm_shuffle_epi8(fetch(part.data()+i),shuffle));pos+=width;
        }
        std::memcpy(out.data()+pos,part.data()+i,part.size()-i);pos+=part.size()-i;
    }
    return pos;
}
inline void unpack(View in,Out y){
    while(!y.empty()){
        auto part=y.first(std::min(tile,y.size()));y=y.subspan(part.size());
        if(part.size()<2048){
            need(in.size()==part.size());
            std::memcpy(part.data(),in.data(),part.size());in=in.subspan(part.size());break;
        }
        need(in.size()>=3);
        U d=in[0],mask=get<uint16_t>(in.data()+1);
        need((d==16 || d==15 || d==12 || d==14) && mask && !(mask>>d));
        unsigned width=std::popcount(mask);
        need(width*2<=d && in.size()>=3+d);
        size_t count=(part.size()-16)/d+1,tail=part.size()-count*d;
        need(in.size()>=3+d+width*count+tail);
        B tab[16],base[16]={};
        std::memset(tab,0x80,16);
        for(unsigned j=0,k=0;j<d;++j){
            if(mask&(1u<<j))tab[j]=B(k++);
            else base[j]=in[j+3];
        }
        auto ref=fetch(base),shuffle=fetch(tab);
        in=in.subspan(3+d);
        size_t i=0;
        for(;i<count && i*width+16<=in.size();++i)
            store(part.data()+i*d,_mm_or_si128(ref,_mm_shuffle_epi8(fetch(in.data()+i*width),shuffle)));
        for(;i<count;++i){
            for(unsigned j=0;j<d;++j)part[i*d+j]=tab[j]==0x80?base[j]:in[i*width+tab[j]];
        }
        in=in.subspan(count*width);
        if(tail)std::memcpy(part.data()+count*d,in.data(),tail);
        in=in.subspan(tail);
    }
    need(in.empty());
}
}
