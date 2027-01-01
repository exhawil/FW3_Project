#pragma once
#include <bit>
#include <cstdint>
namespace folded {
using U=uint32_t;
#ifdef CMD_FIT
constexpr U fitMode=CMD_FIT;
#else
constexpr U fitMode=0;
#endif
// round(2^14 * log2((i+1)/i)), i=1..255. A populated symbol
// always keeps one slot. A table with 256 slots needs no further gain.
inline constexpr uint16_t gain[256]={
    0,16384,9584,6800,5274,4310,3644,3156,2784,2490,2253,2057,1892,1752,1631,1526,
    1433,1351,1278,1212,1153,1100,1051,1006,965,927,892,860,829,801,775,750,
    727,706,685,666,648,630,614,598,584,570,556,543,531,520,508,498,
    487,478,468,459,450,442,434,426,418,411,404,397,391,384,378,372,
    366,361,355,350,345,340,335,331,326,322,317,313,309,305,301,297,
    294,290,287,283,280,276,273,270,267,264,261,258,256,253,250,248,
    245,242,240,238,235,233,231,228,226,224,222,220,218,216,214,212,
    210,208,206,205,203,201,199,198,196,195,193,191,190,188,187,185,
    184,183,181,180,178,177,176,174,173,172,171,169,168,167,166,165,
    164,162,161,160,159,158,157,156,155,154,153,152,151,150,149,148,
    147,146,145,145,144,143,142,141,140,139,139,138,137,136,135,135,
    134,133,132,132,131,130,130,129,128,127,127,126,125,125,124,123,
    123,122,122,121,120,120,119,118,118,117,117,116,116,115,114,114,
    113,113,112,112,111,111,110,110,109,109,108,108,107,107,106,106,
    105,105,104,104,103,103,103,102,102,101,101,100,100,100,99,99,
    98,98,97,97,97,96,96,96,95,95,94,94,94,93,93,93,
};
template<U fit,U K>void redistribute(const U (&raw)[K],U* count,U sum){
    static_assert(fit>=1 && fit<=6);
    constexpr bool header=fit==2 || fit==4 || fit==6;
    auto value=[&](U i,U j){
        return int(raw[i]*gain[j])-(header && std::has_single_bit(j+2)?32768:0);
    };
    // Return the best addition and cheapest removal. With at least
    // two populated symbols and sum == 256 neither exceeds the LUT.
    while(sum!=256){
        U best=0;
        if(sum>256){
            int low=INT32_MAX;
            for(U i=0;i<K;++i)if(count[i]>1){
                int v=value(i,count[i]-1);
                if(v<low){low=v;best=i;}
            }
            --count[best];--sum;
        }else{
            int high=INT32_MIN;
            for(U i=0;i<K;++i)if(count[i]){
                int v=value(i,count[i]);
                if(v>high){high=v;best=i;}
            }
            ++count[best];++sum;
        }
    }
    if constexpr(fit==4 || fit==5)for(U step=0;step<4;++step){
        int low=INT32_MAX,high=INT32_MIN;U from=0,to=0;
        for(U i=0;i<K;++i)if(count[i] && count[i]<256){
            int v=value(i,count[i]);
            if(v>high){high=v;to=i;}
            if(count[i]>1){
                int w=value(i,count[i]-1);
                if(w<low){low=w;from=i;}
            }
        }
        if(low>=high || from==to)break;
        --count[from];++count[to];
    }
}
}
