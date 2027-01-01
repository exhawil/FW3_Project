#pragma once
// Private profile 42 encoder. Preserve the installed 151/244 record layout.
#include "engine.hpp"
namespace ast3::sparse {
using Input=View;
using Output=Out;
using Byte=B;
constexpr size_t limit=frame;
inline void expect(bool ok){need(ok);}
#include "../experiments/ast-research/islands.hpp"
#define RESEARCH_CLUSTER
#define RESEARCH_GAP_FIXED
#include "../experiments/ast-research/flat.hpp"
#undef RESEARCH_GAP_FIXED
#undef RESEARCH_CLUSTER
inline U starts(const B* p,size_t distance){
    auto a=_mm256_loadu_si256((const __m256i*)p);
    auto b=_mm256_loadu_si256((const __m256i*)(p-distance));
    U v=U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,b)));
    v&=v>>1;
    v&=v>>2;
    return v&(v>>4)&(v>>8);
}
struct Span{size_t start,end;};
template<unsigned mode>
inline U landmarks(const B* p){
    auto read=[&](size_t k){return _mm256_loadu_si256((const __m256i*)(p+k));};
    auto a=read(0);
    auto hits=_mm256_or_si256(_mm256_cmpeq_epi8(a,_mm256_setzero_si256()),_mm256_cmpeq_epi8(a,read(4)));
    if constexpr(mode&16)hits=_mm256_or_si256(hits,_mm256_cmpeq_epi8(a,read(1)));
    if constexpr(mode&64){
        auto eq=_mm256_cmpeq_epi8(a,read(1));
        hits=_mm256_or_si256(hits,_mm256_and_si256(eq,_mm256_cmpeq_epi8(a,read(2))));
    }
    return U(_mm256_movemask_epi8(hits));
}
template<unsigned mode>
inline size_t parse(View s,Out dst,U* table,uint64_t& digest){
    flat::GapCopy<false,true,2048> copy{s};
    std::fill_n(table,flat::entries,0u);
    size_t anchor=0,used=3,count=0,previous=0;
    const B* base=s.data();
    auto emit=[&](size_t first,size_t end,size_t distance){
        auto gap=first-anchor;
        used+=islands::mini::write<4>(dst.data()+used,gap,end-first,distance,previous);
        previous=distance;
        if(gap)copy(dst.data()+used,base+anchor,gap);
        used+=gap;++count;anchor=end;
    };
    auto resume=[&](size_t stop){
        if(!previous)return;
        while(stop-anchor>=12 && s.size()-anchor>=32){
            size_t offset=anchor;
            auto m=starts(base+offset,previous);
            if constexpr(mode&4){
                if(!m && stop-anchor>=52){
                    offset+=20;m=starts(base+offset,previous);
                }
            }
            if(!m)break;
            auto a=offset+std::countr_zero(m);
            if(a+12>stop)break;
            auto n=islands::rightMatch(base+a,base+a-previous,stop-a);
            emit(a,a+n,previous);
        }
    };
    size_t i=0;
    while(i+39<=s.size()){
        if constexpr(mode&32){
            while(i+71<=s.size()){
                auto a=landmarks<mode>(base+i);
                auto b=landmarks<mode>(base+i+32);
                auto hits=std::popcount(a)+std::popcount(b);
                if(hits>=4)break;
                i+=64;
            }
            if(i+39>s.size())break;
        }
        auto filtered=[&](const B* p)->U{
            U m=landmarks<mode>(p);
            return std::popcount(m)<3?0u:m;
        };
        using Ballot=std::conditional_t<(mode&128)!=0,uint64_t,U>;
        Ballot bits=filtered(base+i);
        size_t step=32;
        if constexpr(mode&128){
            if(i+71<=s.size()){
                bits|=uint64_t(filtered(base+i+32))<<32;
                step=64;
            }
        }
        while(bits){
            auto pos=i+std::countr_zero(bits);
            bits&=bits-1;
            auto p=base+pos;
            auto word=islands::word(p),h=word*uint64_t(0x9e3779b185ebca87ULL);
            auto& cell=table[h>>50];
            U old=cell,tag=U(h>>9)&0xffc00000u;
            cell=tag|U(pos+1);
            if(!old || (old&0xffc00000u)!=tag)continue;
            size_t prev=(old&0x3fffffu)-1;
            auto q=base+prev;
            if(word!=islands::word(q))continue;
            auto back=islands::leftMatch(p,q,std::min(prev,pos-anchor));
            auto forward=islands::rightMatch(p,q,s.size()-pos);
            if(back+forward<12)continue;
            auto distance=pos-prev,first=pos-back;
            if constexpr(mode&8)resume(first);
            if constexpr(mode&2){
                Span pending[4];U n=0;
                size_t end=first,left=std::max(anchor,distance);
                while(end-left>=12 && end>=distance+32 && n<4){
                    auto m=starts(base+end-32,distance);
                    if(!m)break;
                    size_t tail=end-32+(31-std::countl_zero(m))+12;
                    if(tail<left+12)break;
                    auto a=base+tail;
                    size_t len=islands::leftMatch(a,a-distance,tail-left);
                    end=tail-len;
                    pending[n++]={end,tail};
                }
                while(n){auto z=pending[--n];emit(z.start,z.end,distance);}
            }
            emit(first,pos+forward,distance);
            if constexpr(mode&1)resume(s.size());
            if constexpr(mode&128){
                if(anchor>=i+32 && pos<i+32){step=32;break;}
            }
            if(anchor>=i+step)break;
            bits&=Ballot(~Ballot(0)<<unsigned(anchor-i));
        }
        i=std::max(i+step,anchor);
    }
    if constexpr(mode&8)resume(s.size());
    islands::put(dst.data(),count);
    if(anchor<s.size())copy(dst.data()+used,base+anchor,s.size()-anchor);
    digest=copy.finish();
    return used+s.size()-anchor;
}
template<unsigned mode>
inline size_t encode(View s,Out dst,std::vector<U>& table,bool parallel,bool defer=false,Out predicted={},const B** landed=nullptr){
    need(s.size()>=131072 && s.size()<=frame && dst.size()>=s.size()+13);
    if(table.size()<flat::entries)table.resize(flat::entries);
    std::fill_n(table.data(),flat::entries,0u);
    dst[0]=151;dst[9]=139;
    uint64_t digest=0;
    size_t n=3+s.size();
    if(!predicted.empty()){
        need(defer && landed && predicted.size()==s.size());
        if(flat::transfer<true,2>(s,predicted.data(),digest,{table.data(),s.data()})){
            *landed=predicted.data();
            islands::put(dst.data()+10,0);
        }else{
            n=parse<mode>(s,dst.subspan(10),table.data(),digest);
            if(islands::get(dst.data()+10))dst[9]=244;
        }
    }else if(defer ? flat::transfer<true,4>(s,dst.data()+13,digest,{table.data(),s.data()})
             : flat::dispatch<true>(parallel?210:211,s,dst.data()+13,digest,{table.data(),s.data()}))
        islands::put(dst.data()+10,0);
    else{
        n=parse<mode>(s,dst.subspan(10),table.data(),digest);
        if(islands::get(dst.data()+10))dst[9]=244;
    }
    ast3::put(dst.data()+1,digest);
    return n+10;
}
}
