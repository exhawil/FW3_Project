#pragma once
#include "history_audit.hpp"
// Every 160-byte raw window in each file. Partition by fingerprint, confirm
// full equality, keep the most recent *previous file* with an equal window.
// No raw data or samples are written to the report.
namespace cross_audit {
using Index=std::uint32_t;
constexpr Id width=160,parts=256;
inline U key(const Byte* p) {
    U x=0;
    for(Id i=0;i<width;i+=8) {
        U v;
        std::memcpy(&v,p+i,8);
        x=std::rotl(x^v,19)*0x9e3779b97f4a7c15ULL;
    }
    return x^(x>>29);
}
struct File {Index start,end;Id id,group;};
struct Node {Index pos,prior,next;};
void scan(const Inputs& input,const Order& disk,unsigned workers,bool compare=false,bool edges=false) {
    auto plan=ast::planBodies(disk.size(),[&](Id i)->io::View{return input[disk[i]];},
                              limits.raw,limits.group,11,workers,eng::limit);
    std::vector<File> files;
    Id sum=0;
    for(auto& data:input)sum+=data.size();
    require(sum<UINT32_MAX);
    Vec all,flags(sum);
    all.reserve(sum);
    auto refs=std::make_unique<ast::References>();
    Vec lit(eng::limit),cmd(eng::limit);
    ast::RepeatPlan repeats;
    auto get=[](const Byte* p)->Id{return Id(p[0])|(Id(p[1])<<8)|(Id(p[2])<<16);};
    for(Id g=0;g<plan.ends.size();++g) {
        refs->reset();
        auto groupStart=all.size();
        for(Id i=g?plan.ends[g-1]:0;i<plan.ends[g];++i) {
            auto id=disk[plan.order[i]];
            auto& src=input[id];
            Id start=all.size();
            all.insert(all.end(),src.begin(),src.end());
            files.push_back({Index(start),Index(all.size()),id,g});
            auto history=[&](Id at){return io::View(all).subspan(groupStart,start+at-groupStart);};
            if(ast::recordPlan(history(0),src).kind!=ast::RecordKind::normal) {
                std::fill(flags.begin()+start,flags.begin()+all.size(),Byte(4));
                continue;
            }
            ast::Format hint=ast::Format::unknown;
            for(Id at=0;at<src.size();at+=eng::limit) {
                auto block=io::View(src).subspan(at,std::min(eng::limit,src.size()-at));
                auto p=ast::analyze(block,hint);
                if(!at)hint=p.format;
                if(p.filter!=ast::Filter::none || block.size()<160)continue;
                auto m=refs->split(history(at),block,lit,cmd,repeats);
                Id pos=0;
                for(Id j=0;j<m.metadata;j+=9) {
                    pos+=get(cmd.data()+j);
                    auto len=get(cmd.data()+j+6);
                    require(pos+len<=block.size());
                    std::fill_n(flags.begin()+start+at+pos,len,Byte(4));
                    pos+=len;
                }
                if(!repeats.runs().empty()) {
                    Id k=0,offset=0;
                    for(Id j=0;j<block.size() && k<repeats.runs().size();++j) {
                        auto& f=flags[start+at+j];
                        if(f)continue;
                        auto r=repeats.runs()[k];
                        if(offset>=r.destination)f=4;
                        if(++offset==r.destination+r.length)++k;
                    }
                    require(k==repeats.runs().size());
                }
            }
        }
    }
    std::vector<Index> sources(edges?sum:0);
    std::array<std::vector<Index>,parts> buckets;
    for(auto& b:buckets)b.reserve(sum/parts+1);
    for(auto f:files)for(Id i=f.start;i+width<=f.end;++i)
        buckets[key(all.data()+i)&(parts-1)].push_back(Index(i));
    std::atomic<Id> next{};
    std::vector<std::future<void>> tasks;
    for(unsigned t=0;t<workers;++t)tasks.push_back(std::async(std::launch::async,[&] {
        for(Id b;(b=next.fetch_add(1))<parts;) {
            auto& positions=buckets[b];
            std::vector<Index> table(std::bit_ceil(positions.size()),UINT32_MAX);
            std::vector<Node> nodes;
            nodes.reserve(positions.size());
            Id file=0;
            for(auto i:positions) {
                while(i>=files[file].end)++file;
                auto f=files[file];
                auto h=(key(all.data()+i)>>8)&(table.size()-1);
                auto node=table[h];
                while(node!=UINT32_MAX && std::memcmp(all.data()+nodes[node].pos,all.data()+i,width))
                    node=nodes[node].next;
                if(node==UINT32_MAX) {
                    nodes.push_back({i,UINT32_MAX,table[h]});
                    table[h]=Index(nodes.size()-1);
                } else {
                    auto& entry=nodes[node];
                    if(entry.pos<f.start){entry.prior=entry.pos;entry.pos=i;}
                    if(entry.prior!=UINT32_MAX) {
                        auto first=f.group?plan.ends[f.group-1]:0;
                        flags[i]|=Byte(entry.prior>=files[first].start?1:2);
                        if(edges && (flags[i]&2))sources[i]=entry.prior;
                    }
                }
            }
        }
    }));
    for(auto& task:tasks)task.get();
    Inputs missing;
    if(edges)std::puts("target,source,bytes,eligible,offset,prior");
    else if(compare)missing.resize(input.size());
    else std::puts("id,group,raw,covered,within,outside,within_uncovered,outside_uncovered");
    for(auto f:files) {
        if(compare)missing[f.id].resize(f.end-f.start);
        Id end1=0,end2=0,covered=0,in=0,out=0,u=0,v=0;
        struct Edge {Id count=0,offset=0,prior=0;};
        std::vector<Edge> weights(edges?files.size():0);
        Id owner=0,origin=0;
        for(Id i=f.start;i<f.end;++i) {
            if(flags[i]&1)end1=i+width;
            if(flags[i]&2) {
                end2=i+width;
                if(edges) {
                    origin=sources[i];
                    if(origin<files[owner].start || origin>=files[owner].end)
                        owner=std::lower_bound(files.begin(),files.end(),origin,
                            [](File x,Id pos){return x.end<=pos;})-files.begin();
                }
            }
            bool known=flags[i]&4;
            covered+=known;
            if(i<end1){++in;u+=!known;}
            else if(i<end2){++out;v+=!known;}
            if(edges && !known && i>=end1 && i<end2) {
                auto& e=weights[owner];
                if(!e.count){e.offset=i-f.start;e.prior=origin+width+i-end2-files[owner].start;}
                ++e.count;
            }
            if(compare && !known)missing[f.id][i-f.start]=i<end1?1:i<end2?2:0;
        }
        if(edges) {
            for(Id k=0;k<weights.size();++k)if(auto e=weights[k];e.count) {
                auto other=files[k];
                bool ok=!ast::independentRecord(f.end-f.start,limits.raw) &&
                        !ast::independentRecord(other.end-other.start,limits.raw);
                std::printf("%zu,%zu,%zu,%d,%zu,%zu\n",f.id,other.id,e.count,int(ok),e.offset,e.prior);
            }
        } else if(!compare)std::printf("%zu,%zu,%u,%zu,%zu,%zu,%zu,%zu\n",f.id,f.group,f.end-f.start,covered,in,out,u,v);
    }
    if(compare)history_audit::compare(input,disk,workers,missing);
}
}
