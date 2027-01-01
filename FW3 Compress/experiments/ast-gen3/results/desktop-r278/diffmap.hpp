namespace diffmap {
// The first bitmap marks non-empty 32-byte segments. Each active
// segment gets a second bitmap and a dense list of its nonzero bytes.
constexpr size_t tile=16384;
inline constexpr auto expand=[] {
    std::array<uint64_t,256> table{};
    for(unsigned i=0;i<256;++i)for(unsigned j=0;j<8;++j)
        if(i&(1<<j))table[i]|=uint64_t(255)<<(8*j);
    return table;
}();
inline size_t compact(View x,B* dst){
    alignas(32) B data[tile];
    auto out=dst;
    for(size_t i=0;i<x.size();i+=tile){
        auto n=std::min(tile,x.size()-i);
        rgb::forward(x.subspan(i,n),data,4);
        auto bytes=n*3/4;
        for(size_t j=0;j<bytes;j+=1024){
            auto head=out;out+=4;U active=0;
            for(unsigned k=0;k<32;++k){
                auto p=data+j+32*k;
                auto v=_mm256_load_si256((const __m256i*)p);
                U mask=~U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v,_mm256_setzero_si256())));
                if(!mask)continue;
                active|=1u<<k;
                put(out,mask);out+=4;
                for(unsigned m=0;m<32;m+=8){
                    U bits=B(mask>>m);
                    put(out,_pext_u64(key(p+m),expand[bits]));
                    out+=std::popcount(bits);
                }
            }
            put(head,active);
        }
    }
    return size_t(out-dst);
}
inline void restore(View in,Out y,B alpha){
    alignas(32) B data[tile];
    for(size_t i=0;i<y.size();i+=tile){
        auto n=std::min(tile,y.size()-i);auto bytes=n*3/4;
        std::memset(data,0,bytes);
        for(size_t j=0;j<bytes;j+=1024){
            need(in.size()>=4);auto active=load(in.data());in=in.subspan(4);
            while(active){
                U k=std::countr_zero(active);active&=active-1;
                auto p=data+j+32*k;
                need(in.size()>=4);auto mask=load(in.data());in=in.subspan(4);
                need(mask && in.size()>=size_t(std::popcount(mask)));
                for(unsigned m=0;m<32;m+=8){
                    U bits=B(mask>>m);size_t used=std::popcount(bits);
                    uint64_t v=0;
                    if(in.size()>=8)v=key(in.data());
                    else if(used)std::memcpy(&v,in.data(),used);
                    put(p+m,_pdep_u64(v,expand[bits]));in=in.subspan(used);
                }
            }
        }
        rgb::inverse(data,y.subspan(i,n),4,alpha);
    }
    need(in.empty());
}
}
