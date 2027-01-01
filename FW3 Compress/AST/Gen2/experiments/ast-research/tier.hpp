#pragma once
#include <cstdint>
#include <array>
#include <bit>
namespace tier {
using U=uint32_t;
struct Book{
    std::array<uint8_t,53> bits{};
    std::array<U,53> base{};
    std::array<uint16_t,256> fast{};
    U size=0;
    constexpr Book(const char* widths,U bias=0){
        U start=0;
        auto add=[&](U w){
            if(w>16 || size>=53 || (start&((1u<<w)-1)))throw "invalid length class";
            bits[size]=uint8_t(w);base[size]=start+bias;
            U end=start+(1u<<w);
            if(start<256)for(U j=start;j<end;++j)fast[j]=uint16_t((w<<8)|size);
            start=end;++size;
        };
        while(*widths)add(*widths++-'0');
        if(start!=256)throw "short bins";
        for(U w=8;w<=16;++w)add(w);
    }
    constexpr U classify(U n)const{
        if(n<256)return fast[n];
        return (std::bit_width(n)-1)*257+size-17;
    }
};
inline constexpr Book originalGap("000000000000000011112233467");
inline constexpr Book originalMatch("00000000000000000000000000000000111122334457",3);
// Short length partitions from the aggregate dyadic cost optimizer.
// The last nine codes always cover 2^8 through 2^17-1.
inline constexpr Book gapA("00000000000011100001333467");
inline constexpr Book gapB("000000000000210000134467");
inline constexpr Book gapC("0000000000002200134467");
inline constexpr Book matchA("00000000000000000000001100112234445556",3);
inline constexpr Book matchB("000000000000000000000011123345566",3);
inline constexpr Book matchC("000000000000000020013445566",3);
inline constexpr Book zeroA("00000000000000000000000000000012222334444556",3);
inline constexpr Book zeroB("000000000000000000000011002334445556",3);
inline constexpr Book zeroC("0000001001001322445566",3);
inline constexpr Book positiveA("00000000000000000000001111122345566",3);
inline constexpr Book positiveB("00000000000000000000001112334557",3);
inline constexpr Book positiveC("000000000000000010000134467",3);
template<U id>struct Layout{
    static_assert(id<28);
    static constexpr U g=id%4,m=id/4;
    static constexpr auto& gap=g==0?originalGap:g==1?gapA:g==2?gapB:gapC;
    static constexpr auto& zero=m==0?originalMatch:m==1?matchA:m==2?matchB:m==3?matchC:m==4?zeroA:m==5?zeroB:zeroC;
    static constexpr auto& positive=m<4?zero:m==4?positiveA:m==5?positiveB:positiveC;
    static_assert(gap.size<=36 && zero.size<=53 && positive.size<=53);
    static constexpr U match(U gapLength,U n){
        if constexpr(m<4)return zero.classify(n);
        return gapLength?positive.classify(n):zero.classify(n);
    }
};
#ifdef CMD_TIER
inline constexpr U selected=CMD_TIER;
#else
inline constexpr U selected=0;
#endif
}
