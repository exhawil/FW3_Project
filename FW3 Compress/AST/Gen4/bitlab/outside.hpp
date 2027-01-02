#pragma once
#include "finder.hpp"
namespace g4 {
#ifndef G4_WINDOW
#define G4_WINDOW 7
#endif
static_assert(G4_WINDOW>=7 && G4_WINDOW<=14);
using Address=std::conditional_t<(G4_WINDOW>13),u64,u32>;
constexpr u32 groupCap=1u<<G4_WINDOW, microBatch=128;
#if defined(G4_FLAT)
using Mark=Address;
#else
using Mark=std::conditional_t<(G4_WINDOW>7),u64,u32>;
#endif
#if G4_WINDOW>13 && defined(G4_FLAT)
struct Outside {
    u32 loc[words],high[words/32];
    Mark at(u32 k) const {return loc[k]|(u64((high[k>>5]>>(k&31))&1)<<32);}
};
#else
struct Outside {Mark loc[words];Mark at(u32 k) const {return loc[k];}};
#endif
constexpr u32 extBits=19+G4_WINDOW;
constexpr Address extMask=Address(lo(extBits));
inline Address readAddress(Reader &r) {
    if constexpr(extBits<=32) return r.get(extBits);
    else {
        const auto low=r.get(32);
        return Address(low|(u64(r.get(extBits-32))<<32));
    }
}
struct Across {
    u32 capacity;
    void *samples=nullptr,*pack=nullptr,*index=nullptr,*marks=nullptr,*host=nullptr;
#if defined(G4_GPU)
    explicit Across(u32 cap);
    ~Across();
    Across(const Across&)=delete;
#if defined(G4_FLAT)
    u32 frames=0,last=0;
    size_t inputBytes=0,slotBytes=0;
    u32 activeBits=0;
    void begin(View data);
    const Outside *batch(u32 first,u32 count);
#else
    const Outside *run(std::span<const Tape> x);
#endif
#endif
};
struct Strip { u32 pos;Address source;u32 len; };
struct OutsidePlan {
    std::vector<Strip> path;
    u32 total=0,stamp=0,depth=0,limit=0;
    u32 pitch=0;
};
#if defined(G4_CHARGE)
// Estimate the value of keeping a strip in the local dictionary before
// deciding whether to remove it. Samples are selected by their bits.
template<class Source> inline u32 stripLimit(const Source &x,OutsidePlan &plan) {
    if(x.n<4096) return 96;
    constexpr u32 size=16384;
    std::array<u32,size> index{};
#if defined(G4_INTACT)
    std::array<u32,size> where{};
    std::array<u32,17> score{};
#else
    (void)plan;
#endif
    u32 repeats=0,seen=0;
    for(u32 p=0;p+127<=x.n;p+=64) {
        const u64 a=x.at(p),b=x.at(p+64);
        u64 bits=triggers(a,b)&(slide(a,b,17)^slide(a,b,28));
        if(!bits && (a==0 || a==~0ull)) {++seen;++repeats;continue;}
        while(bits) {
            const u32 k=std::countr_zero(bits),key=seed(a,b,k);
            u32 &value=index[(key*0x9e3779b1u)>>18];
#if defined(G4_INTACT)
            if(repeats<256) {
                u32 &q=where[(key*0x9e3779b1u)>>18];
                if(value==key) {
                    const u32 dist=p+k-q;
                    for(u32 w=4;w<=16;++w) score[w]+=dist%w==0;
                }
                q=p+k;
            }
#endif
            ++seen;repeats+=value==key;value=key;
            bits&=bits-1;
        }
    }
    const u32 d=1024-(repeats*1024/(seen+8));
#if defined(G4_INTACT)
    if(repeats>=32) for(u32 w=16;w>=4;--w) {
        if(score[w]*8>=std::min(repeats,256u)*7) {plan.pitch=w;break;}
    }
#endif
#if defined(G4_SEVERE)
    return std::clamp(24u*1024*1024/(d*d),96u,1536u);
#else
    return std::clamp(80u*1024*1024/(d*d),96u,1536u);
#endif
}
#endif
template<class Source> inline void stripPlan(const Source &x,std::span<Source> frames,const Outside &h,OutsidePlan &plan) {
    u32 end=0;
    plan={};
    for(u32 k=0;k<wordCount(x.n);++k) {
        const Mark token=h.at(k);
        if(!token) continue;
#if defined(G4_FLAT)
        const u32 p=64*k+63;
        if(p<end) continue;
        const Address q=token-1;
        const u32 ref=u32(q/frameBits),src=u32(q%frameBits);
        require(ref<frames.size() && src<frames[ref].n && p<x.n);
        const auto &base=frames[ref];
        require(!((x.at(p)^base.at(src))&1));
#else
        const u32 p=64*k+u32(token>>extBits);
        if(p<end) continue;
        const u32 q=u32(token&extMask)-1,ref=q/frameBits,src=q%frameBits;
        require(ref<frames.size() && src+64<=frames[ref].n && p+64<=x.n);
        const auto &base=frames[ref];
        require(x.at(p)==base.at(src));
#endif
        u32 back=0,forward=0;
#if defined(G4_BACK)
        const u32 left=std::min(src,p),right=std::min(base.n-src,x.n-p);
#else
        const u32 left=std::min(src,p-end),right=std::min(base.n-src,x.n-p);
#endif
        while(back+64<=left && x.at(p-back-64)==base.at(src-back-64)) back+=64;
        if(back<left) {
            const u32 len=std::min(64u,left-back);
            const u64 m=(x.at(p-back-len)^base.at(src-back-len))<<(64-len);
            back+=std::min(len,u32(std::countl_zero(m)));
        }
        while(forward+64<=right && x.at(p+forward)==base.at(src+forward)) forward+=64;
        if(forward<right) {
            const u64 m=x.at(p+forward)^base.at(src+forward);
            forward+=std::min(right-forward,u32(std::countr_zero(m)));
        }
#if defined(G4_BACK)
        // A long continuation can supersede early short answers entirely.
        if(back+forward<96) continue;
        while(!plan.path.empty() && p-back<end) {
            auto &last=plan.path.back();
            if(p-back>last.pos && p-back-last.pos>=96) {
                if(back+forward>last.len) {
                    const u32 drop=end-(p-back);
                    last.len-=drop;plan.total-=drop;end-=drop;
                } else back=p-end;
                break;
            }
            if(back+forward<=last.len+31 && p-back>last.pos) {back=p-end;break;}
            plan.total-=last.len;plan.path.pop_back();
            end=plan.path.empty()?0:plan.path.back().pos+plan.path.back().len;
        }
#endif
        const u32 size=back+forward;
        if(size<96) continue;
#if !defined(G4_BACK)
        plan.stamp+=gammaBits(p-back-end+1)+extBits+gammaBits(size-95);
#endif
        plan.path.push_back({p-back,q-back,size});
        plan.total+=size;
        end=p+forward;
        k=std::max(k,(end>>6)?(end>>6)-1:0u);
    }
#if defined(G4_BACK)
    end=0;
    for(auto &s:plan.path) {
        plan.stamp+=gammaBits(s.pos-end+1)+extBits+gammaBits(s.len-95);end=s.pos+s.len;
    }
#endif
#if defined(G4_CHARGE)
    if(plan.path.size()>=8) plan.limit=stripLimit(x,plan);
#endif
}
} // namespace g4
