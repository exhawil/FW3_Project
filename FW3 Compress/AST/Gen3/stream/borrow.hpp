#pragma once
#include "plan.hpp"
#include <memory>
namespace ast3 {
// References use the order of unique jobs, never the completion order.
constexpr size_t cohort=20;
struct Borrow {
    U back=0,src=0,dst=0,length=0;
};
struct Links {
    static constexpr U limit=16;
    std::array<Borrow,limit> spans{};
    U count=0,length=0;
    uint64_t check=0;
    // The scout visits seeds in order and skips the remainder of a
    // confirmed match. Keep only disjoint spans and leave a Duo residual.
    template<U capacity=4>void offer(Borrow b,U n){
        static_assert(capacity>0 && capacity<=limit);
        U cut=count;
        while(cut && spans[cut-1].dst+spans[cut-1].length>b.dst)--cut;
        U drop=0;
        for(U i=cut;i<count;++i)drop+=spans[i].length;
        if(b.length<=drop)return;
        if(cut==capacity){
            auto low=std::min_element(spans.begin(),spans.begin()+capacity,
                [](auto a,auto b){return a.length<b.length;});
            if(low->length>=b.length || length-low->length+b.length>n-131072)return;
            drop=low->length;
            std::move(low+1,spans.begin()+capacity,low);
            --cut;
        }
        if(length-drop+b.length>n-131072)return;
        spans[cut]=b;count=cut+1;length=length-drop+b.length;
    }
    size_t trailer()const{return count==1?24:12+16*count;}
    void validate(size_t n)const{
        need(count && count<=limit && n<=frame);
        U end=0,sum=0;
        for(U i=0;i<count;++i){
            auto b=spans[i];
            need(b.back && b.back<cohort && b.dst>=end && b.dst<n &&
                 b.length>=4096 && b.length<=n-b.dst);
            end=b.dst+b.length;sum+=b.length;
        }
        need(sum==length && length>=16384 && n-length>=131072);
    }
};
struct Scout {
    std::unique_ptr<U[]> slots;
    static bool structured(View x){
        if(x.size()<262144)return false;
        unsigned zeros=0;
        uint64_t high=0;
        for(U i=0;i<8;++i){
            auto p=x.data()+i*(x.size()-32)/7;
            for(U j=0;j<32;j+=8){
                auto v=key(p+j);
                high|=v;
                zeros+=std::popcount((v-0x0101010101010101ULL)&~v&0x8080808080808080ULL);
            }
        }
        return zeros>=6 && zeros<220 && (high&0x8080808080808080ULL);
    }
    static U landmark(const B* p){
#if defined(__AVX2__) || defined(_M_AVX2)
        auto bytes=_mm256_xor_si256(_mm256_loadu_si256((const __m256i*)p),_mm256_set1_epi8(char(0xa5)));
        auto x=_mm_min_epu8(_mm256_castsi256_si128(bytes),_mm256_extracti128_si256(bytes,1));
        auto m=_mm_min_epu8(x,_mm_srli_epi16(x,8));
        auto z=_mm_minpos_epu16(_mm_and_si128(m,_mm_set1_epi16(255)));
        auto low=_mm_shuffle_epi8(z,_mm_setzero_si128());
        return std::countr_zero(U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(bytes,_mm256_broadcastsi128_si256(low)))));
#else
        U k=0;
        for(U i=1;i<32;++i)if((p[i]^0xa5)<(p[k]^0xa5))k=i;
        return k;
#endif
    }
    // Immutable observed seeds use 17 table bits, 8 tag bits and 5 offset bits.
    // Replace each seed in order with its exact preceding record (or zero)
    // and its own offset. Extension and span selection can then run per job.
    static constexpr U cap=frame/509;
    static_assert(cap<(1u<<14) && cohort<32);
    static void commit(auto jobs){
        // Match the sequential early stop. Without an early hit, discard
        // speculative later spans. An empty cohort cannot export its table.
        bool found=false;size_t examined=0;
        for(auto& j:jobs)if(structured(j.raw)){
            if(!found && examined>=std::max<size_t>(3,(jobs.size()+2)/3))j.borrow={};
            ++examined;
            if(j.borrow.length)found=true;
        }
    }
    void resolve(auto jobs,U* rows){
        need(jobs.size()<=cohort && rows);
        slots=std::make_unique<U[]>(1u<<17);
        for(U id=0;id<jobs.size();++id){
            auto x=jobs[id].raw;
            need(x.size()<=frame);
            if(!structured(x))continue;
            auto row=rows+id*cap;
            for(U k=0;(k+1)*509+46<=x.size();++k){
                U code=row[k],dx=code&31,tag=(code<<19)&0xff000000u;
                auto& cell=slots[code>>13];
                U old=cell;
                cell=tag|((id+1)<<19)|(k<<5)|dx;
                row[k]=((old^tag)>>24 || !old || ((old>>19)&31)>id)?0:((old&0xffffffu)|(dx<<24));
            }
        }
    }
    static void prime(View x,U lane,U* row){
        need(lane<cohort && x.size()<=frame && row);
        constexpr U step=509,jump=step*40503u>>16;
        U slope=(lane+1)*jump%step;
        auto at=[&](U k){return k*step+k*slope%step;};
        auto p=x.data();
        for(U k=0;(k+1)*step+46<=x.size();++k){
            constexpr U d=8;
            if((k+d+1)*step+64<=x.size()){
                auto q=(const char*)p+at(k+d);
                _mm_prefetch(q,_MM_HINT_T0);
                _mm_prefetch(q+64,_MM_HINT_T0);
            }
            U i=at(k),dx=landmark(p+i);
            auto h=key(p+i+dx)*0x9e3779b185ebca87ULL;
            row[k]=U(h>>47)<<13 | ((U(h)>>19)&0x1fe0) | dx;
        }
    }
    template<U step,bool selective=false,bool witness=false,bool multi=false,bool local=false,
             U capacity=4,U minimum=16384,bool cached=false> void scan(auto jobs,auto publish,const U* rows=nullptr,U single=0){
        constexpr U shift=local?5:0,cells=1u<<17,div=1u<<14,mask=(1u<<(19+shift))-1;
        static_assert(frame/step<div);
        need(jobs.size()<=cohort);
        if constexpr(cached)need(rows && single<jobs.size() && jobs[single].raw.size()<=frame);
        bool ready=false;
        bool found=false;
        size_t examined=0;
        for(U id=cached?single:0;id<(cached?single+1:jobs.size());++id){
            if(id)publish(id);
            auto& job=jobs[id];
            job.borrow={};
            auto x=job.raw;
            if(!structured(x))continue;
            if constexpr(selective && !cached){
                // Stop spending a full dictionary pass on a cohort with
                // no useful hits in its first third. Remaining decisions
                // were initialized to "independent" before dispatch.
                if(!found && examined>=std::max<size_t>(3,(jobs.size()+2)/3))break;
                ++examined;
            }
            if constexpr(!cached)if(!ready){
                if(!slots)slots=std::make_unique_for_overwrite<U[]>(cells);
                std::fill_n(slots.get(),cells,0u);
                ready=true;
            }
            // A distinct slope per frame over a prime stripe width.
            // For any pair, even a non-aligned shift can yield equal seeds.
            auto at=[](U stripe,U lane){
                constexpr U jump=local?(step*40503u>>16):1;
                return stripe*step+(stripe*((lane+1)*jump%step))%step;
            };
            auto p=x.data();
            U end=0,attempts=0,waste=0,compared=0;
            for(U k=0;(k+1)*step+(local?46:15)<=x.size();++k){
                U i=0,old=0;uint64_t bits;
                if constexpr(cached){
                    static_assert(local && step==509);
                    old=rows[id*cap+k];
                    if(!old)continue;
                    i=at(k,id)+(old>>24);
                    if(i<end)continue;
                    if(waste>=524288 || compared>=2*x.size())break;
                    bits=key(p+i);
                }else{
                    if((k+17)*step<=x.size())_mm_prefetch((const char*)(p+at(k+16,id)),_MM_HINT_T0);
                    i=at(k,id);U dx=0;
                    if constexpr(local){dx=landmark(p+i);i+=dx;}
                    bits=key(p+i);auto h=bits*0x9e3779b185ebca87ULL;
                    auto& slot=slots[h>>47];old=slot;
                    U tag=U(h)&~mask;
                    slot=tag|(((id+1)*div+k)<<shift)|dx;
                    if(((old^tag)&~mask) || !old || i<end ||
                       (local && (waste>=524288 || compared>=2*x.size())))continue;
                }
                U lane=((old&mask)>>shift)/div-1;
                if(lane>=id)continue;
                auto y=jobs[lane].raw;
                U j=at((old>>shift)%div,lane);
                auto q=y.data();
                if constexpr(local)j+=old&31;
                if(key(q+j)!=bits || bits==key(p+i+1) || key(p+i+8)!=key(q+j+8))continue;
                if constexpr(witness){
                    // One side of a qualifying span has at least this
                    // much space, including the eight-byte witness.
                    constexpr U delta=(multi?minimum/2:32768)-8;
                    auto agrees=[](const B* a,const B* b){
                        if(key(a)!=key(b))return false;
                        if constexpr(local){
                            constexpr U d=16384/minimum;
                            if(key(a+257/d)!=key(b+257/d) || key(a+2311/d)!=key(b+2311/d) ||
                               key(a+6971/d)!=key(b+6971/d))return false;
                        }
                        return key(a+delta)==key(b+delta);
                    };
                    if(!(i>=delta && j>=delta && agrees(p+i-delta,q+j-delta)) &&
                       !(i+delta+8<=x.size() && j+delta+8<=y.size() && agrees(p+i,q+j)))continue;
                }
                if constexpr(!local){if(++attempts>128)break;}
                U before=0,after=16,limit=U(std::min(x.size()-i,y.size()-j));
#if defined(__AVX2__) || defined(_M_AVX2)
                if constexpr(local){
                    auto equal=[](const B* a,const B* b){
                        auto va=_mm256_loadu_si256((const __m256i*)a);
                        auto vb=_mm256_loadu_si256((const __m256i*)b);
                        return U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(va,vb)));
                    };
                    while(before+32<=std::min(i,j)){
                        U diff=~equal(p+i-before-32,q+j-before-32);
                        before+=std::countl_zero(diff);
                        if(diff)break;
                    }
                    while(after+32<=limit){
                        U diff=~equal(p+i+after,q+j+after);
                        after+=std::countr_zero(diff);
                        if(diff)break;
                    }
                }
#endif
                while(before+8<=std::min(i,j) && key(p+i-before-8)==key(q+j-before-8))before+=8;
                while(before<std::min(i,j) && p[i-before-1]==q[j-before-1])++before;
                while(after+8<=limit && key(p+i+after)==key(q+j+after))after+=8;
                while(after<limit && p[i+after]==q[j+after])++after;
                end=i+after;
                U len=std::min(U(x.size()-131072),before+after);
                if constexpr(local){
                    compared+=before+after+64;
                    if(len<minimum)waste+=len+64;
                }
                Borrow b{id-lane,j-before,i-before,len};
                if constexpr(multi){
                    if(len>=minimum)job.borrow.template offer<capacity>(b,U(x.size()));
                }else if(len>=65536 && len>job.borrow.length){
                    job.borrow.spans[0]=b;job.borrow.count=1;job.borrow.length=len;
                }
                if(job.borrow.length>=4*minimum)found=true;
            }
            if(job.borrow.length<4*minimum)job.borrow={};
        }
    }
};
}
