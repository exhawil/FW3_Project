#pragma once
// Frame policy uses bounded reads only. For 128 uniform bytes in 16
// bins the expected sum of squared deviations is 120. Require more
// than twice that evidence in a majority of separate windows before
// paying for dictionary training and literal scans.
namespace wide {
inline unsigned votes(const uint8_t* p,size_t n){
    if(n<4096)return 0;
    unsigned strong=0;
    for(unsigned j=0;j<16;++j){
        unsigned count[16]{};
        auto q=p+(n-128)*j/15;
        for(unsigned i=0;i<128;++i)++count[q[i]>>4];
        unsigned sum=0;
        for(auto c:count){int d=int(c)-8;sum+=unsigned(d*d);}
        strong+=sum>240;
    }
    return strong;
}
inline bool allowed(const uint8_t* p,size_t n){return votes(p,n)>8;}
}
