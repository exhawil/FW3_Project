#pragma once
#include "content_order.hpp"
#include "record_plan.hpp"
#include <bit>
#include <cstring>
#if (defined(__SSE2__) || defined(_M_X64)) && !defined(FW3_AST_SCALAR)
#include <emmintrin.h>
#endif

namespace fw3::ast {
struct BodyPlan {
    std::vector<std::size_t> order,ends;
    std::vector<PreparedBlock> first;
    std::vector<std::uint64_t> restoreCost;
    std::size_t probes{},links{},skipped{};
    std::size_t detailed{},screened{};
};
namespace body {
using Id=std::size_t;
struct Slot { std::uint32_t id,pos; };
inline std::uint64_t word(const Byte* p) noexcept {
    std::uint64_t x;
    std::memcpy(&x,p,8);
    if constexpr(std::endian::native==std::endian::little)return x;
    x=0;
    for(unsigned k=0;k<8;++k)x|=std::uint64_t(p[k])<<(k*8);
    return x;
}
struct Chain {
    Id root,tail,next,count,bytes;
};
// A dispersed sample with most of the 32 buckets occupied seldom repays a
// deeper dictionary search. This only gates probes, never selects Store.
inline bool dispersed(Bytes data) noexcept {
    std::uint32_t mask=0;
    for(Id k=1;k<=3;++k) {
        auto p=data.data()+(data.size()/4)*k;
        for(unsigned i=0;i<16;++i)mask|=1u<<(p[i]&31);
    }
    return std::popcount(mask)>=26;
}
inline Id anchor(const Byte* p,bool simd) noexcept {
#if (defined(__SSE2__) || defined(_M_X64)) && !defined(FW3_AST_SCALAR)
    if(simd) {
        const auto mask=_mm_set1_epi8(15),target=_mm_set1_epi8(13);
        for(Id i=0;i<64;i+=16) {
            auto x=_mm_loadu_si128(reinterpret_cast<const __m128i*>(p+i));
            auto hits=unsigned(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_and_si128(x,mask),target)));
            if(hits)return i+std::countr_zero(hits);
        }
        return 64;
    }
#else
    (void)simd;
#endif
    for(Id i=0;i<64;++i)if((p[i]&15)==13)return i;
    return 64;
}
// Each signature spans 136 bytes. Agreeing samples only authorize deeper
// inspection. Both endpoints must be nonuniform to ignore padding runs.
struct Screen {
    static constexpr unsigned width=4;
    std::uint64_t keys[width]{};
    using Anchors=std::array<Byte,width>;
    void collect(Bytes data,Id limit,Anchors* saved=nullptr) noexcept {
        Id n=data.size();
        if(n<384 || independentRecord(n,limit))return;
        Id step=(n-96)/5;
        Id starts[width]={256,1024,step*2,step*3};
        for(unsigned i=0;i<width;++i) {
            if(starts[i]>n-96)continue;
            if(!saved && starts[i]>n-200)continue;
            auto p=data.data()+starts[i];
            Id at=anchor(p,true);
            if(saved)(*saved)[i]=Byte(at);
            if(starts[i]>n-200)continue;
            if(at==64)at=0;
            auto a=word(p+at),b=word(p+at+128);
            if(std::uint32_t(a)==std::uint32_t(a>>32) || std::uint32_t(b)==std::uint32_t(b>>32))continue;
            keys[i]=((a*0x9e3779b97f4a7c15ull)^std::rotl(b,27))*0xbf58476d1ce4e5b9ull;
        }
    }
};
inline std::vector<Byte> candidates(const std::vector<Screen>& samples) {
    std::vector<Byte> selected(samples.size());
    std::vector<Slot> table(std::bit_ceil(std::clamp<Id>(samples.size(),64,32768))*4);
    for(Id i=0;i<samples.size();++i)for(unsigned k=0;k<Screen::width;++k) {
        auto key=samples[i].keys[k];
        if(!key)continue;
        auto index=(key^(key>>32))&(table.size()-1);
        for(unsigned attempt=0;attempt<4;++attempt) {
            auto& slot=table[(index+attempt)&(table.size()-1)];
            if(slot.id && samples[slot.id-1].keys[slot.pos]!=key && attempt<3)continue;
            if(slot.id && slot.id!=i+1 && samples[slot.id-1].keys[slot.pos]==key)
                selected[slot.id-1]=selected[i]=1;
            slot={std::uint32_t(i+1),k};
            break;
        }
    }
    return selected;
}
// Estimate reusable bytes around a hit without extending across a whole file.
// A command needs at least 160 contiguous bytes and costs nine bytes.
inline unsigned credit(Bytes a,Id i,Bytes b,Id j,Id* back=nullptr) noexcept {
    auto right=std::min({a.size()-i,b.size()-j,Id(512)});
    auto left=std::min({i,j,Id(512)});
    Id r=8,l=0;
    while(r+32<=right && !std::memcmp(a.data()+i+r,b.data()+j+r,32))r+=32;
    while(l+32<=left && !std::memcmp(a.data()+i-l-32,b.data()+j-l-32,32))l+=32;
    if(back)*back=l;
    return r+l>=160?unsigned(r+l-9):0;
}
// Price only verified spans. Repeated padding and short periods would
// already cost very little to encode without a shared history.
inline unsigned estimate(Bytes span) noexcept {
    if(span.size()<64)return 0;
    auto p=span.data()+(span.size()-64)/2;
    std::uint64_t mask=0;
    for(unsigned i=0;i<64;++i)mask|=1ull<<(p[i]&63);
    unsigned spread=std::popcount(mask);
    if(spread<3 || !std::memcmp(p,p+16,48))return 0;
    auto cost=unsigned(span.size()*std::min(40u,spread)/40);
    return cost>9?cost-9:0;
}
}
// Stages are for ablation in the research harness only. Never use fingerprints
// to recover data, elide a record or authorize an archive reference.
template<class Input,class Observe=std::nullptr_t>
BodyPlan planBodies(std::size_t count,Input input,std::size_t bytes,std::size_t files,
                    unsigned stage=11,std::size_t workers=1,std::size_t blockLimit=0,Observe observe=nullptr) {
    using namespace body;
    if(count>UINT32_MAX || bytes>UINT32_MAX || !bytes || !files)
        throw std::invalid_argument("body plan limits");
    BodyPlan plan;
    std::vector<Kind> kinds(count);
    std::vector<Byte> selected;
    std::vector<Screen::Anchors> anchors;
    std::vector<Id> ranked;
    if(stage>=9) {
        std::vector<Screen> samples(count);
        if(stage>=10 && blockLimit && blockLimit<=UINT32_MAX) {
            plan.first.resize(count);
            anchors.resize(count);
        }
        ranked=contentOrder(count,input,kinds,workers,[&](Id i,Bytes data){
            if(stage==10 && !plan.first.empty())plan.first[i].collectRepeats=false;
            samples[i].collect(data,bytes,anchors.empty()?nullptr:&anchors[i]);
        },plan.first,blockLimit);
        selected=candidates(samples);
        if(stage<14 && std::find(selected.begin(),selected.end(),Byte(1))==selected.end()) {
            // No shared signatures. Keep the original content order and
            // equal-length runs without allocating the 512 KiB dictionary.
            std::vector<std::uint64_t> small;
            for(auto i:ranked) {
                auto n=input(i).size();
                if(n>bytes)throw std::length_error("body record");
                if(independentRecord(n,bytes)) {
                    plan.order.push_back(i);
                    plan.ends.push_back(plan.order.size());
                } else {
                    small.push_back(n);
                    plan.screened+=n>=160;
                }
            }
            auto large=plan.order.size();
            for(auto i:ranked)if(!independentRecord(input(i).size(),bytes))plan.order.push_back(i);
            for(auto end:historyEnds(small,bytes,files))plan.ends.push_back(large+end);
            return plan;
        }
    } else ranked=contentOrder(count,input,kinds,workers);
    std::vector<Slot> dict(1u<<16);
    std::vector<Chain> chain(count);
    std::vector<unsigned> votes(count);
    std::vector<Id> touched;
    struct Link {Id prev,id;unsigned score;};
    std::vector<Link> links;
    if(stage>=17)links.reserve(count);
    for(Id rank=0;rank<count;++rank) {
        auto id=ranked[rank];
#if (defined(__SSE2__) || defined(_M_X64)) && !defined(FW3_AST_SCALAR)
        if(stage>=6 && count-rank>4 && (stage<9 || selected[ranked[rank+4]])) {
            Bytes next=input(ranked[rank+4]);
            if(next.size()>=160 && !independentRecord(next.size(),bytes)) {
                auto p=reinterpret_cast<const char*>(next.data());
                _mm_prefetch(p,_MM_HINT_T0);
                _mm_prefetch(p+next.size()-8,_MM_HINT_T0);
                for(unsigned k=1;k<8;++k)_mm_prefetch(p+(next.size()/8)*k,_MM_HINT_T0);
            }
        }
#endif
        const Bytes data=input(id);
        const Id n=data.size();
        if(n>bytes)throw std::length_error("body record");
        chain[id]={id,id,count,1,n};
        if(n<160 || independentRecord(n,bytes))continue;
        const bool extra=stage>=12 && n>=8192;
        if(stage>=9 && !selected[id] && !extra){++plan.screened;continue;}
        ++plan.detailed;
        auto probe=[&](Id pos,bool body=false) {
            ++plan.probes;
            auto x=word(data.data()+pos);
            if(std::uint32_t(x)==std::uint32_t(x>>32))return false;
            auto& slot=dict[(x*0x9e3779b97f4a7c15ull)>>48];
            auto old=slot;
            slot={std::uint32_t(id+1),std::uint32_t(pos)};
            if(!old.id || old.id==id+1)return false;
            auto prev=old.id-1;
            const Bytes other=input(prev);
            if(word(other.data()+old.pos)!=x)return false;
            if(body && (other.size()-old.pos<32 ||
                std::memcmp(data.data()+pos,other.data()+old.pos,32)))return false;
            auto weight=body?4u:1u;
            if(stage>=5 && body) {
                Id back=0;
                auto gain=credit(data,pos,other,old.pos,&back);
                // Discount the cost of moving a file away from its peers.
                if(gain<256)return false;
                if(stage>=18) {
                    const auto start=pos-back;
                    auto net=estimate(data.subspan(start,gain+9));
                    if constexpr(!std::is_same_v<Observe,std::nullptr_t>)
                        observe(id,prev,start,old.pos-back,gain,net);
                    gain=stage==18?(gain+net)/2:net;
                }
                weight=2+gain/128;
            }
            if(!votes[prev])touched.push_back(prev);
            votes[prev]+=weight;
            return true;
        };
        if(extra) {
            probe(n-512,true);
            if(stage<15)probe(n-4096,true);
            probe(4096,true);
            if(stage>=15 && kinds[id]==Kind::text) {
                // A body sample beyond the common prologue. Keep the
                // tail vote independent of line endings and file length.
                probe(512,true);
            } else if(stage>=14) {
                if(stage!=16)probe(n-1024,true);
                probe(128,true);
                if(stage>=15)probe(1024,true);
            }
        }
        if(stage<9 || selected[id]) {
            probe(0);
            bool tail=probe(n-8);
            // Preserve boundary probes for dense files, including exact duplicates.
            bool skip=stage>=2 && !tail && (kinds[id]==Kind::dense || dispersed(data));
            plan.skipped+=skip;
            if(!skip) {
                unsigned misses=0;
                for(unsigned k=1;k<8;k+=stage>=3?1+(misses/3):1) {
                    if(probe((n/8)*k))misses=0;
                    else ++misses;
                }
            }
            if(stage>=4 && n>=384) {
                // Align on content within the band so inserted bytes and changed
                // headers need not invalidate all samples. Keep dense sentinels.
                // Use common probe locations across density classes in the
                // combined plan. A changed header can change the density verdict.
                unsigned bands=skip && stage<8?2:4;
                for(unsigned k=0;k<bands;++k) {
                    auto start=((n-96)/(bands+1))*(k+1);
                    auto at=!anchors.empty() && (k==1 || k==2)?anchors[id][k+1]:anchor(data.data()+start,stage>=6);
                    if(at<64)probe(start+at,true);
                }
                if(!skip)for(Id start=256;start<=n-96 && start<=65536;start*=4) {
                    auto at=!anchors.empty() && start<=1024?anchors[id][start==1024]:anchor(data.data()+start,stage>=6);
                    if(at<64)probe(start+at,true);
                }
            }
        }
        Id best=count;
        unsigned score=1;
        for(auto prev:touched) {
            if(stage>=17) {
                if(votes[prev]>1)links.push_back({prev,id,votes[prev]});
                votes[prev]=0;
                continue;
            }
            auto root=chain[prev].root;
            auto& group=chain[root];
            if(votes[prev]>score && group.count<files && group.bytes<=bytes-n) {
                best=root;
                score=votes[prev];
            }
            votes[prev]=0;
        }
        touched.clear();
        if(best!=count) {
            auto& group=chain[best];
            chain[group.tail].next=id;
            chain[id].root=best;
            group.tail=id;
            group.bytes+=n;
            ++group.count;
            ++plan.links;
        }
    }
    if(stage>=17) {
        // Prefer strong pairs before filling the window with weak links.
        // Keep the source chain first. Each chain has at most 'files' nodes.
        std::stable_sort(links.begin(),links.end(),[](auto a,auto b){return a.score>b.score;});
        for(auto link:links) {
            auto a=chain[link.prev].root,b=chain[link.id].root;
            if(a==b)continue;
            auto& left=chain[a];
            auto& right=chain[b];
            if(left.bytes>bytes-right.bytes || left.count>files-right.count)continue;
            for(auto i=b;i!=count;i=chain[i].next)chain[i].root=a;
            chain[left.tail].next=b;
            left.tail=right.tail;
            left.count+=right.count;
            left.bytes+=right.bytes;
            ++plan.links;
        }
    }
    auto& ids=plan.order;
    ids.reserve(count);
    for(auto id:ranked)if(independentRecord(input(id).size(),bytes)) {
        ids.push_back(id);
        plan.ends.push_back(ids.size());
    }
    auto large=ids.size();
    std::vector<std::uint64_t> sizes;
    Id used=0;
    for(auto root:ranked)if(chain[root].root==root && !independentRecord(input(root).size(),bytes)) {
        if(stage>=5) {
            auto prev=plan.ends.empty()?0:plan.ends.back();
            if(chain[root].bytes>bytes-used || chain[root].count>files-(ids.size()-prev)) {
                plan.ends.push_back(ids.size());
                used=0;
            }
            used+=chain[root].bytes;
        }
        for(auto id=root;id!=count;id=chain[id].next) {
            ids.push_back(id);
            if(stage<5)sizes.push_back(input(id).size());
        }
    }
    if(stage<5) {
        for(auto end:historyEnds(sizes,bytes,files))plan.ends.push_back(large+end);
    } else if(ids.size()>large)plan.ends.push_back(ids.size());
    if(stage>=7) {
        // Relative work, not time. A copy primarily touches memory, filtered
        // data has a second pass. No hints are needed to decode a frame.
        Id pos=0;
        for(auto end:plan.ends) {
            std::uint64_t cost=0;
            while(pos<end) {
                auto id=ids[pos++];
                auto kind=kinds[id];
                unsigned weight=kind==Kind::dense?1:
                    kind==Kind::repetitive || kind==Kind::tiny?2:
                    kind==Kind::numeric || kind==Kind::pixels || kind==Kind::audio?5:4;
                cost+=4096+std::uint64_t(input(id).size())*weight;
            }
            plan.restoreCost.push_back(cost);
        }
    }
    return plan;
}
}
