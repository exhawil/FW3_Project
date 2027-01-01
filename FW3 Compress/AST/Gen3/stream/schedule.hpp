#pragma once
#include "engine.hpp"
#include <atomic>
#include <barrier>
#include <exception>
#include <numeric>
#include <thread>
#include <memory>
#include <functional>
#include <latch>

namespace ast3 {
enum Policy {Reference=0,Inline=1,Ordered=2,Islands=3,Wide=4,Dense=5,Multi=6,Witness=7,Fine=8,Step263=9,
             Local383=10,Local509=11,Local769=12,Full16=13,Full8=14,Full4=15,Prepared=16};
// One sequential writer publishes its consumed prefix. No worker may
// overwrite a range while an I/O call can still read it.
struct WriteFence {
    std::atomic<size_t> through{SIZE_MAX};
    void begin(){through.store(0,std::memory_order_relaxed);}
    void publish(size_t n){through.store(n,std::memory_order_release);through.notify_all();}
    void wait(size_t end)const{
        auto n=through.load(std::memory_order_acquire);
        while(n<end){
            through.wait(n,std::memory_order_relaxed);
            n=through.load(std::memory_order_acquire);
        }
    }
};
struct Job {
    View raw;
    Out packet;
    Out restored;
    Plan plan;
    size_t length=0,skip=0;
    Links borrow;
    // Optional exclusive staging span, never a caller-owned read-only view.
    Out disposable;
    size_t releaseAt=0,headroom=0;
    // A decode job may borrow immutable encoded bytes. They are never
    // passed to pack, alignment or any in-place transform.
    View encoded;
    Out predicted;
    const B* landed=nullptr;
    View wire()const{
        if(encoded.empty())return writableWire();
        need(packet.empty() && !skip && length==encoded.size());
        return encoded;
    }
    Out writableWire()const{
        need(encoded.empty());
        need(skip<=packet.size() && length<=packet.size()-skip);
        return packet.subspan(skip,length);
    }
};
inline bool scanGroup(std::span<Job> group,Policy mode){
    size_t hits=0;
    for(auto& j:group){j.borrow={};hits+=Scout::structured(j.raw);}
    return hits>=2 && hits*3>=group.size()*(mode>=Multi?2:1);
}
// Reusable workers, one codec state per thread, one owner per output.
// Only the initiating thread constructs the queue and publishes results.
template<class Base>
class Pool {
    using Worker=Engine<Base>;
    std::vector<std::unique_ptr<Worker>> workers;
    std::vector<std::exception_ptr> errors;
    std::vector<size_t> order;
    std::span<Job> jobs;
    std::barrier<> sync;
    std::latch ready{1};
    bool abortLaunch=false,stop=false,write=false;
    struct Node {
        size_t first=SIZE_MAX;
        std::atomic<U> pending{0};
    };
    struct Edge {size_t child,next;};
    std::vector<Edge> edges;
    std::unique_ptr<Node[]> nodes;
    size_t allocated=0;
    bool linked=false;
    struct alignas(64) Gate {
        std::atomic<U> count{0};
        void publish(U n){count.store(n,std::memory_order_release);count.notify_all();}
        void wait(U lane){
            U n=count.load(std::memory_order_acquire);
            while(n<=lane){
                count.wait(n,std::memory_order_relaxed);
                n=count.load(std::memory_order_acquire);
            }
        }
    };
    std::unique_ptr<Gate[]> gates;
    size_t capacity=0;
    std::vector<size_t> scans;
    Policy mode{};
    std::span<const size_t> shifts;
    std::span<Out> destinations;
    bool residentWriter=false;
    static void transferPacket(View x,Out y){
        need(x.size()==y.size());
        if(x.size()>=(256u<<10)){
            auto head=(-uintptr_t(y.data()))&63;
            if(head)std::memcpy(y.data(),x.data(),head);
            size_t i=head;
            for(;i+64<=x.size();i+=64){
                auto src=(const __m256i*)(x.data()+i);
                auto dst=(__m256i*)(y.data()+i);
                _mm256_stream_si256(dst,_mm256_loadu_si256(src));
                _mm256_stream_si256(dst+1,_mm256_loadu_si256(src+1));
            }
            if(i<x.size())std::memcpy(y.data()+i,x.data()+i,x.size()-i);
            _mm_sfence();
            return;
        }
        std::memcpy(y.data(),x.data(),x.size());
    }
    static void publishPacket(const Job& job,Out y){
        auto wire=job.wire();
        need(y.size()==wire.size() && y.size()>=header);
        // On the deferred path only the Direct header is initialized.
        if(wire[11]==Direct){
            need(job.raw.size()==y.size()-header);
            std::memcpy(y.data(),wire.data(),header);
            if(job.landed!=y.data()+header)transferPacket(job.raw,y.subspan(header));
            return;
        }
        transferPacket(wire,y);
    }

    const WriteFence* writer=nullptr;
    alignas(64) std::atomic<size_t> cursor{0};
    std::vector<std::jthread> threads;
    void consume(size_t id){
        auto& w=*workers[id];
        for(;;){
            auto k=cursor.fetch_add(1,std::memory_order_relaxed);
            if(!destinations.empty()){
                if(k>=jobs.size())return;
                publishPacket(jobs[k],destinations[k]);
                continue;
            }
            if(!shifts.empty()){
                if(k>=jobs.size())return;
                auto& j=jobs[k];
                if(auto delta=shifts[k]){
                    auto x=j.writableWire();
                    need(delta<page && j.headroom>=page+delta);
                    std::memmove(x.data()-delta,x.data(),x.size());
                    j.packet={x.data()-delta,x.size()};
                    j.headroom-=delta;
                    j.skip=0;
                }
                continue;
            }
            if(k<scans.size()){
                auto group=scans[k],start=group*cohort;
                auto range=jobs.subspan(start,std::min(cohort,jobs.size()-start));
                auto publish=[&](U n){gates[group].publish(n);};
                try{
                    if(mode==Full16)w.scout.template scan<509,true,true,true,true,16,16384>(range,publish);
                    else if(mode==Full8)w.scout.template scan<509,true,true,true,true,16,8192>(range,publish);
                    else if(mode==Full4)w.scout.template scan<509,true,true,true,true,16,4096>(range,publish);
                    else if(mode==Local383)w.scout.template scan<383,true,true,true,true>(range,publish);
                    else if(mode==Local509)w.scout.template scan<509,true,true,true,true>(range,publish);
                    else if(mode==Local769)w.scout.template scan<769,true,true,true,true>(range,publish);
                    else if(mode==Step263)w.scout.template scan<263,true,true,true>(range,publish);
                    else if(mode==Fine)w.scout.template scan<383,true,true,true>(range,publish);
                    else if(mode==Witness)w.scout.template scan<509,true,true>(range,publish);
                    else if(mode==Multi)w.scout.template scan<509,true,true,true>(range,publish);
                    else if(mode==Dense)w.scout.template scan<509>(range,publish);
                    else w.scout.template scan<1021>(range,publish);
                }catch(...){publish(cohort);throw;}
                publish(cohort);
                continue;
            }
            k-=scans.size();
            if(k>=order.size())break;
            auto& j=jobs[order[k]];
            if(write){
                if(mode!=Reference)j.plan=probe(j.raw);
                if(!scans.empty())gates[order[k]/cohort].wait(U(order[k]%cohort));
                if(writer && j.releaseAt)writer->wait(j.releaseAt);
                j.skip=0;
                if(mode>=Wide && j.borrow.length && j.plan.kind==Duo && !j.plan.inspect){
                    // A later probe in this cohort can still read this frame.
                    if(!j.disposable.empty() && !scans.empty())gates[order[k]/cohort].wait(cohort-1);
                    j.length=w.link(j.raw,j.packet,j.borrow,j.disposable);
                }else{
                    // A scan may still use a previously published job as a match source.
                    // If any such reader remains, leave the source immutable.
                    Out owned;
                    if constexpr(requires {w.base.pack(j.raw,j.packet,j.disposable);}){
                        if(scans.empty() || gates[order[k]/cohort].count.load(std::memory_order_acquire)==cohort)
                            owned=j.disposable;
                    }
                    j.length=w.encode(j.raw,j.packet,j.plan,mode>=Islands,mode>=Islands?&j.skip:nullptr,owned,residentWriter,j.predicted,&j.landed);
                }
            }else{
                need(j.wire().size()>=header);
                if(writer)writer->wait(j.releaseAt);
                if(linkedKind(j.wire()[11]))w.residual(j.wire(),j.restored,j.borrow);
                else w.decode(j.wire(),j.restored);
                if(linked)finish(order[k],0);
            }
        }
    }
    void serve(size_t id){
        ready.wait();
        if(abortLaunch)return;
        for(;;){
            sync.arrive_and_wait();
            if(stop)break;
            try{consume(id);}catch(...){errors[id]=std::current_exception();}
            sync.arrive_and_wait();
        }
    }
public:
    Pool(size_t n,auto& backend):errors(n),sync(n+1){
        need(n>0 && n<=256);
        for(size_t i=0;i<n;++i)workers.emplace_back(std::make_unique<Worker>(backend));
        if(n==1)return;
        try{
            for(size_t i=0;i<n;++i)threads.emplace_back([this,i]{serve(i);});
        }catch(...){abortLaunch=true;ready.count_down();throw;}
        ready.count_down();
    }
    ~Pool(){
        if(!threads.empty()){stop=true;sync.arrive_and_wait();}
    }
    bool serial()const{return workers.size()==1;}
    void publish(std::span<Out> spans){
        need(residentWriter && write && !writer && spans.size()==jobs.size());
        destinations=spans;
        try{dispatch();}catch(...){destinations={};throw;}
        destinations={};
    }
    void realign(std::span<const size_t> offsets){
        need(offsets.size()==jobs.size() && write);
        shifts=offsets;
        try{dispatch();}catch(...){shifts={};throw;}
        shifts={};
    }
    void run(std::span<Job> work,Policy policy,bool encode,const WriteFence* fence=nullptr,bool reserved=false){
        residentWriter=reserved;
        writer=fence;
        jobs=work;mode=policy;write=encode;
        order.resize(work.size());
        std::iota(order.begin(),order.end(),size_t(0));
        if(write)for(auto& j:jobs){
            j.plan={};
            if(mode>=Ordered && workers.size()>1)j.plan.weight=weight(j.raw);
        }
        if(mode>=Ordered && workers.size()>1){
            auto cost=[&](size_t i){
                auto& j=jobs[i];
                if(write)return size_t(j.plan.weight);
                need(j.wire().size()>=header);
                auto tag=B(j.wire()[11]);
                return j.restored.size()+((tag==Duo || linkedKind(tag) || tag==Short) && j.length<j.restored.size()?j.length*5:0);
            };
            // Leave bandwidth-bound and roughly uniform queues in input order.
            size_t low=SIZE_MAX,high=0;
            for(auto i:order){auto v=cost(i);low=std::min(low,v);high=std::max(high,v);}
            if(high>2*low && high>4*frame)
                std::stable_sort(order.begin(),order.end(),[&](auto a,auto b){return cost(a)>cost(b);});
        }
        scans.clear();linked=false;
        if(!write){
            for(size_t i=0;i<jobs.size();++i){
                auto wire=jobs[i].wire();
                need(wire.size()>=header);
                if(!linkedKind(wire[11]))continue;
                if(!linked){
                    linked=true;
                    if(allocated<jobs.size()){
                        nodes=std::make_unique<Node[]>(jobs.size());
                        allocated=jobs.size();
                    }
                    for(size_t k=0;k<jobs.size();++k){
                        nodes[k].first=SIZE_MAX;
                    }
                    edges.clear();
                }
                auto& b=jobs[i].borrow;
                b=parseLinks(wire,jobs[i].restored.size());
                nodes[i].pending.store(b.count+1,std::memory_order_relaxed);
                for(U k=0;k<b.count;++k){
                    auto span=b.spans[k];
                    need(span.back<=i%cohort);
                    auto parent=i-span.back;
                    size_t size=jobs[parent].restored.size();
                    need(span.src<size && span.length<=size-span.src);
                    edges.push_back({i,nodes[parent].first});
                    nodes[parent].first=edges.size()-1;
                }
            }
        }
        if(write && mode>=Wide && mode!=Prepared){
            size_t count=(jobs.size()+cohort-1)/cohort;
            if(count>capacity){gates=std::make_unique<Gate[]>(count);capacity=count;}
            for(size_t g=0;g<count;++g){
                auto start=g*cohort;
                auto group=jobs.subspan(start,std::min(cohort,jobs.size()-start));
                bool scan=scanGroup(group,mode);
                gates[g].count.store(scan?0:cohort,std::memory_order_relaxed);
                if(scan)scans.push_back(g);
            }
            // Start early lanes from different groups while their later
            // neighbours are still being sampled.
            if(!scans.empty() && workers.size()>1)
                std::stable_sort(order.begin(),order.end(),[](auto a,auto b){return a%cohort<b%cohort;});
        }
        dispatch();
    }
private:
    // The last arrival owns the splice. One event per source span plus
    // one for the residual, including repeated edges to the same parent.
    void finish(size_t i,size_t depth){
        need(depth<cohort);
        auto& j=jobs[i];
        if(linkedKind(j.wire()[11])){
            if(nodes[i].pending.fetch_sub(1,std::memory_order_acq_rel)!=1)return;
            for(U k=0;k<j.borrow.count;++k){
                auto b=j.borrow.spans[k];
                auto fragment=jobs[i-b.back].restored.subspan(b.src,b.length);
                std::memcpy(j.restored.data()+b.dst,fragment.data(),b.length);
            }
            need(hash(j.restored)==j.borrow.check);
        }
        for(auto k=nodes[i].first;k!=SIZE_MAX;k=edges[k].next)finish(edges[k].child,depth+1);
    }
    void dispatch(){
        cursor.store(0,std::memory_order_relaxed);
        if(threads.empty()){consume(0);return;}
        for(auto& e:errors)e=nullptr;
        sync.arrive_and_wait();
        sync.arrive_and_wait();
        for(auto& e:errors)if(e)std::rethrow_exception(e);
    }
};
}
