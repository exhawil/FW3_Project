namespace strata {
using diffmap::tile;
using diffmap::expand;
struct Parts { View data; U masks,first; };
template<int mode> inline Parts compact(View x,B* dst){
    alignas(32) B data[tile];
    auto units=x.size()/4096;
    auto flags=dst,maps=dst+(mode==1?0:12*units);
    auto values=dst+396*units,green=values+1024*units;
    auto a=values,b=green;
    for(size_t i=0;i<x.size();i+=tile){
        auto n=std::min(tile,x.size()-i);
        if(!rgb::forward(x.subspan(i,n),data,x[3]))return {};
        for(size_t j=0;j<n*3/4;j+=1024){
            auto head=mode==1?maps:flags;
            if constexpr(mode==1)maps+=4;else flags+=4;
            U active=0;
            bool second=mode==3 && (j<n/4 || j>=n/2);
            auto out=second?b:a;
            for(unsigned k=0;k<32;k++){
                auto p=data+j+32*k;
                auto v=_mm256_load_si256((const __m256i*)p);
                U mask=~U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v,_mm256_setzero_si256())));
                if(!mask)continue;
                active|=1u<<k;
                put(maps,mask);maps+=4;
                for(unsigned m=0;m<32;m+=8){
                    U bits=B(mask>>m);
                    put(out,_pext_u64(key(p+m),expand[bits]));
                    out+=std::popcount(bits);
                }
            }
            put(head,active);
            if(second)b=out;else a=out;
        }
    }
    U used=U(maps-dst),first=U(a-values);
    auto end=mode==3?b:a;
    auto begin=mode==3?green-first:values;
    if constexpr(mode==3)std::memmove(begin,values,first);
    std::memmove(begin-used,dst,used);
    return {{begin-used,size_t(end-begin)+used},used,first};
}
template<int mode> inline void restore(View in,Out y,B alpha,U size,U first){
    alignas(32) B data[tile];
    size_t units=y.size()/4096;
    need(size>=12*units && size<=396*units && size<=in.size() && !(size&3));
    auto flags=in.first(mode==1?0:12*units),maps=in.subspan(flags.size(),size-flags.size());
    in=in.subspan(size);
    need(first<=in.size() && (mode==3 || first==in.size()));
    auto a=in.first(first),b=in.subspan(first);
    for(size_t i=0;i<y.size();i+=tile){
        auto n=std::min(tile,y.size()-i);auto bytes=n*3/4;
        std::memset(data,0,bytes);
        for(size_t j=0;j<bytes;j+=1024){
            auto& head=mode==1?maps:flags;
            need(head.size()>=4);auto active=load(head.data());head=head.subspan(4);
            bool second=mode==3 && (j<n/4 || j>=n/2);
            auto values=second?b:a;
            while(active){
                U k=std::countr_zero(active);active&=active-1;
                auto p=data+j+32*k;
                need(maps.size()>=4);auto mask=load(maps.data());maps=maps.subspan(4);
                auto used=size_t(std::popcount(mask));
                need(used && values.size()>=used);
                auto src=values.data();
                uint64_t tail[4]{};
                if(values.size()<32){std::memcpy(tail,src,used);src=(const B*)tail;}
                for(unsigned m=0;m<32;m+=8){
                    U bits=B(mask>>m);
                    put(p+m,_pdep_u64(key(src),expand[bits]));src+=std::popcount(bits);
                }
                values=values.subspan(used);
            }
            if(second)b=values;else a=values;
        }
        rgb::inverse(data,y.subspan(i,n),alpha);
    }
    need(flags.empty() && maps.empty() && a.empty() && b.empty());
}
}
