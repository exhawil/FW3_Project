#pragma once
#include "cmd-window.hpp"
namespace streamlab {
namespace runner {
constexpr size_t bad=size_t(-1);
struct alignas(16) Shuffle {B mask[16];U stride;};
inline constexpr auto table=[]{
    std::array<Shuffle,16> t{};
    for(U d=1;d<16;++d){
        for(U j=0;j<16;++j)t[d].mask[j]=B(j%d);
        t[d].stride=(15/d+1)*d;
    }
    return t;
}();
inline U expand(History& h,U r){
    U d=h.resolve(r);
    if(r>2)h.c=h.b;
    if(r>1)h.b=h.a;
    h.a=d;
    return d;
}
inline void scatter(B* out,U d,U n){
    if(d>=n){std::memcpy(out,out-d,n);return;}
    if(d==1){std::memset(out,out[-1],n);return;}
    while(n){
        U z=std::min(n,d);std::memcpy(out,out-d,z);
        out+=z;n-=z;d*=2;
    }
}
// The caller guarantees 15 spare bytes at the output tail. A short
// distance uses only initialized lanes from the first load. The next
// 16-byte copy starts one or more whole periods back.
inline void periodic(B* out,U d,U n){
    if(d<16){
        if(d==1){std::memset(out,out[-1],n);return;}
        auto v=_mm_loadu_si128((const __m128i*)(out-d));
        auto mask=_mm_load_si128((const __m128i*)table[d].mask);
        _mm_storeu_si128((__m128i*)out,_mm_shuffle_epi8(v,mask));
        if(n<=16)return;
        n-=16;out+=16;d=table[d].stride;
    }
    for(U j=0;j<n;j+=16)std::memcpy(out+j,out+j-d,16);
}
template<U style>inline void streak(B* out,U d,U m){
    constexpr U first=style==1?32:style==2?48:16;
    std::memmove(out,out-d,16);
    if constexpr(first>=32)std::memmove(out+16,out+16-d,16);
    if constexpr(first>=48)std::memmove(out+32,out+32-d,16);
    if(m>first){
        if constexpr(style==3){
            if(m<=d){std::memcpy(out+first,out+first-d,m-first);return;}
        }
        for(U j=first;j<m;j+=16)std::memcpy(out+j,out+j-d,16);
    }
}
template<U mode,bool ordinary=false>size_t linear(B* dst,size_t cap,size_t prior,const B* lit,size_t len,Cmd* cmd,U count){
    constexpr U style=(mode-16)%4;
    constexpr U pad=style==2?47:style==1?31:15;
    History h;
    if constexpr(mode==28)for(U i=0;i<count;++i)cmd[i].distance=expand(h,cmd[i].distance);
    size_t pos=0;
    for(U i=0;i<count;++i){
        auto [l,m,d]=cmd[i];
#ifdef CMD_ECHO
        static_assert(mode==22 && !Echo<CMD_ECHO>::cache);
        if constexpr(ordinary)d=expand(h,d);
        else{
            U r=d;
            d=Echo<CMD_ECHO>{}.decode(h,r,l,m);
            if(r>2)h.c=h.b;
            if(r>1)h.b=h.a;
            h.a=d;
        }
#else
        if constexpr(mode!=28)d=expand(h,d);
#endif
        if(!d || d>prior+pos+l)return bad;
        bool enough=l+m+pad<=cap-pos && d>=std::min(16u,m);
        if constexpr(mode<20 || mode==28)enough=enough && l<=16 && len>=16;
        // Also issue the first load for an empty gap. Even then the
        // full vector must be readable at the current literal pointer.
        else enough=enough && std::max(l,1u)+15<=len;
        if(enough){
            auto out=dst+pos;
            std::memcpy(out,lit,16);
            if constexpr(mode>=20 && mode!=28){
                if constexpr(mode>=24){
                    if(l>16)std::memcpy(out+16,lit+16,l-16);
                }else for(U j=16;j<l;j+=16)std::memcpy(out+j,lit+j,16);
            }
            streak<style>(out+l,d,m);
        }else{
            if(l>len || l+m>cap-pos)return bad;
            if(l)std::memcpy(dst+pos,lit,l);
            scatter(dst+pos+l,d,m);
        }
        pos+=l+m;lit+=l;len-=l;
    }
    if(len>cap-pos)return bad;
    if(len)std::memcpy(dst+pos,lit,len);
    return pos+len;
}
template<U mode>size_t execute(B* dst,size_t cap,size_t prior,const B* lit,size_t len,Cmd* cmd,U count){
    if constexpr(mode>=16)return linear<mode>(dst,cap,prior,lit,len,cmd,count);
    constexpr bool fuse=mode&1,wide=mode&2,parallel=mode&4,shuffled=mode&8;
    History h;
    if constexpr(!fuse){
        for(U i=0;i<count;++i)cmd[i].distance=expand(h,cmd[i].distance);
    }
    size_t pos=0;
    for(U i=0;i<count;++i){
        auto [l,m,d]=cmd[i];
        if constexpr(fuse)d=expand(h,d);
        if(l>len || !d || d>prior+pos+l)return bad;
        if constexpr(wide){
            if(l<=16 && len>=16 && cap-pos>=32 && d>=16 && m<=16){
                std::memcpy(dst+pos,lit,16);
                std::memcpy(dst+pos+l,dst+pos+l-d,16);
                pos+=l+m;lit+=l;len-=l;continue;
            }
        }else if(l<=16 && m<=16 && d>=m && len>=16 && cap-pos>=32){
            std::memcpy(dst+pos,lit,16);pos+=l;lit+=l;len-=l;
            std::memmove(dst+pos,dst+pos-d,16);pos+=m;continue;
        }
        if(l+m>cap-pos)return bad;
        if constexpr(parallel){
            if(l<=16 && len>=16 && cap-pos>=16)std::memcpy(dst+pos,lit,16);
            else if(l)std::memcpy(dst+pos,lit,l);
        }else if(l)std::memcpy(dst+pos,lit,l);
        pos+=l;lit+=l;len-=l;
        if constexpr(shuffled){
            if(m+15<=cap-pos)periodic(dst+pos,d,m);
            else scatter(dst+pos,d,m);
        }else scatter(dst+pos,d,m);
        pos+=m;
    }
    if(len>cap-pos)return bad;
    if(len)std::memcpy(dst+pos,lit,len);
    return pos+len;
}
}
}
