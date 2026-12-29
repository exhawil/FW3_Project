#pragma once
#include "dispatch.hpp"
#include "file.hpp"
#include <memory>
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
    explicit Buffers(Limits l):bytes(std::make_unique_for_overwrite<std::uint8_t[]>(l.raw+l.packed)),
        raw(bytes.get(),l.raw),packed(bytes.get()+l.raw,l.packed) {}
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
inline std::vector<Stripe> stripes(std::span<const std::uint64_t> sizes,std::size_t raw) {
    std::vector<Stripe> result;
    std::size_t first=0;
    for(std::size_t i=0;i<sizes.size();) {
        auto n=std::size_t(1+(sizes[i]-1)/raw);
        std::size_t count=1;
        while(count<8 && i+count<sizes.size() && sizes[i+count]==sizes[i])++count;
        for(std::size_t j=0;j<n;++j)result.push_back({first+j,n,count});
        first+=count*n;
        i+=count;
    }
    return result;
}

struct Ticket {bool piece;std::size_t index;};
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

// Each contiguous set of files has a private history window. The writer
// commits a whole window under one lock. No cross-worker references.
template<class Path,class MakeEncoder,class Progress=std::nullptr_t>
std::uint64_t collect(File& archive,std::uint64_t start,std::span<Record> index,Limits limits,
                      unsigned threads,Path input,MakeEncoder makeEncoder,
                      std::span<const std::uint64_t> large={},std::span<const std::size_t> ends={},Progress progress=nullptr) {
    const auto lane=limits.lane();
    const auto pieces=planPieces(large,limits.raw,index.size());
    const auto batches=stripes(large,limits.raw);
    auto small=index.subspan(pieces.size());
    std::mutex writer;
    InputDirectories directories;
    std::uint64_t tail=start;
    checkEnds(ends,small.size(),limits.group);
    const auto groups=!ends.empty()?ends.size():small.empty()?0:1+(small.size()-1)/limits.group;
    auto commit=[&](View data) {
        std::lock_guard guard(writer);
        const auto offset=tail;
        if(data.size()>UINT64_MAX-offset)throw std::length_error("archive too large");
        archive.write(offset,data);
        tail+=data.size();
        return offset;
    };
    dispatch(groups+batches.size(),threads,lane,limits.budget,[&] {
        return [&,b=Buffers(limits),encode=makeEncoder()](std::size_t ticket) mutable {
            const auto [piece,group]=mixWork(ticket,batches.size(),groups);
            if(piece) {
                const auto [first,stride,count]=batches[group];
                for(std::size_t j=0;j<count;++j) {
                    auto k=first+j*stride;
                    const auto [id,at,length]=pieces[k];
                    File file(input(id),File::Mode::read,&directories);
                    if(file.size()!=large[id])throw std::runtime_error("input size changed");
                    auto source=b.raw.first(length);
                    // After commit the output buffer is free for the next
                    // candidate. Preserve the previous raw bytes for comparison.
                    file.read(at,j?b.packed.first(length):source);
                    file.close();
                    if constexpr(!std::is_same_v<Progress,std::nullptr_t>)progress(length);
                    if(j) {
                        if(!std::memcmp(source.data(),b.packed.data(),length)) {
                            index[k]=index[k-stride];
                            continue;
                        }
                        std::memcpy(source.data(),b.packed.data(),length);
                    }
                    auto [n,digest]=(*encode)(View(source),0,b.packed);
                    if(!n || n>b.packed.size())throw std::length_error("invalid piece");
                    index[k]={commit(b.packed.first(n)),std::uint32_t(n),length,digest};
                }
                return;
            }
            auto begin=ends.empty()?group*limits.group:(group?ends[group-1]:0);
            const auto end=ends.empty()?begin+std::min(limits.group,small.size()-begin):ends[group];
            std::size_t read=0,used=0;
            auto flush=[&](std::size_t stop) {
                if(!used)return;
                const auto offset=commit(b.packed.first(used));
                for(;begin<stop;++begin)small[begin].offset+=offset;
                read=used=0;
            };
            for(auto i=begin;i<end;++i) {
                File file(input(large.size()+i),File::Mode::read,&directories);
                const auto n=file.size();
                if(n>b.raw.size())throw std::length_error("input too large");
                if(n>b.raw.size()-read) {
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
            }
            flush(end);
        };
    });
    return tail;
}
// Large files come first in the logical index. Each owns ceil(size/raw)
// independent records, all but its last record exactly raw bytes long.
// All remaining records are ordinary files with grouped reference history.
// Callers stage the whole tree until every worker succeeds.
template<class Path,class MakeDecoder,class Timestamp=std::nullptr_t,class Parent=std::nullptr_t,class Sink=std::nullptr_t>
void restore(File& archive,std::uint64_t start,std::span<const Record> index,Limits limits,
             unsigned threads,Path output,MakeDecoder makeDecoder,Timestamp timestamp=nullptr,
             std::span<const std::uint64_t> large={},Parent parent=nullptr,
             std::span<const std::size_t> ends={},Sink sink=nullptr) {
    const auto lane=limits.lane();
    struct Target {
        std::mutex lock;
        std::unique_ptr<File> file;
        std::size_t remaining=0;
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
    for(auto i:order) {
        const auto& r=index[i];
        if(r.offset!=pos || !r.stored || r.stored>limits.packed || r.original>limits.raw ||
           r.stored>UINT64_MAX-pos)throw std::runtime_error("invalid record range");
        pos+=r.stored;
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
    dispatch(runs.size()+batches.size(),threads,lane,limits.budget,[&] {
        return [&,b=Buffers(limits),decode=makeDecoder()](std::size_t ticket) mutable {
            const auto [piece,k]=mixWork(ticket,batches.size(),runs.size());
            if(piece) {
                const auto [first,stride,count]=batches[k];
                const auto& r=index[first];
                auto data=b.packed.first(r.stored);
                auto block=b.raw.first(r.original);
                archive.read(r.offset,data);
                (*decode)(block,0,View(data),r.digest);
                if constexpr(!std::is_same_v<Sink,std::nullptr_t>)for(std::size_t j=0;j<count;++j) {
                    const auto& info=pieces[first+j*stride];
                    auto& target=targets[info.file];
                    std::lock_guard guard(target.lock);
                    sink(info.file,info.position,View(block),!--target.remaining);
                }
                if constexpr(!std::is_same_v<Path,std::nullptr_t>)for(std::size_t j=0;j<count;++j) {
                    const auto& pieceInfo=pieces[first+j*stride];
                    const auto id=pieceInfo.file;
                    auto& t=targets[id];
                    std::lock_guard guard(t.lock);
                    if(!t.file)t.file=std::make_unique<File>(output(id),File::Mode::create);
                    t.file->write(pieceInfo.position,block);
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
            if constexpr(!std::is_same_v<Sink,std::nullptr_t>) {
                done=0;
                for(auto j=run.first;j<run.last;++j) {
                    auto i=order[j];
                    sink(i-pieces.size()+large.size(),0,View(b.raw.subspan(done,index[i].original)),true);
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
    });
}
}
