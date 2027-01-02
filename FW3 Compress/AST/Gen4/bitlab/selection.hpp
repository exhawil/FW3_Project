#pragma once
#include "plan.hpp"
#include "literal.hpp"
#include <cmath>
namespace g4 {
// Training entropy is biased downward even for independent fair bits. Compute
// that advantage under the null by summing the small binomial distributions.
constexpr u32 quota=16384;
struct CostTable {
    double h[quota+1]{},bias[quota+1]{},penalty[quota+1]{};
    CostTable() {
        for(u32 n=1;n<=quota;++n) {
            h[n]=n*std::log2(n);
            penalty[n]=0.5*std::log2(1+n);
            double b=0;
            if(n<=100) {
                double w=std::ldexp(1.,-int(n));
                for(u32 k=0;k<=n;++k) {
                    b+=w*(n-h[n]+h[k]+h[n-k]);
                    w*=double(n-k)/(1+k);
                }
            } else b=0.7213475204444817*(1+0.5/n);
            bias[n]=b;
        }
    }
};
inline u32 chooseLaw(const Tape &x,const Plan &plan) {
    static const CostTable cost;
    u32 length=0;
    for(auto &m:plan.phrases) length+=m.literal;
    if(length<128) return 0;
    const u32 train=std::min(length,quota);
    struct Example {u16 history;u8 left,right;u16 bit;};
    std::array<Example,quota> samples;
    // Interleaved short spans provide both key recurrences and broad coverage.
    constexpr u32 slice=128;
    const u32 blocks=(train+slice-1)/slice;
    u32 prev=0,num=0,pos=0,j=0,skip=0;
    for(auto &m:plan.phrases) {
        u32 end=pos+m.literal;
        while(pos<end && num<train) {
            const u32 left=std::min(end-pos,skip);
            skip-=left;pos+=left;
            if(pos==end) break;
            const u32 count=std::min({slice-num%slice,end-pos,train-num});
            for(u32 z=0;z<count;++z) {
                auto &a=samples[num++];
                a.history=u16(VirtualPrefix::previous(x,pos,13));
                a.left=u8(VirtualPrefix::other(x,pos,prev,3));
                a.right=u8(VirtualPrefix::other(x,pos,m.distance,3));
                a.bit=u16(x.at(pos)&1);
                ++pos;
            }
            if(num%slice==0) skip=(length-train)/blocks;
        }
        if(num==train) break;
        prev=m.distance;pos+=m.length;
        while(j<m.stop) {const auto s=plan.steps[j++];prev+=s.b;prev-=s.a;pos+=s.span();}
    }
    require(num==train);
    const double ratio=double(length)/train;
    const double extra=0.5*std::log2(ratio);
    u32 law=0;
    double best=0;
    for(u32 test:{1,2,3,5,10,15}) {
        auto rule=laws[test];
        const u32 size=1u<<(rule.nearBits+rule.left+rule.right);
        struct Pair {u16 n,z;};
        std::array<Pair,8192> hist;
        std::fill_n(hist.data(),size,Pair{});
        for(u32 k=0;k<train;++k) {
            const auto &a=samples[k];
            u32 id=a.history>>(13-rule.nearBits);
            id=(id<<rule.left)+(a.left>>(3-rule.left));
            id=(id<<rule.right)+(a.right>>(3-rule.right));
            auto &b=hist[id];
            ++b.n;b.z+=a.bit;
        }
        double value=-16;
        u32 supported=0;
        for(u32 j2=0;j2<size;++j2) {
            const auto [n,z]=hist[j2];
            if(n) {
                value+=ratio*(n-cost.h[n]+cost.h[z]+cost.h[n-z]-cost.bias[n])-cost.penalty[n]-extra;
                supported+=n>1;
            }
        }
#if defined(G4_ROBUST)
        // Suppress the sampling tail when testing several nested alphabets.
        value-=4.5*ratio*std::sqrt(double(supported));
#else
        (void)supported;
#endif
        if(value>best) {best=value;law=test;}
    }
#if defined(G4_ROBUST)
    if(!law || best<length/100.) return law;
    if(law==10) return 21;
    if(law==15) return 20;
    return length>65536 && best>length/16.?27:17;
#else
    return law;
#endif
}
} // namespace g4
