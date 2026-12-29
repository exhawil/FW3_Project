#pragma once
#include "dispatch.hpp"
#include "file.hpp"
#include <memory>
#include <numeric>
#include <type_traits>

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
    explicit Buffers(Limits l):bytes(std::make_unique_for_overwrite<std::uint8_t[]>(l.raw+l.packed)),
        raw(bytes.get(),l.raw),packed(bytes.get()+l.raw,l.packed) {}
};

// Each contiguous set of files has a private history window. The writer
// commits a whole window under one lock. No cross-worker references.
template<class Path,class MakeEncoder>
std::uint64_t collect(File& archive,std::uint64_t start,std::span<Record> index,Limits limits,
                      unsigned threads,Path input,MakeEncoder makeEncoder) {
    const auto lane=limits.lane();
    std::mutex writer;
    std::uint64_t tail=start;
    const auto groups=index.empty()?0:1+(index.size()-1)/limits.group;
    dispatch(groups,threads,lane,limits.budget,[&] {
        return [&,b=Buffers(limits),encode=makeEncoder()](std::size_t group) mutable {
            auto begin=group*limits.group;
            const auto end=begin+std::min(limits.group,index.size()-begin);
            std::size_t read=0,used=0;
            auto flush=[&](std::size_t stop) {
                if(!used)return;
                std::uint64_t offset;
                {
                    std::lock_guard guard(writer);
                    offset=tail;
                    if(used>UINT64_MAX-offset)throw std::length_error("archive too large");
                    archive.write(offset,b.packed.first(used));
                    tail+=used;
                }
                for(;begin<stop;++begin)index[begin].offset+=offset;
                read=used=0;
            };
            for(auto i=begin;i<end;++i) {
                File file(input(i),File::Mode::read);
                const auto n=file.size();
                if(n>b.raw.size())throw std::length_error("input too large");
                if(n>b.raw.size()-read)flush(i);
                auto src=b.raw.subspan(read,std::size_t(n));
                file.read(0,src);
                file.close();
                auto dst=b.packed.subspan(used);
                // Expose one bounded window so a codec can include completed
                // blocks of the current record without joining disjoint spans.
                auto [size,digest]=(*encode)(View(b.raw.first(read+src.size())),read,dst);
                if(!size || size>dst.size())throw std::length_error("invalid record");
                index[i]={used,std::uint32_t(size),std::uint32_t(n),digest};
                used+=size;
                read+=std::size_t(n);
            }
            flush(end);
        };
    });
    return tail;
}
template<class Path,class MakeDecoder>
void restore(File& archive,std::uint64_t start,std::span<const Record> index,Limits limits,
             unsigned threads,Path output,MakeDecoder makeDecoder) {
    std::vector<std::size_t> order(index.size());
    std::iota(order.begin(),order.end(),0);
    std::sort(order.begin(),order.end(),[&](auto i,auto j){return index[i].offset<index[j].offset;});
    auto pos=start;
    for(auto i:order) {
        const auto& r=index[i];
        if(r.offset!=pos || !r.stored || r.stored>limits.packed || r.original>limits.raw ||
           r.stored>UINT64_MAX-pos)throw std::runtime_error("invalid record range");
        pos+=r.stored;
    }
    if(pos!=archive.size())throw std::runtime_error("archive size mismatch");
    const auto lane=limits.lane();
    struct Run {std::size_t first,last,size,raw;};
    std::vector<Run> runs;
    for(std::size_t j=0;j<order.size();) {
        const auto first=j;
        std::size_t size=0,raw=0;
        do {
            const auto& r=index[order[j]];
            if(r.original>limits.raw-raw)break;
            if(r.stored>limits.packed-size)throw std::length_error("group too large");
            raw+=r.original;
            size+=r.stored;
            ++j;
        } while(j<order.size() && order[j]%limits.group && order[j]==order[j-1]+1);
        runs.push_back({first,j,size,raw});
    }
    // Files with long decode times tend to finish packing last. Schedule
    // those windows early, but keep sequential reads on the single lane.
    if(threads>1)std::sort(runs.begin(),runs.end(),[](const Run& a,const Run& b) {
        return a.raw>b.raw;
    });
    dispatch(runs.size(),threads,lane,limits.budget,[&] {
        return [&,b=Buffers(limits),decode=makeDecoder()](std::size_t k) mutable {
            const auto run=runs[k];
            const auto begin=index[order[run.first]].offset;
            archive.read(begin,b.packed.first(run.size));
            std::size_t done=0;
            for(auto j=run.first;j<run.last;++j) {
                const auto i=order[j];
                const auto& r=index[i];
                auto window=b.raw.first(done+r.original);
                (*decode)(window,done,View(b.packed.subspan(std::size_t(r.offset-begin),r.stored)),r.digest);
                done+=r.original;
            }
            // Finish all reference reads before handing any buffer to the OS.
            // A damaged record must not publish the start of its group.
            // A null destination verifies all records without opening outputs.
            if constexpr(!std::is_same_v<Path,std::nullptr_t>) {
                OutputBatch writes(threads>1 && run.last-run.first>1);
                done=0;
                for(auto j=run.first;j<run.last;++j) {
                    const auto i=order[j];
                    writes.submit(output(i),b.raw.subspan(done,index[i].original));
                    done+=index[i].original;
                }
                writes.finish();
            }
        };
    });
}
}
