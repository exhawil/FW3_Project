#pragma once
#include "schedule.hpp"
#include <future>

namespace ast3 {
// A group has a bounded working set. Vary the frame sizes inside the
// group. Unrelated frames in subsequent groups never need a prefix.
constexpr size_t groupBytes=80u<<20,slots=48;
constexpr U alias=1u<<31;
constexpr uint64_t fileMagic=0x0001003354534146ULL;
struct Counts{size_t jobs=0,cuts=0,reused=0,saved=0,links=0,omitted=0;};
inline size_t boundary(View v){
    auto n=std::min(frame,v.size());
    if(n<grain*4)return n;
    // Require sustained evidence on both sides before moving a boundary.
    auto kind=[&](size_t j){
        auto s=v.subspan(j*grain,grain);
        auto w=weight(s);
        return w>grain*9?2:w<=grain*4?0:1;
    };
    auto a=kind(0);
    if(a==1 || kind(1)!=a)return n;
    for(size_t i=2;i+2<=n/grain;++i){
        auto b=kind(i);
        if(a+b==2 && kind(i+1)==b)return i*grain;
    }
    return n;
}
inline uint64_t anchor(View v){
    if(v.size()<64)return hash(v);
    return key(v.data())^std::rotl(key(v.data()+v.size()/2),13)^std::rotl(key(v.data()+v.size()-8),29);
}
struct Packets {
    // Only the preceding writer can own packet views. Swap the last
    // overlapping slots with its unused spares, keeping every view live.
    static constexpr size_t ahead=4;
    std::array<std::unique_ptr<B[]>,slots+ahead> storage;
    size_t previous=0;
    Out packet(size_t i){
        // Address alignment and up to one partial sector at each end.
        constexpr auto capacity=room+header+3*page;
        if(!storage[i])storage[i]=std::make_unique_for_overwrite<B[]>(capacity);
        return {storage[i].get(),capacity};
    }
    void bind(std::span<Job> jobs,size_t predict=SIZE_MAX){
        need(jobs.size()<=slots);
        const size_t overlap=std::min(previous,jobs.size());
        const size_t blocked=overlap-std::min(ahead,overlap);
        std::array<size_t,slots> release{};
        for(size_t i=blocked;i<overlap;++i)
            std::swap(storage[i],storage[slots+overlap-i-1]);
        if(blocked){
            struct Rank {size_t index; U score;};
            std::array<Rank,slots> rank;
            for(size_t i=0;i<jobs.size();++i)rank[i]={i,weight(jobs[i].raw)};
            std::sort(rank.begin(),rank.begin()+jobs.size(),[](Rank a,Rank b){
                return a.score!=b.score?a.score>b.score:a.index<b.index;
            });
            // Assign free storage first, then in the previous writer's release order.
            // Move owners only. Release numbers follow the physical allocation.
            std::array<std::unique_ptr<B[]>,slots> owners;
            for(size_t i=0;i<jobs.size();++i){
                size_t m=(i+blocked)%jobs.size();
                auto k=rank[i].index;
                owners[k]=std::move(storage[m]);
                if(m<blocked)release[k]=m+1;
            }
            for(size_t i=0;i<jobs.size();++i)storage[i]=std::move(owners[i]);
        }
        for(size_t m=0;m<jobs.size();++m){
            auto storageView=packet(m);
            if(predict!=SIZE_MAX){
                // A direct frame starts 13 bytes into the codec's output.
                size_t pad=(predict-13-uintptr_t(storageView.data()))&(page-1);
                storageView=storageView.subspan(2*page+pad);
                predict=(predict+header+jobs[m].raw.size())&(page-1);
            }
            jobs[m].headroom=predict==SIZE_MAX?0:2*page;
            jobs[m].packet=storageView.first(room+header);
            jobs[m].releaseAt=release[m];
        }
        previous=jobs.size();
    }
};
inline size_t quota(View x,fringe::Budget budget){
    if(budget.width<2 || x.size()<frame || !words::choose(x))return frame;
    constexpr size_t unit=128u<<10;
    auto cap=[&](size_t width){
        size_t target=std::min<size_t>({width,x.size()/(1u<<20),slots});
        return std::min(frame,((x.size()-1)/target/unit+1)*unit);
    };
    size_t lanes=2*size_t(budget.width);
    auto standard=cap(lanes);
    // Never remove jobs if all workers have a second job.
    // Coarsen only queues that already have an incomplete wave.
    if(!budget.adaptive || lanes>slots || x.size()>(lanes-1)*standard || !fringe::repeated(x))
        return standard;
    return cap((budget.width*9+2)/5);
}
struct Batch {
    Prefix prefix;
    std::vector<Job> jobs;
    std::array<U,slots> codes{};
    size_t count=0;
    // The region experiment is instantiated only by parcel and its checks.
    template<bool regions=false,class T>
    void plan(std::span<T> data,Counts& stats,fringe::Budget width={}){
        std::array<uint64_t,slots> anchors{};
        jobs.clear();count=0;
        auto maximum=quota(data,width);
        prefix=Prefix{};
        size_t parent=0,forced=0;
        while(!data.empty()){
            need(count<slots);
            bool fresh=!parent;
            if(fresh)parent=std::min(data.size(),maximum);
            size_t n=parent;
            if(forced){
                n=forced;forced=0;
            }else if(count+1+(data.size()-parent+maximum-1)/maximum<slots){
                n=boundary(data.first(parent));
                // Reserve both optional cuts and all still-unseen frames.
                if constexpr(regions)if(fresh && count+3+(data.size()-parent+maximum-1)/maximum<=slots){
                    auto region=regionalCut(data.first(parent));
                    if(region.end){
                        need(region.begin<region.end && region.end<=parent);
                        n=region.begin?region.begin:region.end;
                        if(region.begin)forced=region.end-region.begin;
                    }
                }
            }
            need(n && n<=parent);
            stats.cuts+=n<parent;
            parent-=n;
            auto v=data.first(n);
            auto a=anchor(v);
            size_t m=0;
            for(;m<jobs.size();++m)if(anchors[m]==a && jobs[m].raw.size()==n &&
                !std::memcmp(v.data(),jobs[m].raw.data(),n))break;
            if(m<jobs.size()){
                codes[count]=alias|U(m);
                ++stats.reused;stats.saved+=n;
            }else{
                codes[count]=0;anchors[m]=a;
                jobs.push_back({v,{},{}});
                if constexpr(!std::is_const_v<T>)jobs.back().disposable=v;
            }
            ++count;data=data.subspan(n);
        }
        stats.jobs+=jobs.size();
    }
    // Bind order, lengths and the individually checked packet headers.
    uint64_t stamp(uint64_t prior)const{
        auto v=hash({(const B*)codes.data(),count*4},prior);
        for(auto& j:jobs)v=hash(j.wire().first(header),v);
        return v;
    }
};
inline void emit(auto& file,const auto& value){file.write({(const B*)&value,sizeof(value)});}
template<class T>inline T fetch(auto& file){
    T value;file.read({(B*)&value,sizeof(value)});return value;
}
template<bool regions=false>
inline Counts pack(auto& src,auto& dst,auto& pool){
    constexpr bool reserved=requires{dst.reservePackets(size_t{});src.borrow(size_t{});};
    Counts stats;
    struct InputGroup {
        std::unique_ptr<B[]> raw;
        Batch batch;
        Counts local;
    };
    InputGroup a,b;
    auto current=&a,spare=&b;
    Scout scout;
    Packets packetsOut;
    WriteFence fence;
    std::future<void> pending;
    uint64_t left=src.left();
    emit(dst,fileMagic);emit(dst,left);
    auto tag=left^fileMagic;
    // Group lengths never increase. Recycle the previous input only
    // after all jobs and packet writes for that group have completed.
    std::atomic<bool> readDone{false};
    auto load=[&](InputGroup* g,size_t n,bool prepare,bool boost){
        constexpr bool resident=requires{src.borrow(n);};
        std::conditional_t<resident,View,Out> data;
        if constexpr(resident){
            data=src.borrow(n);
            need(data.size()==n);
        }else if constexpr(requires{src.readGroup(g->raw,n,boost);}){
            data=src.readGroup(g->raw,n,boost);
            need(data.size()==n);
        }else{
            if(!g->raw)g->raw=std::make_unique_for_overwrite<B[]>(n);
            data={g->raw.get(),n};
            src.read(data,boost);
        }
        readDone.store(true,std::memory_order_relaxed);
        g->local={};
        g->batch.template plan<regions>(data,g->local,pool.wordWidth());
        if(!prepare)return;
        auto jobs=std::span<Job>(g->batch.jobs);
        while(!jobs.empty()){
            auto range=jobs.first(std::min(cohort,jobs.size()));
            if(scanGroup(range,Full4))scout.scan<509,true,true,true,true,16,4096>(range,[](U){});
            jobs=jobs.subspan(range.size());
        }
    };
    if(left)load(current,std::min<uint64_t>(left,groupBytes),false,true);
    bool first=true,boost=false;
    bool immediate=reserved;
    size_t phase=SIZE_MAX;
    if constexpr(requires{dst.alignDirect();})if(dst.alignDirect())phase=16;
    auto checked=[aligned=phase!=SIZE_MAX](const Job& j){
        need(!aligned || j.headroom>=page);
        return j.writableWire();
    };
    auto send=[&dst,aligned=phase!=SIZE_MAX](Out x){
        if constexpr(requires{dst.sendPacket(x);})if(aligned){
            // Only bind's padded slots are admitted to this path.
            dst.sendPacket({x.data()-page,x.size()+page});
            return;
        }
        dst.write(x);
    };
    while(left){
        auto n=size_t(std::min<uint64_t>(left,groupBytes));
        left-=n;
        std::future<void> next;
        if(left){
            readDone.store(false,std::memory_order_relaxed);
            next=std::async(std::launch::async,load,spare,std::min<uint64_t>(left,groupBytes),true,boost);
        }
        auto& batch=current->batch;
        auto s=current->local;
        stats.jobs+=s.jobs;stats.cuts+=s.cuts;stats.reused+=s.reused;stats.saved+=s.saved;
        if(phase!=SIZE_MAX)phase=(phase+12+4*batch.count)&(page-1);
        size_t predicted=0;
        if constexpr(reserved)if(immediate){
            packetsOut.previous=0;
            size_t tableBytes=12+4*batch.count;
            if(tableBytes<=dst.data.size()){
                auto rest=dst.data.subspan(tableBytes);
                for(auto& job:batch.jobs){
                    auto size=job.raw.size();
                    if(size<131072 || size+header>rest.size() || weight(job.raw)>size*6)break;
                    job.predicted=rest.subspan(header,size);
                    rest=rest.subspan(header+size);
                    predicted+=size+header;
                }
            }
        }
        packetsOut.bind(batch.jobs,phase);
        if(immediate)pool.run(batch.jobs,first?Full4:Prepared,true,nullptr,true);
        else pool.run(batch.jobs,first?Full4:Prepared,true,pending.valid()?&fence:nullptr);
        if(phase!=SIZE_MAX){
            std::array<size_t,slots> shifts;
            size_t index=0,total=0,moved=0;
            for(auto& work:batch.jobs){
                auto delta=(uintptr_t(work.wire().data())-phase)&(page-1);
                shifts[index++]=delta;
                total+=work.length;
                if(delta)moved+=work.length;
                phase=(phase+work.length)&(page-1);
            }
            if(total>=n*3/4 && moved>=4*frame)pool.realign({shifts.data(),index});
        }
        first=false;
        for(auto& j:batch.jobs)if(linkedKind(j.wire()[11]) || pastKind(j.wire()[11])){
            ++stats.links;stats.omitted+=j.borrow.length;
        }
        std::array<B,12+4*slots> info;
        put(info.data(),U(batch.count));
        size_t j=0;
        for(size_t i=0;i<batch.count;++i){
            auto& code=batch.codes[i];
            if(!code)code=U(batch.jobs[j++].length);
            put(info.data()+4+4*i,code);
        }
        // A packet shared by multiple files is accounted for once.
        j=0;
        for(size_t i=0;i<batch.count;++i){
            U code=batch.codes[i];
            auto& work=batch.jobs[code&alias ? code^alias : j++];
            dst.charge(work.raw.size(),code&alias ? 0 : code);
        }
        tag=batch.stamp(tag);put(info.data()+4+4*batch.count,tag);
        if(pending.valid())pending.get();
        dst.write({info.data(),12+4*batch.count});
        bool published=false;
        if constexpr(reserved)if(immediate){
            published=true;
            std::array<Out,slots> targets;
            size_t count=0;
            for(auto& work:batch.jobs)targets[count++]=dst.reservePackets(work.length);
            bool landed=true;
            for(size_t i=0;i<count && landed;++i){
                auto& job=batch.jobs[i];
                landed=job.landed && job.wire()[11]==Direct && targets[i].size()==header+job.raw.size()
                    && job.landed==targets[i].data()+header;
            }
            if(landed){
                // The encoder barrier already covers all stores and fences.
                for(size_t i=0;i<count;++i)
                    std::memcpy(targets[i].data(),batch.jobs[i].wire().data(),header);
            }else{
                pool.publish(std::span(targets).first(count));
                // A single codec lane benefits from overlapping the next
                // encode with writes. Make one transition, never reverse it
                // while a writer might still own packet buffers.
                if(pool.serial())immediate=false;
            }
            // A prediction may have extended beyond the real end of the
            // group. Never leave raw source material in private spare space.
            if(predicted){
                size_t actual=0;
                for(auto& job:batch.jobs)actual+=job.length;
                if(actual<predicted){
                    need(predicted-actual<=dst.data.size());
                    std::memset(dst.data.data(),0,predicted-actual);
                }
            }
        }
        if(!published && left){
            std::array<Out,slots> packets{};
            size_t count=0;
            for(auto& work:batch.jobs)packets[count++]=checked(work);
            fence.begin();
            pending=std::async(std::launch::async,[send,&fence,packets,count]{
                try{
                    for(size_t i=0;i<count;++i){
                        send(packets[i]);fence.publish(i+1);
                    }
                }catch(...){fence.publish(SIZE_MAX);throw;}
                fence.publish(SIZE_MAX);
            });
        }else if(!published)for(auto& work:batch.jobs)send(checked(work));
        if(left){
            // A scheduling hint only. Late planning or search needs no extra readers.
            boost=!readDone.load(std::memory_order_relaxed);
            next.get();
            std::swap(current,spare);
        }
    }
    emit(dst,~tag);
    return stats;
}
inline Counts unpack(auto& src,auto& dst,auto& pool){
    constexpr bool borrow=requires{src.borrow(size_t{});};
    constexpr bool directOut=requires{dst.reserveGroup(size_t{});};
    Counts stats;Batch batch;Packets storage;
    need(fetch<uint64_t>(src)==fileMagic);
    auto left=fetch<uint64_t>(src),tag=left^fileMagic;
    need(left==dst.expected);
    constexpr size_t extra=2*frame,split=groupBytes-extra;
    std::unique_ptr<B[]> buffer,spare;
    View prior;
    bool lastSpare=false;
    B* buf=nullptr;
    WriteFence fence;
    std::future<void> pending;
    while(left){
        auto n=size_t(std::min<uint64_t>(left,groupBytes));
        batch.count=fetch<U>(src);need(batch.count && batch.count<=slots);
        batch.jobs.clear();
        src.read({reinterpret_cast<B*>(batch.codes.data()),4*batch.count});
        uint64_t signature=fetch<uint64_t>(src);
        if constexpr(directOut){
            auto range=dst.reserveGroup(n);
            need(range.size()==n);
            buf=range.data();
        }else if(!buf){
            buffer=std::make_unique_for_overwrite<B[]>(n+page);
            buf=buffer.get()+((-uintptr_t(buffer.get()))&(page-1));
        }
        size_t pos=0;
        std::array<size_t,slots> offsets{};
        std::array<Out,slots> spans{};
        std::array<size_t,slots> lengths{};
        size_t count=0,bytes=0;
        for(size_t i=0;i<batch.count;++i){
            auto code=batch.codes[i];
            if(code&alias){need((code^alias)<count);continue;}
            need(code>=header && code<=header+room && code<=src.left()-bytes);
            bytes+=code;
            if constexpr(!borrow)spans[count]=storage.packet(count);
            lengths[count]=code;
            ++count;
        }
        auto packets=std::span(spans).first(count);
        auto sizes=std::span(lengths).first(count);
        View borrowed;
        if constexpr(borrow){
            borrowed=src.borrow(bytes);
            need(borrowed.size()==bytes);
        }else if constexpr(requires{src.packets(packets,sizes);})src.packets(packets,sizes);
        else for(size_t i=0;i<count;++i){
            packets[i]=packets[i].first(sizes[i]);
            src.read(packets[i]);
        }
        for(size_t i=0;i<batch.count;++i){
            auto code=batch.codes[i];
            offsets[i]=pos;
            if(code&alias){
                size_t idx=code^alias;
                need(idx<batch.jobs.size());
                auto len=batch.jobs[idx].restored.size();
                need(len<=n-pos);pos+=len;
                ++stats.reused;stats.saved+=len;
            }else{
                View packet;
                if constexpr(borrow){
                    need(code<=borrowed.size());
                    packet=borrowed.first(code);
                    borrowed=borrowed.subspan(code);
                }else{
                    packet=packets[batch.jobs.size()];
                    need(packet.size()==code);
                }
                auto len=load(packet.data()+4);
                need(len && len<=frame && len<=n-pos);
                auto& job=batch.jobs.emplace_back();
                job.restored={buf+pos,len};
                job.prior=prior;
                job.encoded=packet;
                job.length=code;
                pos+=len;
                batch.jobs.back().releaseAt=pos;
            }
        }
        need(pos==n && batch.stamp(tag)==signature);
        tag=signature;
        // A compressible group may catch up to the preceding writer.
        // Alternate only its last full write, at a verified packet boundary.
        B* tail=nullptr;
        if(pending.valid() && n==groupBytes && bytes<n/2 && !lastSpare &&
            std::find(offsets.begin(),offsets.begin()+batch.count,split)!=offsets.begin()+batch.count){
            if(!spare)spare=std::make_unique_for_overwrite<B[]>(extra+page);
            tail=spare.get()+((-uintptr_t(spare.get()))&(page-1));
        }
        if(tail || lastSpare)for(auto& j:batch.jobs){
            auto start=j.releaseAt-j.restored.size();
            if(start<split)continue;
            if(tail)j.restored={tail+(start-split),j.restored.size()};
            j.releaseAt=0;
        }
        lastSpare=tail!=nullptr;
        stats.jobs+=batch.jobs.size();
        if constexpr(borrow && directOut && requires{pool.submit(batch,offsets,buf);}){
            static_assert(requires{dst.keepsPrior();});
            pool.submit(batch,offsets,buf);
            left-=n;prior={buf,n};continue;
        }else pool.run(batch.jobs,Islands,false,pending.valid()?&fence:nullptr);
        // Aliases may occupy ranges that no decode job has claimed.
        if(pending.valid())pending.get();
        for(size_t i=0;i<batch.count;++i)if(batch.codes[i]&alias){
            auto y=batch.jobs[batch.codes[i]^alias].restored;
            auto offset=offsets[i];
            std::memcpy(tail && offset>=split?tail+(offset-split):buf+offset,y.data(),y.size());
        }
        left-=n;
        if constexpr(directOut){
            if constexpr(requires{dst.keepsPrior();})prior={buf,n};
            // No background writer can hold this output. All dependent
            // jobs and aliases are finished before reserving the next range.
            continue;
        }else if(left){
            fence.begin();
            pending=std::async(std::launch::async,[&dst,&fence,n,b=buf,tail]{
                try{
                    for(size_t i=0;i<n;){
                        auto chunk=std::min(2*frame,n-i);
                        dst.write({tail && i==split?tail:b+i,chunk});
                        i+=chunk;fence.publish(i);
                    }
                }catch(...){fence.publish(SIZE_MAX);throw;}
            });
        }else if(tail){
            dst.write({buf,split});dst.write({tail,extra});
        }else dst.write({buf,n});
    }
    need(fetch<uint64_t>(src)==~tag && !src.left());
    return stats;
}
}
