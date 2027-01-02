#pragma once
// Resident input only. Keep each group's reference namespace and byte layout
// unchanged, but let the workers start another group before the tail finishes.
namespace ast3 {
// Require at least two complete groups before paying for concurrent planning.
inline unsigned chooseDepth(View data, unsigned workers){
    if(workers<8 || data.size()<2*groupBytes)return 0;
    unsigned dense=0;
    constexpr size_t count=32;
    for(size_t j=0;j<count;++j){
        auto at=((data.size()-frame)/(count-1))*j;
        dense+=spread(data.subspan(at,frame))>=8192;
    }
    if(!dense)return 0;
    if(dense<count/2 || data.size()<=2*groupBytes)return 2;
    return data.size()<=3*groupBytes?3:4;
}
inline Counts windowPack(resident::Borrowed& src,auto& dst,auto& pool,unsigned depth,bool ranked){
    need(depth>=2 && depth<=4);
    struct Window{
        Batch batches[4];Counts part[4]; size_t count=0;
        void plan(View input,bool parallel,fringe::Budget width,decltype(&pool) team){
            count=0; View slices[4];
            while(!input.empty()){
                auto v=input.first(std::min(input.size(),groupBytes));
                input=input.subspan(v.size());
                need(count<4);
                part[count]={};slices[count]=v;
                if(!parallel)batches[count].plan(v,part[count],width);
                ++count;
            }
            if(team){
                if(parallel)team->parallelFor(count,[&](size_t i){batches[i].plan(slices[i],part[i],width);});
                struct Row{View x;U lane;U* dest;size_t part;};
                std::vector<Row> rows;
                std::vector<std::unique_ptr<U[]>> storage;
                struct Piece{size_t i;std::span<Job> range;U* table;};
                std::vector<Piece> tasks;
                for(size_t i=0;i<count;++i){
                    auto jobs=std::span(batches[i].jobs);
                    while(!jobs.empty()){
                        auto range=jobs.first(std::min(cohort,jobs.size()));
                        if(scanGroup(range,Full4)){
                            auto& table=storage.emplace_back(std::make_unique_for_overwrite<U[]>(range.size()*Scout::cap));
                            tasks.push_back({i,range,table.get()});
                            for(U j=0;j<range.size();++j)if(Scout::structured(range[j].raw))
                                rows.push_back({range[j].raw,j,table.get()+j*Scout::cap,tasks.size()-1});
                        }
                        jobs=jobs.subspan(range.size());
                    }
                }
                team->parallelFor(rows.size(),[&](size_t i){auto r=rows[i];Scout::prime(r.x,r.lane,r.dest);});
                std::vector<Scout> scouts(tasks.size());
                team->parallelFor(tasks.size(),[&](size_t i){
                    auto t=tasks[i];scouts[i].resolve(t.range,t.table);
                });
                team->parallelFor(rows.size(),[&](size_t i){
                    auto r=rows[i];auto t=tasks[r.part];
                    Scout scout;
                    scout.scan<509,true,true,true,true,16,4096,true>(t.range,[](U){},t.table,r.lane);
                });
                for(size_t k=0;k<tasks.size();++k){
                    auto t=tasks[k];Scout::commit(t.range);
                    batches[t.i].prefix.keep(slices[t.i],t.range,scouts[k],width.history);
                }
                return;
            }
            auto prepare=[&](size_t i){
                if(parallel)batches[i].plan(slices[i],part[i],width);
                Scout scout;
                auto jobs=std::span(batches[i].jobs);
                while(!jobs.empty()){
                    auto range=jobs.first(std::min(cohort,jobs.size()));
                    if(scanGroup(range,Full4)){
                        scout.scan<509,true,true,true,true,16,4096>(range,[](U){});
                        batches[i].prefix.keep(slices[i],range,scout,width.history);
                    }
                    jobs=jobs.subspan(range.size());
                }
            };
            std::future<void> tasks[3];
            for(size_t i=1;i<count;++i)tasks[i-1]=std::async(std::launch::async,prepare,i);
            prepare(0);
            for(size_t i=1;i<count;++i)tasks[i-1].get();
        }
    };
    Prefix retained;
    Window a,b;auto* now=&a;auto* spare=&b;
    Counts stats;std::vector<Job> jobs;
    std::vector<Out> targets;
    std::array<std::unique_ptr<B[]>,slots*4> storage;
    uint64_t left=src.left(),tag=left^fileMagic;
    emit(dst,fileMagic);emit(dst,left);
    auto take=[&]{return src.borrow(std::min<size_t>(src.left(),groupBytes*depth));};
    if(left)now->plan(take(),ranked,pool.wordWidth(),pool.parallelScout?&pool:nullptr);
    while(now->count){
        std::future<void> future;
        if(src.left())future=std::async(std::launch::async,&Window::plan,spare,take(),ranked,pool.wordWidth(),nullptr);
        jobs.clear();targets.clear();
        for(size_t i=0;i<now->count;++i){
            auto& b=now->batches[i];auto& s=now->part[i];
            stats.jobs+=s.jobs;stats.cuts+=s.cuts;stats.reused+=s.reused;stats.saved+=s.saved;
            auto& prefix=i?now->batches[i-1].prefix:retained;
            for(auto& j:b.jobs){
                if(prefix.slots && b.prefix.slots)j.prefix=&prefix;
                auto& ptr=storage[jobs.size()];
                if(!ptr)ptr=std::make_unique_for_overwrite<B[]>(room+header);
                j.packet={ptr.get(),room+header};
                jobs.push_back(j);
            }
        }
        pool.run(jobs,Prepared,true,nullptr,true,ranked,depth==3);
        size_t index=0;
        for(size_t i=0;i<now->count;++i){
            auto& b=now->batches[i];
            for(auto& j:b.jobs){
                j=jobs[index++];
                if(linkedKind(j.wire()[11]) || pastKind(j.wire()[11])){++stats.links;stats.omitted+=j.borrow.length;}
            }
            emit(dst,U(b.count));size_t k=0;
            for(size_t j=0;j<b.count;++j){
                auto& code=b.codes[j];
                auto& item=b.jobs[code&alias?code^alias:k++];
                if(!code)code=U(item.length);
                dst.charge(item.raw.size(),code&alias?0:code);
            }
            need(k==b.jobs.size());
            dst.write({(const B*)b.codes.data(),4*b.count});
            tag=b.stamp(tag);emit(dst,tag);
            for(auto& j:b.jobs)targets.push_back(dst.reservePackets(j.length));
        }
        pool.publish(targets);
        if(!future.valid())break;
        retained=std::move(now->batches[now->count-1].prefix);
        future.get();std::swap(now,spare);
    }
    emit(dst,~tag);return stats;
}
}
