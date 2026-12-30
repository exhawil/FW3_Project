#pragma once
#include "ast.hpp"
#include "repeat_plan.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <memory>
#if (defined(__SSE2__) || defined(_M_X64)) && !defined(FW3_AST_SCALAR)
#include <emmintrin.h>
#endif

namespace fw3::ast {
// References name earlier blocks or a fully reconstructed block prefix.
// No file IDs, archive offsets, I/O, or dependency on a codec.
class References {
    using Size=std::size_t;
    static constexpr Size minimum=160, localMinimum=1024, slots=1u<<15;
    std::array<std::uint32_t,slots> positions{};
    // Retain a second, older candidate when a closer word replaces it.
    using Far=std::array<std::uint32_t,slots>;
    std::unique_ptr<Far> far;
    std::uint32_t epoch=0x01000000u;
    static std::uint64_t word(const Byte* p) noexcept {
        std::uint64_t v;
        std::memcpy(&v,p,8);
        return v;
    }
    static bool equal32(const Byte* a,const Byte* b) noexcept {
#if (defined(__SSE2__) || defined(_M_X64)) && !defined(FW3_AST_SCALAR)
        auto load=[](const Byte* p){return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));};
        return _mm_movemask_epi8(_mm_and_si128(_mm_cmpeq_epi8(load(a),load(b)),
            _mm_cmpeq_epi8(load(a+16),load(b+16))))==65535;
#else
        return !std::memcmp(a,b,32);
#endif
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
    // Offsets need only 24 bits. The upper byte invalidates the old window
    // without writing 128 KiB on every group. Never reuse stale epochs.
    void reset() noexcept {
        epoch+=0x01000000u;
        if(!epoch) {
            positions.fill(0);
            if(far)far->fill(0);
            epoch=0x01000000u;
        }
    }

    // History ends immediately before the block and includes completed
    // blocks of this file. Only exact comparisons can introduce references.
    Match split(Bytes history,Bytes block,Output literals,Output refs) noexcept {
        return find<false>(history,block,literals,refs,nullptr);
    }
    template<Size stride=0,unsigned level=0>
    Match split(Bytes history,Bytes block,Output literals,Output refs,RepeatPlan& plan) noexcept {
        plan.reset();
        // Short periods can straddle every fixed probe and never contain
        // the usual anchor byte. Stop after eight candidate offsets.
        if(block.size()>=65536 && block.size()<=0xffffff && literals.size()>=block.size() &&
           word(block.data())!=word(block.data()+8)) {
            const auto p=block.data();
            Size start=1;
            for(unsigned i=0;i<8 && start<localMinimum;++i) {
                auto hit=static_cast<const Byte*>(std::memchr(p+start,p[0],localMinimum-start));
                if(!hit)break;
                const Size period=hit-p;
                start=period+1;
                if(word(hit)!=word(p) || word(p+block.size()-8)!=word(p+block.size()-8-period))continue;
                if(!std::memcmp(hit,p,block.size()-period)) {
                    plan.append(0,period,block.size()-period);
                    return {block.size(),0};
                }
            }
        }
        if constexpr(level>=6) {
            // Bound the probe budget for long blocks. Short records benefit
            // from finer sampling and rarely evict a useful older slot.
            if(block.size()>=65536)return find<true,0,(level>=11?level:6)>(history,block,literals,refs,&plan);
        }
        if constexpr(level>=2 && level<6)if(!far)far.reset(new(std::nothrow) Far{});
        return find<true,stride,level>(history,block,literals,refs,&plan);
    }

    // Each preceding page was indexed separately. Positions are still
    // logical byte offsets, so restoration uses the same contiguous history.
    template<Size Unit>
    Match splitPages(std::span<const Bytes> pages,Bytes block,Output literals,Output refs) noexcept {
        static_assert(Unit>=16 && Unit<=0xffffff);
        if(pages.size()>0xffffff/Unit || block.size()!=Unit)return {block.size(),0};
        for(auto page:pages)if(page.size()!=Unit)return {block.size(),0};
        struct Pages {
            std::span<const Bytes> parts;
            Size size() const noexcept {return parts.size()*Unit;}
            Byte operator[](Size i) const noexcept {return parts[i/Unit][i%Unit];}
            Bytes segment(Size i) const noexcept {return parts[i/Unit];}
            Size within(Size i) const noexcept {return i%Unit;}
        };
        return find<false>(Pages{pages},block,literals,refs,nullptr);
    }

private:
    template<bool collect,Size stride=0,unsigned level=0,class History>
    Match find(History history,Bytes block,Output literals,Output refs,RepeatPlan* plan) noexcept {
        static_assert(!stride || (stride>=16 && stride<=1024));
        const Size n=block.size();
        if(n<minimum || n>0xffffff || history.size()>0xffffff ||
           n>0xffffff-history.size() ||
           literals.size()<n)return {n,0};
        const Byte* p=block.data();
        Size pos=0,base=0,used=0,meta=0;
        while(pos+16<=n) {
            const auto window=std::min<Size>(stride?stride:1024,n-pos);
            const Byte* hit=nullptr;
            if constexpr(level==11 || level==12 || level>=14) {
                Size j=0;
#if (defined(__SSE2__) || defined(_M_X64)) && !defined(FW3_AST_SCALAR)
                for(;j+16<=window;j+=16) {
                    auto x=_mm_loadu_si128(reinterpret_cast<const __m128i*>(p+pos+j));
                    auto hits=_mm_or_si128(_mm_cmpeq_epi8(x,_mm_set1_epi8(93)),_mm_cmpeq_epi8(x,_mm_set1_epi8(10)));
                    if constexpr(level==12)hits=_mm_or_si128(hits,_mm_cmpeq_epi8(x,_mm_set1_epi8(-1)));
                    auto mask=unsigned(_mm_movemask_epi8(hits));
                    if(mask){hit=p+pos+j+std::countr_zero(mask);break;}
                }
#endif
                if(!hit)for(;j<window;++j)if(p[pos+j]==93 || p[pos+j]==10 ||
                    (level==12 && p[pos+j]==255)){hit=p+pos+j;break;}
            } else {
                hit=static_cast<const Byte*>(std::memchr(p+pos,level==13?10:0x5d,window));
            }
            const auto k=hit?Size(hit-p):(stride?pos:pos+window);
            if(k+16>n)break;
            if constexpr(stride)pos+=stride;
            // Archive copies still need only 160 bytes. Budgeted scans
            // space dictionary updates farther apart on large inputs.
            else pos=k+(level==15?320:level==16?512:minimum);
            const auto x=word(p+k);
            const auto y=word(p+k+8);
            if constexpr(level>=4) {
                if(x==y && x==0x0101010101010101ull*p[k] && !plan->full()) {
                    Size right=k+16,left=k;
                    while(right+32<=n && equal32(p+right-1,p+right))right+=32;
                    while(right<n && p[right]==p[k])++right;
                    while(left>=base+32 && equal32(p+left-32,p+left-31))left-=32;
                    while(left>base && p[left-1]==p[k])--left;
                    if(right-left>=160) {
                        plan->append(used+left-base,used+left-base+1,right-left-1);
                        pos=std::max(pos,right);
                        continue;
                    }
                }
            }
            const auto h=((x^std::rotl(y,23))*0x9e3779b97f4a7c15ull)>>(64-15);
            auto& slot=positions[h];
            auto at=slot;
            slot=epoch|std::uint32_t(history.size()+k);
            if((at&0xff000000u)!=epoch)continue;
            if constexpr(level>=2 && level<6) {
                if(far) {
                    auto& saved=(*far)[h];
                    if((saved&0xff000000u)!=epoch)saved=at;
                    else {
                        const auto latest=at&0xffffffu,prior=saved&0xffffffu;
                        auto equal=[&](Size offset) {
                            if(offset<history.size() && offset+16>history.size())return false;
                            if(offset>=history.size()+k)return false;
                            auto origin=offset<history.size()?history.data()+offset:p+(offset-history.size());
                            return word(origin)==x && word(origin+8)==y;
                        };
                        if(prior+1024<=history.size()+k && !equal(latest) && equal(prior))at=saved;
                        saved=epoch|latest;
                    }
                }
            }
            const Size from=at&0xffffffu;
            const bool local=from>=history.size();
            const Size index=local?from-history.size():from;
            // Archive copies cannot overlap. Shorter distances can instead
            // become engine sequences, whose decoders support periodic runs.
            if(local ? (x==y || (!collect && index+localMinimum>k)) : index+16>history.size())continue;
            if constexpr(collect) {
                if(local && index+localMinimum>k &&
                   (index<base || index>=k || used+k-base<plan->end() || plan->full()))continue;
            }
            Bytes segment=block;
            Size within=index;
            if(!local) {
                if constexpr(requires {history.segment(index);}) {
                    segment=history.segment(index);
                    within=history.within(index);
                    if(within+16>segment.size())continue;
                } else segment=history;
            }
            auto q=segment.data()+within;
            if(x!=word(q) || y!=word(q+8))continue;
            Size right=16,left=0;
            const bool close=collect && local && index+localMinimum>k;
            const Size maxRight=close?n-k:std::min(n-k,local?k-index:history.size()-from);
            const auto contiguousRight=local?maxRight:std::min(maxRight,segment.size()-within);
            if constexpr(level>=3)
                while(right+32<=contiguousRight && equal32(p+k+right,q+right))right+=32;
            while(right+8<=contiguousRight && word(p+k+right)==word(q+right))right+=8;
            while(right<contiguousRight && p[k+right]==q[right])++right;
            if constexpr(requires {history.segment(index);})
                if(!local && right==contiguousRight)
                    while(right<maxRight && p[k+right]==history[index+right])++right;
            Size maxLeft=std::min(k-base,index);
            if(local && !close)maxLeft=std::min(maxLeft,k-index-right);
            if constexpr(collect)if(close)maxLeft=std::min({maxLeft,index-base,used+k-base-plan->end()});
            const auto contiguousLeft=std::min(maxLeft,within);
            if constexpr(level>=3)
                while(left+32<=contiguousLeft && equal32(p+k-left-32,q-left-32))left+=32;
            while(left+8<=contiguousLeft && word(p+k-left-8)==word(q-left-8))left+=8;
            while(left<contiguousLeft && p[k-left-1]==*(q-left-1))++left;
            if constexpr(requires {history.segment(index);})
                if(!local && left==contiguousLeft)
                    while(left<maxLeft && p[k-left-1]==history[index-left-1])++left;
            if constexpr(collect) {
                if(local && (close || left+right<localMinimum)) {
                    if(index>=base) {
                        const auto back=std::min(left,index-base);
                        plan->append<(level>=3 && level<14?32:64)>(used+index-base-back,used+k-base-back,back+right);
                        if(close && plan->end()==used+n-base)break;
                    }
                    continue;
                }
            }
            if(left+right<(local?localMinimum:minimum))continue;
            if(refs.size()-meta<entry) {
                if constexpr(collect)plan->reset();
                return {n,0};
            }
            const Size prefix=k-left-base;
            if constexpr(collect)plan->truncate<(level>=3 && level<14?32:64)>(used+prefix);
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

public:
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
