#pragma once
// Research only. Build with AST_SAIS_DIR pointing to misa77/src/suffix.
// No dependency on the suffix sorter in the application or codec.
#if defined(_MSC_VER) && !defined(__clang__)
#define __builtin_prefetch(...) ((void)0)
#endif
#include <sais.h>
#if defined(_MSC_VER) && !defined(__clang__)
#undef __builtin_prefetch
#endif

namespace audit {
struct Hit { int from=0,len=0; };
// In a sorted suffix list the best match is one of the two neighbors.
// Delete suffixes from right to left in file order, updating adjacent LCPs.
std::vector<Hit> longest(io::View b) {
    int n=int(b.size());
    if(!n)return {};
    std::vector<int> sa(n),rank(n),prev(n),next(n),lcp(n+1);
    misa77::sais_chan sorter;
    sorter.sa(b.data(),n,sa.data(),rank.data());
    for(int i=0,h=0;i<n;++i) {
        int r=rank[i];
        require(r>=0 && r<n && sa[r]==i);
        prev[r]=r-1;
        next[r]=r+1;
        if(!r){h=0;continue;}
        int j=sa[r-1];
        while(i+h<n && j+h<n && b[i+h]==b[j+h])++h;
        lcp[r]=h;
        if(h)--h;
    }
    std::vector<Hit> hits(n);
    for(int i=n-1;i>=0;--i) {
        int r=rank[i],a=prev[r],c=next[r];
        if(a>=0) {hits[i]={sa[a],lcp[r]};next[a]=c;}
        if(c<n) {
            if(lcp[c]>hits[i].len)hits[i]={sa[c],lcp[c]};
            prev[c]=a;
            lcp[c]=std::min(lcp[r],lcp[c]);
        }
    }
    return hits;
}
void selfCheck() {
    std::mt19937 rng(831);
    for(unsigned t=0;t<256;++t) {
        Vec data(t);
        for(auto& x:data)x=Byte(rng()%(1+t%13));
        auto hits=longest(data);
        for(int i=0;i<int(t);++i) {
            int best=0;
            for(int j=0;j<i;++j) {
                int h=0;
                while(i+h<int(t) && data[j+h]==data[i+h])++h;
                best=std::max(best,h);
            }
            require(best==hits[i].len);
            if(best)require(hits[i].from<i && !std::memcmp(data.data()+i,data.data()+hits[i].from,best));
        }
    }
}
struct Row {
    Id id,part,format,filter,recipe,raw,n,covered,base;
    Id missing[8]{},uniform{},near{},far{},longest{},sizes[4]{},limited[4]{};
    Id source{},target{},gap{};
};
struct Worker {
    Engine enc,dec;
    Vec frame=Vec(eng::limit+eng::header),out=Vec(eng::limit);
    Id encode(io::View b,ast::Recipe recipe,std::span<const ast::Repeat> runs) {
        auto r=enc.encode(recipe,b,frame,nullptr,runs);
        require(bool(r));
        auto d=dec.decode(io::View(frame).first(r.bytes),out);
        require(d && d.bytes==b.size() && std::equal(b.begin(),b.end(),out.begin()));
        return r.bytes;
    }
    void inspect(Row& row,io::View b,ast::Recipe recipe,std::span<const ast::Repeat> runs) {
        row.base=encode(b,recipe,runs);
        const auto matches=longest(b);
        constexpr int lengths[]={4,8,16,32,64,128,256,1024};
        int ends[8]{},n=int(b.size()),owner=0;
        Id r=0;
        for(int i=0;i<n;++i) {
            auto h=matches[i];
            if(h.len)require(h.from<i && h.len<=n-i);
            if(i+h.len>ends[4] && h.len>=64)owner=i;
            for(int k=0;k<8 && lengths[k]<=h.len;++k)ends[k]=std::max(ends[k],i+h.len);
            while(r<runs.size() && runs[r].destination+runs[r].length<=unsigned(i))++r;
            if(r<runs.size() && runs[r].destination<=unsigned(i)){++row.covered;continue;}
            for(int k=0;k<8 && ends[k]>i;++k)++row.missing[k];
            if(ends[4]<=i)continue;
            // The farthest-reaching interval seen so far supplies an exact
            // match even when a previously supplied run splits that interval.
            Id until=r<runs.size()?std::min(Id(ends[4]),Id(runs[r].destination)):Id(ends[4]);
            if(until-Id(i)>row.gap) {
                row.gap=until-i;
                row.target=i;
                row.source=matches[owner].from+(i-owner);
            }
            auto best=matches[owner];
            row.longest=std::max(row.longest,Id(best.len));
            auto dist=owner-best.from;
            if(dist==1)++row.uniform;
            else if(dist<1024)++row.near;
            else ++row.far;
        }
        require(row.uniform+row.near+row.far==row.missing[4]);
        if(row.gap)require(row.source<row.target && row.target+row.gap<=b.size() &&
            !std::memcmp(b.data()+row.source,b.data()+row.target,row.gap));
        // Independent greedy parses. Preserve the actual codec for the
        // baseline, route supplied runs using the same AST contract.
        for(int k=0;k<4;++k) {
            int minimum=16<<k;
            std::vector<ast::Repeat> batch;
            Id used=0;
            for(int i=0;i<n;) {
                auto h=matches[i];
                if(h.len<minimum){++i;continue;}
                if(batch.size()==ast::repeatLimit){row.limited[k]=1;break;}
                batch.push_back({unsigned(h.from),unsigned(i),unsigned(h.len)});
                used+=h.len;
                i+=h.len;
            }
            if(batch.empty()){row.sizes[k]=row.base;continue;}
            auto route=recipe;
            if(batch.size()<=4 && used*100>=98*b.size())route=ast::Recipe::match;
            else if(route==ast::Recipe::store || route==ast::Recipe::lz4 || route==ast::Recipe::match)
                route=ast::Recipe::fast_entropy;
            row.sizes[k]=encode(b,route,batch);
        }
    }
};
void runAudit(const Inputs& input,const Order& disk,unsigned workers) {
    selfCheck();
    auto plan=ast::planBodies(disk.size(),[&](Id i)->io::View{return input[disk[i]];},
                              limits.raw,limits.group,11,workers,eng::limit);
    std::vector<std::vector<Row>> rows(plan.ends.size());
    std::atomic<Id> next{};
    std::vector<std::future<void>> tasks;
    for(unsigned w=0;w<workers;++w)tasks.push_back(std::async(std::launch::async,[&] {
        Worker worker;
        Vec window(limits.raw),tmp(eng::limit),commands(eng::limit);
        auto refs=std::make_unique<ast::References>();
        ast::RepeatSession session;
        for(Id g;(g=next.fetch_add(1))<rows.size();) {
            refs->reset();
            Id pos=0;
            for(Id j=g?plan.ends[g-1]:0;j<plan.ends[g];++j) {
                auto id=disk[plan.order[j]];
                auto& src=input[id];
                std::copy(src.begin(),src.end(),window.begin()+pos);
                auto record=ast::recordPlan(io::View(window).first(pos),src);
                if(record.kind!=ast::RecordKind::normal) {
                    Row row{id,0,0,255,0,src.size(),0,0,record.kind==ast::RecordKind::tiny?1+src.size():record.kind==ast::RecordKind::uniform?2u:5u};
                    for(auto& s:row.sizes)s=row.base;
                    rows[g].push_back(row);
                } else {
                    ast::Format hint=ast::Format::unknown;
                    for(Id at=0;at<src.size();at+=eng::limit) {
                        auto raw=io::View(src).subspan(at,std::min(eng::limit,src.size()-at));
                        auto p=ast::analyze(raw,hint);
                        if(!at)hint=p.format;
                        auto recipe=p.recipe();
                        auto block=raw;
                        std::span<const ast::Repeat> runs;
                        Id overhead=5;
                        if(p.filter!=ast::Filter::none) {
                            require(ast::forward(p.filter,raw,io::Data(tmp).first(raw.size())));
                            block=io::View(tmp).first(raw.size());
                        } else if(raw.size()>=160) {
                            auto m=refs->split(io::View(window).first(pos+at),raw,tmp,commands,session.plan);
                            if(m.metadata){block=io::View(tmp).first(m.literals);overhead+=m.metadata+2;}
                            runs=session.select(block.size(),recipe);
                        }
                        Row row{id,at/eng::limit,Id(p.format),Id(p.filter),Id(recipe),raw.size(),block.size(),0,0};
                        worker.inspect(row,block,recipe,runs);
                        row.base+=overhead;
                        for(auto& s:row.sizes)s+=overhead;
                        rows[g].push_back(row);
                    }
                }
                pos+=src.size();
            }
        }
    }));
    for(auto& t:tasks)t.get();
    std::puts("id,block,format,filter,recipe,raw,engine,covered,base,m4,m8,m16,m32,m64,m128,m256,m1024,d1,d2_1023,d1024,longest,b16,b32,b64,b128,cap16,cap32,cap64,cap128,source,target,gap");
    for(auto& group:rows)for(auto& r:group) {
        std::printf("%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu",r.id,r.part,r.format,r.filter,r.recipe,r.raw,r.n,r.covered,r.base);
        for(auto x:r.missing)std::printf(",%zu",x);
        std::printf(",%zu,%zu,%zu,%zu",r.uniform,r.near,r.far,r.longest);
        for(auto x:r.sizes)std::printf(",%zu",x);
        for(auto x:r.limited)std::printf(",%zu",x);
        std::printf(",%zu,%zu,%zu\n",r.source,r.target,r.gap);
    }
}
}
