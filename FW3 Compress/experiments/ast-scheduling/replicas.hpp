#pragma once
#include "tree.hpp"
#include "records.hpp"
#include "replica_windows.hpp"
#include <numeric>
#include <string_view>
#include <unordered_map>

namespace fw3::ast::io {
// Shared columns are contiguous by leaf. Local columns follow in their
// original folder order. The same mapping drives metadata and saved reads.
struct ReplicaLayout {
    bool transpose=false;
    std::vector<std::size_t> sharedBefore;
    std::size_t destination(std::size_t offset,std::size_t columns,std::size_t copies) const {
        if(!transpose)return offset;
        const auto column=offset%columns,folder=offset/columns;
        if(sharedBefore.empty())return column*copies+folder;
        const auto rank=sharedBefore[column],shared=sharedBefore.back();
        if(sharedBefore[column+1]!=rank)return rank*copies+folder;
        return shared*copies+folder*(columns-shared)+column-rank;
    }
};

class ReplicaSamples {
    // The low bit is the scheduling decision. Mark measured columns so
    // guesses never become evidence for other guesses.
    static constexpr std::size_t measured=2;
    static void fillGaps(std::span<std::size_t> flags) {
        std::size_t seen=0,last=0,gap=0,changes=0,cut=0,left=0;
        for(std::size_t i=0;i<flags.size();++i)if(flags[i]&measured) {
            gap=std::max(gap,i-last);
            if(seen && flags[last-1]!=flags[i]) {
                ++changes;
                cut=last+(i-last)/2;
                left=seen;
            }
            ++seen;
            last=i+1;
        }
        if(seen<16 || std::max(gap,flags.size()-last)>flags.size()/8)return;
        // One transition, with evidence on both sides of the boundary.
        if(changes==1 && left>=6 && seen-left>=6) {
            const auto right=flags[last-1]&1u;
            for(std::size_t i=0;i<flags.size();++i)
                if(!(flags[i]&measured))flags[i]=right^(i<cut);
            return;
        }
        // A periodic layout must explain every observation. Require four
        // independent confirmations at each position in the cycle.
        for(std::size_t period=2;period<=8 && 4*period<=seen;++period) {
            std::size_t pattern[8]{},count[8]{};
            bool valid=true;
            for(std::size_t i=0;i<flags.size();++i)if(flags[i]&measured) {
                const auto slot=i%period;
                if(count[slot] && pattern[slot]!=flags[i]) {valid=false;break;}
                pattern[slot]=flags[i];
                ++count[slot];
            }
            if(!valid || *std::min_element(count,count+period)<4)continue;
            for(std::size_t i=0;i<flags.size();++i)
                if(!(flags[i]&measured))flags[i]=pattern[i%period]&1u;
            return;
        }
    }
    std::vector<std::unique_ptr<std::uint8_t[]>> buffers;
    std::vector<Prefetched> samples;
    std::size_t remaining=8u<<20;
    std::size_t probes=0;
    template<class Input>
    static constexpr bool resident=std::is_same_v<std::invoke_result_t<Input&,std::size_t>,View> ||
                                   std::is_same_v<std::invoke_result_t<Input&,std::size_t>,MemoryInput>;
    static View read(std::size_t id,std::size_t size,auto& input,std::uint8_t* bytes) {
        View data;
        if constexpr(std::is_same_v<decltype(input(id)),View>)data=input(id);
        else if constexpr(std::is_same_v<decltype(input(id)),MemoryInput>)data=input(id).data;
        else {
            File file(input(id),File::Mode::read);
            if(file.size()!=size)throw std::length_error("replica input size changed");
            file.read(0,{bytes,size});
            file.close();
            data={bytes,size};
        }
        if(data.size()!=size)throw std::length_error("replica input size changed");
        return data;
    }
    template<class Input>
    View sample(std::size_t pos,std::size_t size,std::span<const std::size_t> files,Input& input) {
        std::uint8_t* bytes=nullptr;
        if constexpr(!resident<Input>)
            bytes=buffers.emplace_back(std::make_unique_for_overwrite<std::uint8_t[]>(size)).get();
        auto data=read(files[pos],size,input,bytes);
        samples.push_back({pos,data});
        remaining-=size;
        ++probes;
        return data;
    }
    template<class Input>
    ReplicaLayout refine(std::span<const std::size_t> files,std::size_t row,std::size_t columns,
                         std::size_t copies,std::size_t size,Input& input,auto similar,
                         unsigned workers,std::size_t first,bool majority,unsigned votes) {
        ReplicaLayout plan;
        auto& ranks=plan.sharedBefore;
        ranks.resize(columns+1);
        const auto capacity=std::min(remaining/size,512-samples.size())/2;
        std::vector<std::size_t> missing;
        if(columns<=capacity) {
            // Compare the first two folders, reusing every earlier read.
            missing.reserve(columns*2);
            for(std::size_t i=0;i<columns*2;++i)missing.push_back(row+i);
        } else {
            // Preserve the initial vote for unobserved leaves. Every pair
            // already in the cache supplies an individual decision.
            std::fill(ranks.begin()+1,ranks.end(),std::size_t(majority));
            for(auto i=first;i<samples.size();i+=2) {
                const auto col=samples[i].position-row;
                ranks[col+1]=measured|((votes>>((i-first)/2))&1u);
            }
            // Spread adjacent pairs of leaves across the run to avoid
            // sampling only one parity. Rotate the source folders as well.
            const auto blocks=(capacity+1)/2;
            for(std::size_t j=0;j<blocks;++j) {
                const auto start=j*columns/blocks,end=(j+1)*columns/blocks;
                const auto folder=j%copies;
                const auto other=(folder+1+copies/3)%copies;
                for(std::size_t k=0,taken=0;k<end-start && taken<2 && missing.size()<2*capacity;++k) {
                    const auto col=start+((end-start)/2+k)%(end-start);
                    if(ranks[col+1]&measured)continue;
                    missing.push_back(row+folder*columns+col);
                    missing.push_back(row+other*columns+col);
                    ++taken;
                }
            }
        }
        // Partition reads before dispatch so workers cannot resize the cache.
        std::vector<View> data(missing.size());
        const auto full=columns<=capacity;
        std::vector<std::size_t> jobs;
        if(full)for(auto i=first;i<samples.size();++i) {
            const auto pos=samples[i].position-row;
            if(pos<data.size())data[pos]=samples[i].data;
        }
        for(std::size_t i=0;i<data.size();++i)if(data[i].empty())jobs.push_back(i);
        const auto bytes=size*jobs.size();
        std::uint8_t* base=nullptr;
        if constexpr(!resident<Input>)
            base=buffers.emplace_back(std::make_unique_for_overwrite<std::uint8_t[]>(bytes)).get();
        dispatch(jobs.size(),resident<Input>?1:workers,1,12,[&] {
            return [&](std::size_t i) {
                const auto pos=jobs[i];
                data[pos]=read(files[missing[pos]],size,input,base?base+i*size:nullptr);
            };
        });
        remaining-=bytes;
        for(auto pos:jobs)samples.push_back({missing[pos],data[pos]});
        if(full) {
            for(std::size_t i=0;i<columns;++i)ranks[i+1]=similar(data[i],data[columns+i]);
        } else {
            for(std::size_t i=0;i<data.size();i+=2)
                ranks[1+(missing[i]-row)%columns]=measured+similar(data[i],data[i+1]);
            fillGaps(std::span(ranks).subspan(1));
            for(auto& value:ranks)value&=1;
        }
        std::partial_sum(ranks.begin(),ranks.end(),ranks.begin());
        plan.transpose=ranks.back()!=0;
        if(!plan.transpose || ranks.back()==columns)ranks.clear();
        return plan;
    }
public:
    ReplicaLayout plan(std::span<const std::size_t> files,std::size_t row,std::size_t columns,
                std::size_t copies,std::size_t size,auto& input,auto similar,unsigned workers) {
        // Bound serial I/O even across many different size runs. Probe
        // different columns and generations, stopping on a clear majority.
        const auto pairs=std::min<std::size_t>({3,columns,remaining/size/2});
        if(!pairs || probes+2*pairs>32 || samples.size()+2*pairs>512)return {};
        const auto first=samples.size();
        const bool sparse=pairs==3 && columns>=12 &&
            (columns>remaining/size/2-pairs || samples.size()+2*(columns+pairs)>512);
        unsigned hits=0,votes=0,phases=0;
        for(std::size_t i=0;i<pairs;++i) {
            auto column=columns*(2*i+1)/(2*pairs);
            // Avoid a stride divisible by two or three. Both can hide
            // short repeating layouts from the initial majority vote.
            if(i==1 && columns>=6) {
                const auto start=columns/(2*pairs);
                if((column-start)%2==0)++column;
                if(sparse && (column-start)%3==0)column-=2;
            }
            if(sparse && i==2)while(phases&(1u<<(column%3)))--column;
            phases|=1u<<(column%3);
            const auto a=row+column;
            const auto b=a+(copies-1-i%(copies-1))*columns;
            const auto left=sample(a,size,files,input);
            const auto right=sample(b,size,files,input);
            if(similar(left,right)) {
                ++hits;
                votes|=1u<<i;
            }
            if(!sparse && (hits>pairs/2 || hits+pairs-i-1<=pairs/2))break;
        }
        ReplicaLayout plan{hits>pairs/2,{}};
        if(hits && hits<(samples.size()-first)/2)
            plan=refine(files,row,columns,copies,size,input,similar,workers,first,plan.transpose,votes);
        if(plan.transpose)for(auto i=first;i<samples.size();++i) {
            const auto offset=samples[i].position-row;
            samples[i].position=row+plan.destination(offset,columns,copies);
        }
        std::sort(samples.begin()+first,samples.end(),[](auto a,auto b){return a.position<b.position;});
        return plan;
    }
    // Each virtual column is one leaf name, even when different folders
    // omitted different names. Rebase cached reads on rejection as well.
    ReplicaLayout mapped(std::span<const std::size_t> files,std::span<const std::size_t> source,
                         std::size_t columns,std::size_t size,
                         auto& input,auto similar,unsigned workers) {
        const auto first=samples.size();
        std::vector<std::size_t> ids;
        ids.reserve(source.size());
        for(auto pos:source)ids.push_back(files[pos]);
        auto layout=plan(ids,0,columns,ids.size()/columns,size,input,similar,workers);
        // plan() already mapped accepted reads to their destination in
        // the virtual matrix. The final packing pass maps those slots.
        for(auto& s:std::span(samples).subspan(first))s.position=source[s.position];
        return layout;
    }
    void relocate(std::size_t row,std::span<const std::size_t> destinations) {
        for(auto& s:samples)if(s.position>=row && s.position-row<destinations.size())
            s.position=destinations[s.position-row];
    }
    std::span<const Prefetched> views() {
        // Different multiplicities can occupy interleaved physical slots.
        auto less=[](auto a,auto b){return a.position<b.position;};
        if(!std::is_sorted(samples.begin(),samples.end(),less))std::sort(samples.begin(),samples.end(),less);
        return samples;
    }
};

// A few missing or renamed files should not separate all other revisions.
// Only inspect neighbouring rows with substantial overlap. Bucket by copy
// count so the existing rectangular sampler still compares the same leaf.
inline std::size_t alignReplicas(std::size_t row,std::size_t next,std::size_t end,std::size_t width,
                                auto leaf,auto endFolder,auto apply) {
    constexpr auto maxRows=replicaRows;
    using Text=decltype(leaf(row));
    const auto columns=next-row;
    std::unordered_map<Text,std::size_t> base;
    base.reserve(columns);
    for(auto i=row;i<next;++i)base.emplace(leaf(i),i-row);
    auto stop=next;
    for(std::size_t n=1;n<maxRows && end-stop>=width;++n) {
        const auto last=endFolder(stop,end);
        if(last-stop<width || std::min(columns,last-stop)*4<std::max(columns,last-stop)*3)break;
        std::size_t common=0;
        for(auto i=stop;i<last;++i)common+=base.contains(leaf(i));
        if(common*4<std::max(columns,last-stop)*3)break;
        stop=last;
    }
    if(stop==next)return next;
    // Link occurrences in input order. Do not sort paths or repeatedly
    // rescan the same directory prefix during comparisons.
    struct Chain {std::size_t last,count;};
    std::vector<Chain> names;
    names.reserve(columns);
    for(auto i=row;i<next;++i)names.push_back({i,1});
    std::vector<std::size_t> previous(stop-row,SIZE_MAX);
    for(auto i=next;i<stop;++i) {
        const auto [it,added]=base.try_emplace(leaf(i),names.size());
        if(added)names.push_back({i,1});
        else {
            auto& chain=names[it->second];
            previous[i-row]=chain.last;
            chain.last=i;
            ++chain.count;
        }
    }
    std::array<std::vector<std::size_t>,maxRows+1> buckets;
    for(auto [last,count]:names)if(count>=2 && count<=maxRows)buckets[count].push_back(last);
    for(auto count=maxRows;count>=2;--count) {
        const auto& starts=buckets[count];
        // A shorter row can still span several windows across revisions.
        // Keep at least six names for separated comparison probes.
        if(starts.size()<std::min<std::size_t>(6,width) || starts.size()*count<=width)continue;
        std::vector<std::size_t> source(starts.size()*count);
        for(std::size_t col=0;col<starts.size();++col) {
            auto pos=starts[col];
            for(auto r=count;r>0;--r) {
                source[(r-1)*starts.size()+col]=pos;
                pos=previous[pos-row];
            }
        }
        apply(source,starts.size(),count,stop);
    }
    return stop;
}

// Repeated directory layouts can put every revision outside the history
// of the preceding one. Transpose equal-size runs only. The decoder's
// stable size sort then gives the same windows as the encoder's file IDs.
inline std::vector<std::size_t> groupReplicas(std::span<const Entry> entries,
        std::span<std::size_t> files,std::size_t window,std::size_t group,auto accept,
        ReplicaSamples& samples) {
    using Text=std::basic_string_view<std::filesystem::path::value_type>;
    std::vector<std::size_t> order;
    if(files.size()<4 || !group || !window)return order;
    auto path=[&](std::size_t i)->Text {return entries[files[i]].relative.native();};
    auto split=[](Text name) {
        auto pos=name.find_last_of(std::filesystem::path::preferred_separator);
        if constexpr(std::filesystem::path::preferred_separator!='/')
            if(pos==Text::npos)pos=name.find_last_of('/');
        return pos==Text::npos?0:pos+1;
    };
    auto endFolder=[&](std::size_t start,std::size_t end) {
        const auto first=path(start);
        auto parent=first.substr(0,split(first));
        auto i=start+1;
        for(;i<end;++i) {
            const auto next=path(i);
            if(!next.starts_with(parent) || split(next)!=parent.size())break;
        }
        return i;
    };
    for(std::size_t start=0;start<files.size();) {
        auto size=entries[files[start]].size;
        auto end=start+1;
        while(end<files.size() && entries[files[end]].size==size)++end;
        auto row=start;
        const auto sizeStart=start;
        start=end;
        if(size<512 || size>window/2)continue;
        const auto width=std::min(group,window/std::size_t(size));
        while((end-row)/2>=width) {
            auto next=endFolder(row,end);
            const auto columns=next-row;
            if(columns<width || end-next<width) {row=next;continue;}
            const auto base=split(path(row));
            while(end-next>=columns && endFolder(next,end)==next+columns) {
                const auto other=split(path(next));
                std::size_t j=0;
                while(j<columns && path(row+j).substr(base)==path(next+j).substr(other))++j;
                if(j!=columns)break;
                next+=columns;
            }
            const auto copies=(next-row)/columns;
            if(copies==1) {
                auto leaf=[&](auto i){auto name=path(i);return name.substr(split(name));};
                std::vector<std::size_t> destinations,ids;
                ReplicaWindows windows;
                bool allShared=true;
                auto apply=[&](const auto& source,auto names,auto repeats,auto stop) {
                    auto layout=accept(0,names,repeats,std::size_t(size),source);
                    if(!layout.transpose)return;
                    if(destinations.empty()) {
                        destinations.resize(stop-row,SIZE_MAX);
                        ids.reserve(stop-row);
                    }
                    const auto offset=ids.size();
                    allShared&=layout.sharedBefore.empty();
                    windows.bands[repeats]={offset,names};
                    ids.resize(offset+source.size());
                    for(std::size_t j=0;j<source.size();++j) {
                        destinations[source[j]-row]=row+offset+j;
                        ids[offset+layout.destination(j,names,repeats)]=files[source[j]];
                    }
                };
                const auto stop=alignReplicas(row,next,end,width,leaf,endFolder,apply);
                if(!ids.empty()) {
                    if(allShared)windows.pack(ids,destinations,row,width,(row-sizeStart)%width);
                    // Fill consecutive history windows first. Leave unmatched
                    // names in source order after the accepted columns.
                    if(order.empty()) {
                        order.resize(entries.size());
                        std::iota(order.begin(),order.end(),std::size_t{0});
                    }
                    for(auto pos=row;pos<stop;++pos)if(destinations[pos-row]==SIZE_MAX) {
                        destinations[pos-row]=row+ids.size();
                        ids.push_back(files[pos]);
                    }
                    samples.relocate(row,destinations);
                    for(std::size_t j=0;j<ids.size();++j)order[files[row+j]]=ids[j];
                    std::copy(ids.begin(),ids.end(),files.begin()+row);
                }
                row=stop;
                continue;
            }
            const auto plan=accept(row,columns,copies,std::size_t(size));
            if(plan.transpose) {
                if(order.empty()) {
                    order.resize(entries.size());
                    std::iota(order.begin(),order.end(),std::size_t{0});
                }
                for(std::size_t j=0;j<next-row;++j)
                    order[files[row+plan.destination(j,columns,copies)]]=files[row+j];
                for(auto& id:files.subspan(row,next-row))id=order[id];
            }
            row=next;
        }
    }
    // Preserve parent-before-child metadata even when the source catalog
    // interleaved directories and files. File ties retain their new order.
    std::stable_partition(order.begin(),order.end(),[&](auto id){return entries[id].directory;});
    return order;
}
}
