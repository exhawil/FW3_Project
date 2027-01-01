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
inline Counts windowPack(resident::Borrowed& src,auto& dst,auto& pool,unsigned depth){
    need(depth>=2 && depth<=4);
    struct Window{
        Batch batches[4];Counts part[4]; size_t count=0;
        void plan(View input){
            count=0;
            while(!input.empty()){
                auto v=input.first(std::min(input.size(),groupBytes));
                input=input.subspan(v.size());
                need(count<4);
                part[count]={};batches[count].plan(v,part[count]);++count;
            }
            auto prepare=[&](size_t i){
                Scout scout;
                auto jobs=std::span(batches[i].jobs);
                while(!jobs.empty()){
                    auto range=jobs.first(std::min(cohort,jobs.size()));
                    if(scanGroup(range,Full4))scout.scan<509,true,true,true,true,16,4096>(range,[](U){});
                    jobs=jobs.subspan(range.size());
                }
            };
            std::future<void> tasks[3];
            for(size_t i=1;i<count;++i)tasks[i-1]=std::async(std::launch::async,prepare,i);
            prepare(0);
            for(size_t i=1;i<count;++i)tasks[i-1].get();
        }
    };
    Window a,b;auto* now=&a;auto* spare=&b;
    Counts stats;std::vector<Job> jobs;
    std::vector<Out> targets;
    std::array<std::unique_ptr<B[]>,slots*4> storage;
    uint64_t left=src.left(),tag=left^fileMagic;
    emit(dst,fileMagic);emit(dst,left);
    auto take=[&]{return src.borrow(std::min<size_t>(src.left(),groupBytes*depth));};
    if(left)now->plan(take());
    while(now->count){
        std::future<void> future;
        if(src.left())future=std::async(std::launch::async,&Window::plan,spare,take());
        jobs.clear();targets.clear();
        for(size_t i=0;i<now->count;++i){
            auto& b=now->batches[i];auto& s=now->part[i];
            stats.jobs+=s.jobs;stats.cuts+=s.cuts;stats.reused+=s.reused;stats.saved+=s.saved;
            for(auto& j:b.jobs){
                auto& ptr=storage[jobs.size()];
                if(!ptr)ptr=std::make_unique_for_overwrite<B[]>(room+header);
                j.packet={ptr.get(),room+header};
                jobs.push_back(j);
            }
        }
        pool.run(jobs,Prepared,true,nullptr,true);
        size_t index=0;
        for(size_t i=0;i<now->count;++i){
            auto& b=now->batches[i];
            for(auto& j:b.jobs){
                j=jobs[index++];
                if(linkedKind(j.wire()[11])){++stats.links;stats.omitted+=j.borrow.length;}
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
        future.get();std::swap(now,spare);
    }
    emit(dst,~tag);return stats;
}
}
