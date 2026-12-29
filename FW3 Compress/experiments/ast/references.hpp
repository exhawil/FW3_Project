#pragma once
#include "ast.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

namespace fw3::ast {
// References name earlier blocks or a fully reconstructed block prefix.
// No file IDs, archive offsets, I/O, or dependency on a codec.
class References {
    using Size=std::size_t;
    static constexpr Size minimum=160, localMinimum=1024, slots=1u<<15;
    std::array<std::uint32_t,slots> positions{};
    static std::uint64_t word(const Byte* p) noexcept {
        std::uint64_t v;
        std::memcpy(&v,p,8);
        return v;
    }
    static void put(Byte* p,Size x) noexcept {
        p[0]=Byte(x); p[1]=Byte(x>>8); p[2]=Byte(x>>16);
    }
    static Size get(const Byte* p) noexcept {
        return Size(p[0])|(Size(p[1])<<8)|(Size(p[2])<<16);
    }
public:
    struct Match { Size literals,metadata; };
    static constexpr Size entry=9;
    void reset() noexcept {positions.fill(0);}

    // History ends immediately before the block and includes completed
    // blocks of this file. Only exact comparisons can introduce references.
    Match split(Bytes history,Bytes block,Output literals,Output refs) noexcept {
        const Size n=block.size();
        if(n<minimum || n>0xffffff || history.size()>0xffffff ||
           n>0xffffff-history.size() ||
           literals.size()<n)return {n,0};
        const Byte* p=block.data();
        Size pos=0,base=0,used=0,meta=0;
        while(pos+16<=n) {
            const auto window=std::min<Size>(1024,n-pos);
            const auto hit=static_cast<const Byte*>(std::memchr(p+pos,0x5d,window));
            const auto k=hit?Size(hit-p):pos+window;
            if(k+16>n)break;
            pos=k+minimum;
            const auto x=word(p+k);
            const auto h=((x^std::rotl(word(p+k+8),23))*0x9e3779b97f4a7c15ull)>>(64-15);
            auto& slot=positions[h];
            const Size at=slot;
            slot=std::uint32_t(history.size()+k+1);
            if(!at)continue;
            const auto from=at-1;
            const bool local=from>=history.size();
            const Size index=local?from-history.size():from;
            // Short local repetitions are cheaper in the downstream codec.
            // A local copy must fit entirely before its destination.
            if(local ? index+localMinimum>k : index+16>history.size())continue;
            auto q=(local?p:history.data())+index;
            if(x!=word(q) || word(p+k+8)!=word(q+8))continue;
            Size right=16,left=0;
            const Size maxRight=std::min(n-k,local?k-index:history.size()-from);
            while(right+8<=maxRight && word(p+k+right)==word(q+right))right+=8;
            while(right<maxRight && p[k+right]==q[right])++right;
            Size maxLeft=std::min(k-base,index);
            if(local)maxLeft=std::min(maxLeft,k-index-right);
            while(left+8<=maxLeft && word(p+k-left-8)==word(q-left-8))left+=8;
            while(left<maxLeft && p[k-left-1]==*(q-left-1))++left;
            if(left+right<(local?localMinimum:minimum))continue;
            if(refs.size()-meta<entry)return {n,0};
            const Size prefix=k-left-base;
            std::memcpy(literals.data()+used,p+base,prefix);
            used+=prefix;
            put(refs.data()+meta,prefix);
            put(refs.data()+meta+3,from-left);
            put(refs.data()+meta+6,left+right);
            meta+=entry;
            base=pos=k+right;
        }
        if(!meta)return {n,0};
        std::memcpy(literals.data()+used,p+base,n-base);
        return {used+n-base,meta};
    }

    static bool join(Bytes history,Bytes literals,Bytes refs,Output out) noexcept {
        if(refs.empty() || refs.size()%entry)return false;
        const Output block=out;
        while(!refs.empty()) {
            const auto prefix=get(refs.data()),from=get(refs.data()+3),len=get(refs.data()+6);
            if(prefix>literals.size() || prefix>out.size() || len<minimum ||
               len>out.size()-prefix)return false;
            const bool local=from>=history.size();
            const Size index=local?from-history.size():from;
            const Size available=local?block.size()-out.size()+prefix:history.size();
            if(index>available || len>available-index || (local && len<localMinimum))return false;
            if(prefix)std::memcpy(out.data(),literals.data(),prefix);
            const Byte* source=local?block.data():history.data();
            std::memcpy(out.data()+prefix,source+index,len);
            out=out.subspan(prefix+len);
            literals=literals.subspan(prefix);
            refs=refs.subspan(entry);
        }
        if(literals.size()!=out.size())return false;
        if(!out.empty())std::memcpy(out.data(),literals.data(),out.size());
        return true;
    }
};
}
