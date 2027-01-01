#pragma once
#include "dispatch.hpp"
#include "resident_order.hpp"
#include "../../src/ast-scheduling/scheduler.hpp"
#include "file.hpp"
#include <array>
#include <memory>
#include <new>
#include <optional>
#include <cstring>
#include <numeric>
#include <type_traits>
#include <unordered_map>

namespace fw3::ast::io {
using Data=std::span<std::uint8_t>;
using View=std::span<const std::uint8_t>;

struct Record {
    std::uint64_t offset;
    std::uint32_t stored,original;
    std::uint64_t digest;
};
struct Limits {
    std::size_t raw,packed,workspace,budget;
    std::size_t group=1;
    std::size_t lane() const {
        if(!group || group>1024 || raw>UINT32_MAX || packed>UINT32_MAX || packed<raw ||
           raw>budget || packed>budget-raw || workspace>budget-raw-packed)
            throw std::invalid_argument("AST buffer limits");
        return raw+packed+workspace;
    }
};

// Buffers are reused across files, without filling unused capacity with zeros.
struct Buffers {
    std::unique_ptr<std::uint8_t[]> bytes;
    Data raw,packed;
    std::span<const View> borrowed{};
    explicit Buffers(Limits l):bytes(std::make_unique_for_overwrite<std::uint8_t[]>(l.raw+l.packed)),
        raw(bytes.get(),l.raw),packed(bytes.get()+l.raw,l.packed) {}
};

// Views passed as resident sources must remain immutable until all workers
// have joined. A reader can also provide bounded copies for history windows.
struct MemoryInput {
    View data;
    auto size() const {return data.size();}
    View slice(std::uint64_t pos,std::size_t n) const {
        if(pos>size() || n>size()-pos)throw std::length_error("short AST input");
        return data.subspan(std::size_t(pos),n);
    }
    void read(std::uint64_t pos,Data dst) const {
        auto src=slice(pos,dst.size());
        if(!dst.empty())std::memcpy(dst.data(),src.data(),dst.size());
    }
    void close() const {}
};

// The caller owns this fixed buffer until collect returns. It must not
// overlap any input. Each worker writes only its own reserved range.
// Only the returned archive length is valid. Spare capacity may be scratch.
struct MemoryOutput {
    Data data;
    void write(std::uint64_t pos,View src) const {
        if(pos>data.size() || src.size()>data.size()-pos)
            throw std::length_error("AST output buffer exhausted");
        if(!src.empty())std::memcpy(data.data()+pos,src.data(),src.size());
    }
};

struct PayloadViews {
    // Only immutable source slices may outlive piece(). Offsets are relative
    // to the record. A split frame has no header until the final write.
    struct Part {
        std::size_t offset,bytes,prefix;
        unsigned first,count;
        bool (*publish)(Data,std::span<const View>) noexcept;
    };
    std::array<Part,8> parts;
    std::array<View,32> runs;
    unsigned used=0,taken=0;
    bool add(std::size_t offset,std::size_t bytes,std::size_t prefix,std::span<const View> source,
             decltype(Part::publish) publish) noexcept {
        if(!publish || source.empty() || used==parts.size() || source.size()>runs.size()-taken)return false;
        if(prefix>bytes)return false;
        parts[used++]={offset,bytes,prefix,taken,unsigned(source.size()),publish};
        for(auto part:source)runs[taken++]=part;
        return true;
    }
};

struct Piece {std::size_t file;std::uint64_t position;std::uint32_t length;};

inline std::vector<Piece> planPieces(std::span<const std::uint64_t> large,std::size_t raw,
                                     std::size_t count) {
    std::vector<Piece> result;
    if(large.size()>count)throw std::runtime_error("invalid large file count");
    for(std::size_t i=0;i<large.size();++i) {
        if(!raw || raw>UINT32_MAX || !large[i] || (large[i]-1)/raw>=count-result.size())
            throw std::runtime_error("invalid large file size");
        for(std::uint64_t at=0;at<large[i];) {
            auto n=std::min<std::uint64_t>(raw,large[i]-at);
            result.push_back({i,at,std::uint32_t(n)});
            at+=n;
        }
    }
    return result;
}

// Same-position records of consecutive equal-length files. At most eight
// outputs can share a payload, and no shared record can depend on history.
struct Stripe {std::size_t first,stride,count;};
// Let the initial workers see different files before a long, dense file
// can keep the launcher asleep. Move only whole independent stripes.
inline void spreadStarts(std::span<Stripe> batches,std::span<const Piece> pieces) {
    std::size_t next=0;
    for(std::size_t i=0;i<batches.size() && next<Ramp::initial;++i) {
        if(pieces[batches[i].first].position)continue;
        std::swap(batches[next++],batches[i]);
    }
}
// Only the unclaimed suffix can move. Each worker crosses the same once
// flag before looking up a ticket there. Late samples never delay a worker.
class StripePriority {
    std::atomic<bool> denseFirst{false};
    std::atomic<std::size_t> searchFile{SIZE_MAX};
    std::once_flag settled;
public:
    // The first four stripes provide the launcher's samples. Only after
    // expansion, give long serial comparisons a head start. Do not split
    // a replica chain or change the write-heavy four-lane schedule.
    void promoteLong(std::span<Stripe> batches,std::span<const Piece> pieces,
                     std::size_t raw,const Ramp& ramp) {
        std::call_once(settled,[&] {
            if(ramp.pending())return;
            auto dst=std::size_t(Ramp::initial);
            for(auto i=dst;i<batches.size();++i) {
                const auto stripe=batches[i];
                // Pulling the head of every replica chain forward could
                // leave thousands of inputs open until their short tails.
                if(pieces[stripe.first].file>=64)break;
                if(std::uint64_t(stripe.count)*pieces[stripe.first].length<=2ull*raw)continue;
                std::swap(batches[dst++],batches[i]);
            }
        });
    }
    void sample(std::size_t file,bool dense) noexcept {
        if(!file)denseFirst.store(dense,std::memory_order_relaxed);
        else if(!dense) {
            auto none=std::size_t(SIZE_MAX);
            searchFile.compare_exchange_strong(none,file,std::memory_order_relaxed);
        }
    }
    void arrange(std::span<Stripe> batches,std::span<const Piece> pieces) {
        std::call_once(settled,[&] {
            if(!denseFirst.load(std::memory_order_relaxed))return;
            const auto file=searchFile.load(std::memory_order_relaxed);
            if(file==SIZE_MAX)return;
            auto rest=batches.subspan(Ramp::initial);
            auto belongs=[&](Stripe s){return pieces[s.first].file==file;};
            auto first=std::find_if(rest.begin(),rest.end(),belongs);
            if(first==rest.begin())return;
            // Keep part of the wave on near-literal data so writes can
            // overlap with expensive searches. Never move a partial stripe.
            for(std::size_t i=0;i<2*Ramp::initial && first!=rest.end() && belongs(*first);++i,++first)
                std::swap(rest[i],*first);
        });
    }
};
template<class Split>
inline std::vector<Stripe> stripes(std::span<const std::uint64_t> sizes,std::size_t raw,Split split) {
    std::vector<Stripe> result;
    std::size_t first=0;
    for(std::size_t i=0;i<sizes.size();) {
        auto n=std::size_t(1+(sizes[i]-1)/raw);
        std::size_t count=1;
        while(count<8 && i+count<sizes.size() && sizes[i+count]==sizes[i])++count;
        for(std::size_t j=0;j<n;++j) {
            std::size_t begin=0;
            for(std::size_t k=1;k<count;++k) {
                const auto next=first+j+k*n;
                if(split(next-n,next)) {
                    result.push_back({first+j+begin*n,n,k-begin});
                    begin=k;
                }
            }
            result.push_back({first+j+begin*n,n,count-begin});
        }
        first+=count*n;
        i+=count;
    }
    return result;
}

inline std::vector<Stripe> stripes(std::span<const std::uint64_t> sizes,std::size_t raw) {
    return stripes(sizes,raw,[](auto,auto){return false;});
}

// A mismatch proves two resident pieces can run independently. Matching
// samples stay together for the worker's full comparison before sharing.
inline auto residentStripes(std::span<const std::uint64_t> sizes,std::size_t raw,
                            std::span<const Piece> pieces,auto& input) {
    auto view=[&](std::size_t k) {
        const auto [id,at,length]=pieces[k];
        const View data=input(id);
        if(data.size()!=sizes[id])throw std::runtime_error("input size changed");
        return data.subspan(at,length);
    };
    return stripes(sizes,raw,[&](auto left,auto right) {
        const auto a=view(left),b=view(right);
        const auto mid=a.size()/2;
        const auto n=std::min<std::size_t>(64,a.size()-mid);
        return std::memcmp(a.data(),b.data(),n) ||
               std::memcmp(a.data()+mid,b.data()+mid,n);
    });
}

struct Ticket {bool piece;std::size_t index;};
// A stripe normally occupies one worker so adjacent replicas can share
// a payload. Stage its inputs only when we can at least double concurrency
// and still fit all live buffers plus the codec workspaces in the budget.
inline std::size_t stageBytes(std::span<const Piece> pieces,std::size_t stripes,
                              std::size_t groups,Limits limits,unsigned threads) {
    const auto jobs=stripes+groups;
    if(!stripes || stripes>pieces.size() || jobs>threads/2 || pieces.size()-stripes<jobs)return 0;
    const auto lane=groups?limits.lane():limits.packed+limits.workspace;
    if(!lane || jobs>limits.budget/lane/2)return 0;
    const auto available=limits.budget-2*jobs*lane;
    std::size_t bytes=0;
    for(auto& p:pieces) {
        if(p.length>available-bytes)return 0;
        bytes+=p.length;
    }
    return bytes;
}

inline Ticket mixWork(std::size_t k,std::size_t pieces,std::size_t runs) {
    // Alternate until either queue empties, then let all lanes help the other.
    const auto paired=std::min(pieces,runs);
    if(k<2*paired)return {k%2==0,k/2};
    return {pieces>runs,k-paired};
}

inline void checkEnds(std::span<const std::size_t> ends,std::size_t count,std::size_t limit) {
    std::size_t last=0;
    for(auto end:ends) {
        if(end<=last || end-last>limit || end>count)throw std::invalid_argument("history range");
        last=end;
    }
    if(!ends.empty() && last!=count)throw std::invalid_argument("incomplete history");
}

// A small history window can otherwise wait behind several large writes.
// Keep whole windows together and fix up their offsets only after the
// final write succeeds. No worker retains a view into another lane.
class DeferredGroups {
    struct Range {std::size_t begin,end;};
    std::array<Range,128> ranges;
    std::size_t count=0,used=0,capacity;
    std::unique_ptr<std::uint8_t[]> bytes;
    std::mutex lock;
public:
    explicit DeferredGroups(std::size_t spare):capacity(std::min<std::size_t>(12u<<20,spare)) {}
    std::optional<std::size_t> append(View data,std::size_t begin,std::size_t end) {
        if(data.empty() || data.size()>(512u<<10))return {};
        std::unique_lock guard(lock);
        if(count==ranges.size() || data.size()>capacity-used)return {};
        if(!bytes) {
            bytes.reset(new(std::nothrow) std::uint8_t[capacity]);
            if(!bytes) {capacity=0;return {};}
        }
        const auto offset=used;
        used+=data.size();
        ranges[count++]={begin,end};
        guard.unlock();
        std::memcpy(bytes.get()+offset,data.data(),data.size());
        return offset;
    }
    template<class Write>
    void finish(std::span<Record> records,Write write) const {
        if(!count)return;
        const auto base=write(View(bytes.get(),used));
        for(std::size_t i=0;i<count;++i)
            for(auto j=ranges[i].begin;j<ranges[i].end;++j)records[j].offset+=base;
    }
};

// Sorted by final small-file position. The owner holds the bytes until
// all workers have joined, including when a proposed reorder was rejected.
struct Prefetched { std::size_t position; View data; };

// Each contiguous set of files has a private history window. The writer
// commits a whole window under one lock. No cross-worker references.
template<class Path,class MakeEncoder,class Progress=std::nullptr_t>
std::uint64_t collect(auto& archive,std::uint64_t start,std::span<Record> index,Limits limits,
                      unsigned threads,Path input,MakeEncoder makeEncoder,
                      std::span<const std::uint64_t> large={},std::span<const std::size_t> ends={},Progress progress=nullptr,
                      std::span<const Prefetched> prefetched={}) {
    const auto lane=limits.lane();
    const auto pieces=planPieces(large,limits.raw,index.size());
    constexpr bool resident=std::is_same_v<decltype(input(std::size_t{})),View>;
    auto batches=[&] {
        if constexpr(resident)if(threads>=2*Ramp::initial && limits.budget/lane>=2*Ramp::initial)
            return residentStripes(large,limits.raw,pieces,input);
        return stripes(large,limits.raw);
    }();
    auto small=index.subspan(pieces.size());
    std::mutex writer;
    InputDirectories directories;
    std::uint64_t tail=start;
    checkEnds(ends,small.size(),limits.group);
    const auto groups=!ends.empty()?ends.size():small.empty()?0:1+(small.size()-1)/limits.group;
    constexpr bool memory=std::is_same_v<std::remove_cvref_t<decltype(archive)>,MemoryOutput>;
    auto commit=[&](View data,const PayloadViews* views=nullptr) {
        std::unique_lock guard(writer);
        const auto offset=tail;
        if(data.size()>UINT64_MAX-offset)throw std::length_error("archive too large");
        tail+=data.size();
        if constexpr(memory) {
            guard.unlock();
            if(offset>archive.data.size() || data.size()>archive.data.size()-offset)
                throw std::length_error("AST output buffer exhausted");
        }
        std::size_t at=0;
        if constexpr(memory)if(views)for(unsigned i=0;i<views->used;++i) {
            const auto [p,bytes,prefix,first,count,publish]=views->parts[i];
            if(p<at || p>data.size() || bytes>data.size()-p)
                throw std::length_error("invalid payload range");
            archive.write(offset+at,data.subspan(at,p-at+prefix));
            auto frame=archive.data.subspan(offset+p,bytes);
            if(!publish(frame,std::span(views->runs).subspan(first,count)))
                throw std::runtime_error("invalid stored frame");
            at=p+bytes;
        }
        if(at<data.size())archive.write(offset+at,data.subspan(at));
        return offset;
    };
    Ramp startup;
    // Small jobs and modest worker counts already have little contention.
    constexpr bool feedback=std::is_invocable_v<MakeEncoder,Ramp*>;
    const auto available=std::min<std::size_t>({batches.size(),threads,limits.budget/lane});
    // A single resident file has one independent stripe per record.
    // Preserve logical index slots and leave disk read order untouched.
    if constexpr(memory && resident)if(large.size()==1 && !groups && limits.raw>=1024*1024) {
        View data;
        auto order=waveOrder(pieces.size(),available,[&](std::size_t i) {
            if(data.empty()) {
                data=input(0);
                if(data.size()!=large[0])throw std::runtime_error("input size changed");
            }
            return data.subspan(pieces[i].position,pieces[i].length);
        });
        for(std::size_t i=0;i<order.size();++i)batches[i].first=order[i];
    }
    const bool eligible=feedback ? groups<=batches.size() : large.size()==1 && !groups;
    // With many independent stripes, let output-heavy archives reuse four
    // lanes even on smaller pools. Short jobs retain their full first wave.
    const bool longQueue=feedback && large.size()>1 && batches.size()>=4*available;
    auto* ramp=eligible && available>=(longQueue?2:3)*Ramp::initial ? &startup : nullptr;
    auto createEncoder=[&] {
        if constexpr(feedback)return makeEncoder(ramp);
        else return makeEncoder();
    };
    const auto staged=resident?0:stageBytes(pieces,batches.size(),groups,limits,threads);
    StripePriority priority;
    const bool prioritize=ramp && !groups && !staged && large.size()>1;
    auto open=[&](std::size_t id) {
        if constexpr(resident)return MemoryInput{input(id)};
        else if constexpr(std::is_same_v<decltype(input(id)),MemoryInput>)return input(id);
        else return File(input(id),File::Mode::read,&directories);
    };
    // One file identity per split input. Release the handle after the last
    // completed read, which need not be the highest-offset piece.
    struct SplitInput {
        std::once_flag once;
        std::optional<File> file;
        std::atomic<std::size_t> remaining{0};
    };
    constexpr bool fromDisk=std::is_same_v<decltype(open(std::size_t{})),File>;
    std::unique_ptr<SplitInput[]> pinned;
    if constexpr(fromDisk)if(pieces.size()>large.size())
        pinned=std::make_unique<SplitInput[]>(large.size());
    auto pin=[&](std::size_t id)->SplitInput& {
        auto& slot=pinned[id];
        if constexpr(fromDisk)std::call_once(slot.once,[&] {
            slot.file.emplace(input(id),threads>1?File::Mode::parallel_read:File::Mode::read,&directories);
            slot.remaining.store(1+(large[id]-1)/limits.raw,std::memory_order_relaxed);
        });
        return slot;
    };
    // Disk probes cost a separate read request. Use them only for long
    // chains when whole-piece staging is unavailable and the initial plan
    // cannot fill the expanded pool. Never sacrifice a lane for samples.
    constexpr std::size_t probe=4096;
    std::unique_ptr<std::uint8_t[]> samples;
    std::array<bool,128> cached{};
    if constexpr(fromDisk && feedback)if(ramp && !staged &&
        groups+batches.size()<std::min<std::size_t>(threads,limits.budget/lane) &&
        pieces.size()<=cached.size() && limits.raw>=(1u<<20) &&
        limits.budget%lane>=pieces.size()*probe &&
        std::any_of(batches.begin(),batches.end(),[](Stripe x){return x.count>=3 && x.stride>1;})) {
        const auto space=pieces.size()*probe;
        samples=std::make_unique_for_overwrite<std::uint8_t[]>(space);
        limits.budget-=space;
        for(auto [first,stride,count]:batches) {
            if(count<3 || stride==1 || pieces[first].length<probe)continue;
            for(std::size_t j=0;j<count;++j) {
                const auto i=first+j*stride;
                const auto& piece=pieces[i];
                const auto id=piece.file;
                auto& file=*pin(id).file;
                if(file.size()!=large[id])throw std::runtime_error("input size changed");
                file.read(piece.position,{samples.get()+i*probe,probe});
                cached[i]=true;
            }
        }
        batches=stripes(large,limits.raw,[&](auto a,auto b) {
            return cached[a] && cached[b] &&
                std::memcmp(samples.get()+a*probe,samples.get()+b*probe,probe)!=0;
        });
    }
    if(ramp && !staged && large.size()>1)spreadStarts(batches,pieces);
    auto readPiece=[&](std::size_t k,Data dst,bool early) -> View {
        const auto [id,at,length]=pieces[k];
        auto read=[&](auto& file) -> View {
            if(file.size()!=large[id])throw std::runtime_error("input size changed");
            View src=dst;
            if constexpr(resident)src=file.data.subspan(at,length);
            // A short contiguous prefix lets the launcher respond before the
            // first full read completes. No byte is fetched twice.
            constexpr std::size_t prefix=64*1024;
            std::size_t ready=0;
            if constexpr(fromDisk && feedback)if(samples && cached[k]) {
                std::memcpy(dst.data(),samples.get()+k*probe,probe);
                ready=probe;
            }
            if(ramp && early && src.size()>prefix && ramp->pending()) {
                if constexpr(!resident)file.read(at+ready,dst.subspan(ready,prefix-ready));
                const bool dense=likelyStored(src.first(prefix));
                if(prioritize && !at)priority.sample(id,dense);
                if(!dense)ramp->expand();
                if constexpr(!resident)file.read(at+prefix,dst.subspan(prefix));
            } else if constexpr(!resident) {
                if(ready<dst.size())file.read(at+ready,dst.subspan(ready));
            }
            return src;
        };
        View src;
        if constexpr(fromDisk) {
            if(large[id]>limits.raw) {
                auto& slot=pin(id);
                src=read(*slot.file);
                if(slot.remaining.fetch_sub(1,std::memory_order_acq_rel)==1)slot.file->close();
            } else {
                auto file=open(id);
                src=read(file);
                file.close();
            }
        } else {
            auto file=open(id);
            src=read(file);
        }
        if constexpr(!feedback)if(ramp && ramp->pending() && !likelyStored(src))ramp->expand();
        if constexpr(!std::is_same_v<Progress,std::nullptr_t>)progress(length);
        return src;
    };
    struct Slot {Data data;std::size_t previous;};
    std::vector<Slot> slots;
    auto buffers=limits;
    std::unique_ptr<std::uint8_t[]> storage;
    if(staged) {
        storage=std::make_unique_for_overwrite<std::uint8_t[]>(staged);
        slots.resize(pieces.size());
        // Each read owns one exact slice. After this dispatch joins, all
        // workers may compare immutable neighbours without waiting on them.
        if(!groups)buffers.raw=0;
        auto pos=storage.get();
        for(auto [first,stride,count]:batches)for(std::size_t j=0;j<count;++j) {
            const auto k=first+j*stride;
            slots[k]={Data(pos,pieces[k].length),j?k-stride:k};
            pos+=pieces[k].length;
        }
        dispatch(pieces.size(),threads,lane,limits.budget,[&] {
            return [&](std::size_t k){readPiece(k,slots[k].data,k<Ramp::initial);};
        });
    }
    const auto tasks=staged?pieces.size():batches.size();
    // Equal-size stripes alternate input and output after each distinct
    // piece. Only pad the raw buffer if every active lane still fits.
    if(resident && !groups)buffers.raw=0;
    if(!resident && !staged && pieces.size()>batches.size()) {
        const auto lanes=std::min<std::size_t>({groups+tasks,std::max(threads,1u),limits.budget/lane});
        if(limits.packed-limits.raw<=limits.budget/lanes-lane)buffers.raw=limits.packed;
    }
    const auto lanes=std::min<std::size_t>({groups+tasks,std::max(threads,1u),(limits.budget-staged)/buffers.lane()});
    DeferredGroups deferred(limits.budget-staged-lanes*buffers.lane());
    std::atomic<bool> denseOutput{false};
    constexpr bool disk=std::is_same_v<std::remove_cvref_t<decltype(archive)>,File>;
    const bool mayDefer=disk && ramp && !staged && ends.size()>=8;
    dispatch(groups+tasks,threads,buffers.lane(),limits.budget-staged,[&] {
        return [&,b=Buffers(buffers),encode=createEncoder()](std::size_t ticket) mutable {
            const auto [piece,group]=mixWork(ticket,tasks,groups);
            if(piece) {
                auto pack=[&](std::size_t k,View source) {
                    // A sole writer knows its final address before encoding.
                    // Keep the bounded scratch path for tight output buffers.
                    if constexpr(memory && resident && requires{encode->piece(source,b.packed,nullptr);}) {
                        if(lanes==1 && tail<=archive.data.size() && b.packed.size()<=archive.data.size()-tail) {
                            auto dst=archive.data.subspan(tail,b.packed.size());
                            auto [size,hash]=encode->piece(source,dst,nullptr);
                            if(!size || size>dst.size())throw std::length_error("invalid piece");
                            index[k]={tail,std::uint32_t(size),pieces[k].length,hash};
                            tail+=size;
                            return;
                        }
                    }
                    PayloadViews views;
                    auto [n,digest]=[&] {
                        if constexpr(memory && requires{encode->piece(source,b.packed,&views);})
                            return encode->piece(source,b.packed,ramp && ramp->borrowStored()?&views:nullptr);
                        else return (*encode)(source,0,b.packed);
                    }();
                    if(!n || n>b.packed.size())throw std::length_error("invalid piece");
                    // Repeated regions may have highly diverse sample bytes.
                    // Even sparse references add search and digest work.
                    // Keep the four-lane start for pure memory copies.
                    if(ramp && ramp->pending()) {
                        if(n<source.size()-source.size()/8)ramp->expand();
                        else if constexpr(memory && resident)
                            if(n<source.size()-source.size()/256)ramp->expandSparse();
                    }
                    if(mayDefer && ramp->pending() && n>=limits.raw-limits.raw/8)
                        denseOutput.store(true,std::memory_order_relaxed);
                    index[k]={commit(b.packed.first(n),&views),std::uint32_t(n),pieces[k].length,digest};
                };
                if(staged) {
                    auto& slot=slots[group];
                    if(slot.previous!=group && !std::memcmp(slot.data.data(),
                        slots[slot.previous].data.data(),slot.data.size()))return;
                    slot.previous=group;
                    pack(group,slot.data);
                    return;
                }
                if(ramp && large.size()>1 && group>=Ramp::initial) {
                    if(groups)priority.promoteLong(batches,pieces,limits.raw,*ramp);
                    else priority.arrange(batches,pieces);
                }
                const auto [first,stride,count]=batches[group];
                if constexpr(resident) {
                    View previous;
                    for(std::size_t j=0;j<count;++j) {
                        const auto k=first+j*stride;
                        auto src=readPiece(k,{},!j && group<Ramp::initial);
                        if(j && !std::memcmp(src.data(),previous.data(),src.size()))index[k]=index[k-stride];
                        else pack(k,src);
                        previous=src;
                    }
                    return;
                }
                for(std::size_t j=0;j<count;++j) {
                    auto k=first+j*stride;
                    const auto length=pieces[k].length;
                    auto source=b.raw.first(length);
                    // After commit the output buffer is free for the next
                    // candidate. Preserve the previous raw bytes for comparison.
                    readPiece(k,j?b.packed.first(length):source,!j && group<Ramp::initial);
                    if(j) {
                        if(!std::memcmp(source.data(),b.packed.data(),length)) {
                            index[k]=index[k-stride];
                            continue;
                        }
                        if(b.raw.size()==b.packed.size()) {
                            std::swap(b.raw,b.packed);
                            source=b.raw.first(length);
                        } else std::memcpy(source.data(),b.packed.data(),length);
                    }
                    pack(k,source);
                }
                return;
            }
            auto begin=ends.empty()?group*limits.group:(group?ends[group-1]:0);
            const auto end=ends.empty()?begin+std::min(limits.group,small.size()-begin):ends[group];
            std::size_t read=0,used=0;
            auto flush=[&](std::size_t stop) {
                if(!used)return;
                const auto data=b.packed.first(used);
                std::optional<std::size_t> pending;
                if(mayDefer && ramp->pending() && denseOutput.load(std::memory_order_relaxed))
                    pending=deferred.append(data,begin,stop);
                const auto offset=pending?*pending:commit(data);
                for(;begin<stop;++begin)small[begin].offset+=offset;
                read=used=0;
            };
            auto load=[&](std::size_t i,auto&& file) {
                const auto n=file.size();
                if(n>limits.raw)throw std::length_error("input too large");
                if(n>limits.raw-read) {
                    if(!ends.empty())throw std::length_error("input exceeds planned window");
                    flush(i);
                }
                auto src=b.raw.subspan(read,std::size_t(n));
                file.read(0,src);
                file.close();
                if constexpr(!std::is_same_v<Progress,std::nullptr_t>)progress(n);
                auto dst=b.packed.subspan(used);
                // Expose one bounded window so a codec can include completed
                // blocks of the current record without joining disjoint spans.
                auto [size,digest]=(*encode)(View(b.raw.first(read+src.size())),read,dst);
                if(!size || size>dst.size())throw std::length_error("invalid record");
                small[i]={used,std::uint32_t(size),std::uint32_t(n),digest};
                used+=size;
                read+=std::size_t(n);
            };
            auto next=prefetched.begin();
            if(!prefetched.empty())next=std::lower_bound(next,prefetched.end(),begin,
                [](const Prefetched& p,auto pos){return p.position<pos;});
            for(auto i=begin;i<end;++i) {
                if(next!=prefetched.end() && next->position==i) {
                    load(i,MemoryInput{next->data});
                    ++next;
                } else load(i,open(large.size()+i));
            }
            flush(end);
        };
    },ramp,true);
    deferred.finish(small,commit);
    // Resolve chains in logical order, after every unique payload is committed.
    for(std::size_t i=0;i<slots.size();++i)
        if(slots[i].previous!=i)index[i]=index[slots[i].previous];
    return tail;
}
// Large files come first in the logical index. Each owns ceil(size/raw)
// independent records, all but its last record exactly raw bytes long.
// All remaining records are ordinary files with grouped reference history.
// Callers stage the whole tree until every worker succeeds.
template<class Path,class MakeDecoder,class Timestamp=std::nullptr_t,class Parent=std::nullptr_t,class Sink=std::nullptr_t>
void restore(auto& archive,std::uint64_t start,std::span<const Record> index,Limits limits,
             unsigned threads,Path output,MakeDecoder makeDecoder,Timestamp timestamp=nullptr,
             std::span<const std::uint64_t> large={},Parent parent=nullptr,
             std::span<const std::size_t> ends={},Sink sink=nullptr,bool fileSink=false,
             std::span<const std::uint8_t> selected={}) {
    const auto lane=limits.lane();
    struct Target {
        std::mutex lock;
        std::unique_ptr<File> file;
        std::size_t remaining=0;
        std::atomic<std::uint64_t> next{0};
    };
    const auto pieces=planPieces(large,limits.raw,index.size());
    std::vector<Target> targets(large.size());
    for(std::size_t i=0;i<pieces.size();++i) {
        if(index[i].original!=pieces[i].length)throw std::runtime_error("invalid piece length");
        ++targets[pieces[i].file].remaining;
    }
    std::vector<Stripe> batches;
    std::vector<std::size_t> order;
    order.reserve(index.size());
    for(auto [first,stride,count]:stripes(large,limits.raw)) {
        for(std::size_t j=0;j<count;++j) {
            const auto k=first+j*stride;
            const auto& r=index[k];
            if(j && index[k-stride].offset==r.offset) {
                const auto& prior=index[k-stride];
                if(r.original!=prior.original || r.digest!=prior.digest || r.stored!=prior.stored)
                    throw std::runtime_error("invalid shared record");
                ++batches.back().count;
            } else {
                batches.push_back({k,stride,1});
                order.push_back(k);
            }
        }
    }
    for(auto i=pieces.size();i<index.size();++i)order.push_back(i);
    std::sort(order.begin(),order.end(),[&](auto i,auto j){return index[i].offset<index[j].offset;});
    auto pos=start;
    std::uint64_t decodedBytes=0;
    for(auto i:order) {
        const auto& r=index[i];
        if(r.offset!=pos || !r.stored || r.stored>limits.packed || r.original>limits.raw ||
           r.stored>UINT64_MAX-pos)throw std::runtime_error("invalid record range");
        pos+=r.stored;
        decodedBytes+=r.original;
    }
    if(pos!=archive.size())throw std::runtime_error("archive size mismatch");
    // Remove independent records from history planning. Their offsets can
    // interleave with groups, never with the contents of a single group.
    if(!pieces.empty())std::erase_if(order,[&](auto i){return i<pieces.size();});
    checkEnds(ends,order.size(),limits.group);
    std::vector<std::size_t> lengths;
    if(!ends.empty()) {
        lengths.resize(order.size());
        std::size_t last=0;
        for(auto end:ends) {
            lengths[last]=end-last;
            last=end;
        }
    }
    struct Run {std::size_t first,last,size,raw,round=0,folder=SIZE_MAX;};
    std::vector<Run> runs;
    for(std::size_t j=0;j<order.size();) {
        const auto first=j;
        const auto planned=ends.empty()?0:lengths[order[first]-pieces.size()];
        if(!ends.empty() && !planned)throw std::runtime_error("misaligned history");
        std::size_t size=0,raw=0;
        do {
            const auto& r=index[order[j]];
            if(r.original>limits.raw-raw)break;
            if(r.offset!=index[order[first]].offset+size)throw std::runtime_error("split history");
            if(r.stored>limits.packed-size)throw std::length_error("group too large");
            raw+=r.original;
            size+=r.stored;
            ++j;
        } while(j<order.size() && order[j]==order[j-1]+1 &&
                (planned?j-first<planned:(order[j]-pieces.size())%limits.group!=0));
        if(planned && j-first!=planned)throw std::runtime_error("incomplete window");
        runs.push_back({first,j,size,raw});
    }
    // Validate every physical range and history boundary before pruning.
    // Selected files retain their complete history windows, including
    // predecessors whose bytes must be checked but must not be published.
    auto outputs=large.size();
    if(!selected.empty()) {
        if(!fileSink || !std::is_same_v<Path,std::nullptr_t> || std::is_same_v<Sink,std::nullptr_t> ||
           selected.size()!=large.size()+order.size())throw std::invalid_argument("invalid AST selection");
        outputs=std::count_if(selected.begin(),selected.begin()+large.size(),[](auto v){return v!=0;});
        std::erase_if(batches,[&](const Stripe& stripe) {
            for(std::size_t j=0;j<stripe.count;++j)
                if(selected[pieces[stripe.first+j*stripe.stride].file])return false;
            return true;
        });
        std::erase_if(runs,[&](const Run& run) {
            for(auto j=run.first;j<run.last;++j)
                if(selected[order[j]-pieces.size()+large.size()])return false;
            return true;
        });
    }
    // Files with long decode times tend to finish packing last. Schedule
    // those windows early, but keep sequential reads on the single lane.
    if(threads>1)std::sort(runs.begin(),runs.end(),[](const Run& a,const Run& b) {
        return a.raw>b.raw;
    });
    if constexpr(!std::is_same_v<Parent,std::nullptr_t>)if(threads>1) {
        // Spread directory-heavy runs over the small-file phase. Keep the
        // largest decode jobs first and preserve each history window intact.
        auto begin=std::find_if(runs.begin(),runs.end(),[](auto& r){return r.raw<1024*1024;});
        std::unordered_map<std::size_t,std::size_t> next;
        for(auto it=begin;it!=runs.end();++it) {
            std::size_t candidate=0,votes=0;
            auto directory=[&](std::size_t j){return parent(order[j]-pieces.size()+large.size());};
            for(auto j=it->first;j<it->last;++j) {
                auto id=directory(j);
                if(!votes)candidate=id;
                if(id==candidate)++votes;else --votes;
            }
            std::size_t hits=0;
            if(votes)for(auto j=it->first;j<it->last;++j)hits+=directory(j)==candidate;
            if(hits*2>it->last-it->first) {
                it->folder=candidate;
                it->round=next[candidate]++;
            }
        }
        // Blend the rounds across the entire queue, avoiding a long tail of
        // runs for a single busy directory.
        for(auto it=begin;it!=runs.end();++it) {
            auto count=it->folder==SIZE_MAX?0:next.at(it->folder);
            it->round=count<2?std::size_t(it-begin):
                std::size_t((std::uint64_t(it->round)*std::size_t(runs.end()-begin))/count);
        }
        std::stable_sort(begin,runs.end(),[](auto& a,auto& b){return a.round<b.round;});
    }
    const bool ordered=fileSink && large.size()>0 && pieces.size()>large.size() &&
                       !std::is_same_v<Sink,std::nullptr_t> && std::is_same_v<Path,std::nullptr_t>;
    if(ordered && runs.empty() && large.size()<=8)threads=std::min(threads,12u);
    // Keep the original packed limit for validation. Only an immutable
    // archive that outlives all sink calls can replace the lane's copy.
    constexpr bool resident=std::is_same_v<std::remove_cvref_t<decltype(archive)>,MemoryInput>;
    // A verification sink consumes slices directly. For ordered output,
    // keep narrow queues contiguous to avoid fragmented copies and writes.
    const bool mixedViews=!fileSink || (ordered && large.size()>1 &&
        std::min<std::size_t>({threads,limits.budget/lane,batches.size()})>=(resident?8u:16u));
    auto storageLimits=limits;
    if constexpr(resident)storageLimits.packed=0;
    auto payload=[&](Buffers& b,std::uint64_t offset,std::size_t n)->View {
        if constexpr(resident)return archive.slice(offset,n);
        else {
            auto dst=b.packed.first(n);
            archive.read(offset,dst);
            return dst;
        }
    };
    auto decodePiece=[&](std::size_t first,Buffers& b,auto& decode) {
        const auto& r=index[first];
        auto data=payload(b,r.offset,r.stored);
        auto block=b.raw.first(r.original);
        if constexpr(std::is_same_v<Path,std::nullptr_t> && !std::is_same_v<Sink,std::nullptr_t> &&
                     requires {decode->borrow(View(data),block,r.digest,mixedViews);}) {
            // A single-piece file can be published directly in one call.
            b.borrowed={};
            if(!fileSink || large[pieces[first].file]!=r.original)
                b.borrowed=decode->borrow(View(data),block,r.digest,mixedViews);
            if(!b.borrowed.empty())return;
        }
        (*decode)(block,0,View(data),r.digest);
    };
    // The slot or the immutable archive retains bytes through every sink call.
    auto deliver=[&](const Buffers& b,const Piece& part,bool last) {
        if constexpr(!std::is_same_v<Sink,std::nullptr_t>) {
            if(b.borrowed.empty()) {
                sink(part.file,part.position,View(b.raw.first(part.length)),last);
                return;
            }
            auto pos=part.position;
            for(auto bytes:b.borrowed) {
                sink(part.file,pos,bytes,last && pos+bytes.size()==part.position+part.length);
                pos+=bytes.size();
            }
        }
    };
    // A single output can otherwise grow far past the next unwritten byte.
    // All ranges have been checked above. Only the consumer touches the sink.
    if constexpr(!std::is_same_v<Sink,std::nullptr_t> && std::is_same_v<Path,std::nullptr_t>) {
        if(fileSink && outputs==1 && runs.empty() && threads>=6 && batches.size()>=6) {
            const auto file=selected.empty()?0:std::size_t(std::find_if(selected.begin(),selected.end(),
                [](auto v){return v!=0;})-selected.begin());
            const auto raw=large[file];
            const auto first=std::size_t(std::find_if(pieces.begin(),pieces.end(),
                [&](const Piece& p){return p.file==file;})-pieces.begin());
            auto stored=pos-start;
            if(!selected.empty()) {
                stored=0;
                for(std::size_t i=0;i<batches.size();++i)stored+=index[first+i].stored;
            }
            // Nearly literal records saturate writes with fewer decoders.
            // Reserve one of the requested threads for the ordered consumer.
            const unsigned width=stored>=raw-raw/8 ? 3 : 5;
            const auto lanes=std::min<std::size_t>({width,threads-1,limits.budget/lane,batches.size()});
            std::vector<Buffers> buffers;
            std::vector<decltype(makeDecoder())> decoders;
            buffers.reserve(lanes);
            decoders.reserve(lanes);
            for(std::size_t i=0;i<lanes;++i) {
                buffers.emplace_back(storageLimits);
                decoders.emplace_back(makeDecoder());
            }
            scheduling::ordered_blocks(batches.size(),lanes,[&](auto i,auto slot) {
                decodePiece(first+i,buffers[slot],decoders[slot]);
            },[&](auto i,auto slot) {
                const auto& part=pieces[first+i];
                deliver(buffers[slot],part,i+1==batches.size());
            });
            return;
        }
    }
    // Stripes are issued in increasing position for each destination. Every
    // predecessor therefore has an earlier ticket, even for shared records.
    // Never retain one destination while waiting for the next.
    // Parallel copies of mostly stored data benefit from unrestricted
    // placement. Count shared stripes once, just as in the decoder.
    const bool preferFast=threads<=1 || pos-start<decodedBytes-decodedBytes/8;
    dispatch(runs.size()+batches.size(),threads,lane,limits.budget,[&] {
        return [&,b=Buffers(storageLimits),decode=makeDecoder()](std::size_t ticket) mutable {
            const auto [piece,k]=mixWork(ticket,batches.size(),runs.size());
            if(piece) {
                const auto [first,stride,count]=batches[k];
                if constexpr(!std::is_same_v<Sink,std::nullptr_t> && std::is_same_v<Path,std::nullptr_t>) {
                    if(ordered) {
                        try {
                            decodePiece(first,b,decode);
                            for(std::size_t j=0;j<count;++j) {
                                const auto& info=pieces[first+j*stride];
                                if(!selected.empty() && !selected[info.file])continue;
                                auto& next=targets[info.file].next;
                                auto at=next.load();
                                while(at!=info.position) {
                                    if(at==UINT64_MAX)return;
                                    next.wait(at);
                                    at=next.load();
                                }
                                const auto end=at+info.length;
                                deliver(b,info,end==large[info.file]);
                                // A writer in flight must not undo a concurrent stop.
                                if(!next.compare_exchange_strong(at,end))return;
                                next.notify_all();
                            }
                        } catch(...) {
                            for(auto& target:targets) {
                                target.next.store(UINT64_MAX);
                                target.next.notify_all();
                            }
                            throw;
                        }
                        return;
                    }
                }
                decodePiece(first,b,decode);
                if constexpr(!std::is_same_v<Sink,std::nullptr_t>)for(std::size_t j=0;j<count;++j) {
                    const auto& info=pieces[first+j*stride];
                    if(!selected.empty() && !selected[info.file])continue;
                    auto& target=targets[info.file];
                    std::lock_guard guard(target.lock);
                    deliver(b,info,!--target.remaining);
                }
                if constexpr(!std::is_same_v<Path,std::nullptr_t>)for(std::size_t j=0;j<count;++j) {
                    const auto& pieceInfo=pieces[first+j*stride];
                    const auto id=pieceInfo.file;
                    auto& t=targets[id];
                    std::lock_guard guard(t.lock);
                    if(!t.file)t.file=std::make_unique<File>(output(id),File::Mode::create);
                    t.file->write(pieceInfo.position,View(b.raw.first(pieceInfo.length)));
                    if(!--t.remaining) {
                        if constexpr(!std::is_same_v<Timestamp,std::nullptr_t>)t.file->setModified(timestamp(id));
                        t.file->close();
                        t.file.reset();
                    }
                }
                return;
            }
            const auto run=runs[k];
            const auto begin=index[order[run.first]].offset;
            const auto data=payload(b,begin,run.size);
            if constexpr(std::is_same_v<Path,std::nullptr_t> && !std::is_same_v<Sink,std::nullptr_t> &&
                         requires{decode->storedGroup(data,index,run.raw);})if(run.size>run.raw) {
                // A run contains consecutive logical records. The decoder
                // validates each borrowed byte before any sink can see it.
                const auto records=index.subspan(order[run.first],run.last-run.first);
                if(const auto skip=decode->storedGroup(data,records,run.raw)) {
                    const auto first=order[run.first]-pieces.size()+large.size();
                    for(std::size_t i=0;i<records.size();++i) {
                        const auto& r=records[i];
                        if(selected.empty() || selected[first+i])
                            sink(first+i,0,data.subspan(std::size_t(r.offset-begin)+skip,r.original),true);
                    }
                    return;
                }
            }
            std::size_t done=0;
            for(auto j=run.first;j<run.last;++j) {
                const auto i=order[j];
                const auto& r=index[i];
                auto window=b.raw.first(done+r.original);
                (*decode)(window,done,data.subspan(std::size_t(r.offset-begin),r.stored),r.digest);
                done+=r.original;
            }
            // Finish all reference reads before handing any buffer to the OS.
            // A damaged record must not publish the start of its group.
            // A null destination verifies all records without opening outputs.
            if constexpr(!std::is_same_v<Sink,std::nullptr_t>) {
                done=0;
                for(auto j=run.first;j<run.last;++j) {
                    auto i=order[j];
                    const auto id=i-pieces.size()+large.size();
                    if(selected.empty() || selected[id])
                        sink(id,0,View(b.raw.subspan(done,index[i].original)),true);
                    done+=index[i].original;
                }
            }
            if constexpr(!std::is_same_v<Path,std::nullptr_t>) {
                OutputBatch writes(threads>1 && run.last-run.first>1);
                done=0;
                for(auto j=run.first;j<run.last;++j) {
                    const auto i=order[j];
                    auto content=b.raw.subspan(done,index[i].original);
                    const auto id=i-pieces.size()+large.size();
                    if constexpr(std::is_same_v<Timestamp,std::nullptr_t>)writes.submit(output(id),content);
                    else writes.submit(output(id),content,timestamp(id));
                    done+=index[i].original;
                }
                writes.finish();
            }
        };
    },nullptr,preferFast);
}
}
