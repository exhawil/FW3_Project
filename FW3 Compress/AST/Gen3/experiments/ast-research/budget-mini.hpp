#pragma once
// Included inside namespace islands. A long record is always possible.
// All fields on disk are little endian, with no tail overread or overwrite.
namespace mini {
struct Record {size_t gap,length,distance;};
template<unsigned n>static inline void store(Byte* p,uint64_t x){
    if constexpr(std::endian::native==std::endian::little)std::memcpy(p,&x,n);
    else for(unsigned i=0;i<n;++i)p[i]=Byte(x>>(8*i));
}
template<unsigned n>static inline uint64_t load(const Byte* p){
    uint64_t x=0;
    if constexpr(std::endian::native==std::endian::little)std::memcpy(&x,p,n);
    else for(unsigned i=0;i<n;++i)x|=uint64_t(p[i])<<(8*i);
    return x;
}
template<unsigned bytes,unsigned gap,unsigned len,unsigned tag,unsigned code>
struct Form{
    static constexpr unsigned dist=8*bytes-gap-len-tag;
    static constexpr uint64_t mask(unsigned n){return (uint64_t(1)<<n)-1;}
    static inline bool fits(uint64_t g,uint64_t m,uint64_t d){
        return !((g>>gap)|(m>>len)|(d>>dist));
    }
    static inline unsigned pack(Byte* p,uint64_t g,uint64_t m,uint64_t d){
        store<bytes>(p,code|(g<<tag)|(m<<(tag+gap))|(d<<(tag+gap+len)));
        return bytes;
    }
    static inline Record unpack(Input& s){
        expect(s.size()>=bytes);
        auto x=load<bytes>(s.data())>>tag;
        s=s.subspan(bytes);
        return {size_t(x&mask(gap)),12+size_t((x>>gap)&mask(len)),1+size_t(x>>(gap+len))};
    }
};
using Six=Form<6,16,9,1,0>;
using Four=Form<4,11,6,1,0>;
using Five=Form<5,13,7,1,0>;
using Repeat=Form<2,7,7,2,0>;
using Short=Form<3,6,5,2,0>;
using Medium=Form<4,11,6,2,1>;
using Wide=Form<5,13,7,2,2>;
using Spill=Form<6,16,8,2,0>;
template<unsigned id>static inline unsigned write(Byte* p,size_t g,size_t n,size_t distance,size_t previous){
    static_assert(id>=1 && id<=6);
    auto m=n-12,d=distance-1;
    if constexpr(id==1){if(Six::fits(g,m,d))return Six::pack(p,g,m,d);}
    if constexpr(id==2){if(Four::fits(g,m,d))return Four::pack(p,g,m,d);}
    if constexpr(id==6){if(Five::fits(g,m,d))return Five::pack(p,g,m,d);}
    if constexpr(id>=3 && id<=5){
        if constexpr(id==3)if(Short::fits(g,m,d))return Short::pack(p,g,m,d);
        if constexpr(id==4)if(distance==previous && Repeat::fits(g,m,0))return Repeat::pack(p,g,m,0);
        if(Medium::fits(g,m,d))return Medium::pack(p,g,m,d);
        if(Wide::fits(g,m,d))return Wide::pack(p,g,m,d);
        if constexpr(id==5)if(Spill::fits(g,m,d))return Spill::pack(p,g,m,d);
    }
    put(p,(g<<2)|3);put(p+3,m);put(p+6,d);
    return 9;
}
template<unsigned id>static inline Record read(Input& s,size_t previous){
    static_assert(id>=1 && id<=6);
    expect(!s.empty());
    unsigned tag=s[0]&3;
    if constexpr(id==1){if(!(tag&1))return Six::unpack(s);}
    if constexpr(id==2){if(!(tag&1))return Four::unpack(s);}
    if constexpr(id==6){if(!(tag&1))return Five::unpack(s);}
    if constexpr(id>=3 && id<=5){
        if(tag==1)return Medium::unpack(s);
        if(tag==2)return Wide::unpack(s);
        if constexpr(id==3){if(!tag)return Short::unpack(s);}
        if constexpr(id==4){
            if(!tag){auto r=Repeat::unpack(s);expect(previous!=0);r.distance=previous;return r;}
        }
        if constexpr(id==5){if(!tag)return Spill::unpack(s);}
    }
    expect(tag==3 && s.size()>=9);
    Record r{get(s.data())>>2,get(s.data()+3)+12,get(s.data()+6)+1};
    s=s.subspan(9);
    return r;
}
}
