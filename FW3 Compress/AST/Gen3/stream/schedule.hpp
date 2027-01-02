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
// A previous, fully published group is a read-only dictionary for the
// next group. Only its index is temporary. It is never sent to the decoder.
struct Prefix {
    View bytes;
    std::unique_ptr<U[]> slots;
    U offset[cohort]{};
    U used=0;
    size_t gain=0;
    void keep(View x,auto range,Scout& scout,bool enabled){
        if(!enabled || !scout.slots)return;
        size_t amount=0;
        for(auto& job:range)amount+=job.borrow.length;
        if(amount<frame/4 || amount<=gain)return;
        gain=amount;bytes=x;used=U(range.size());
        for(U i=0;i<used;++i)offset[i]=U(range[i].raw.data()-x.data());
        slots=std::move(scout.slots);
    }
    Links match(View x)const{
        Links b;
        if(x.size()<262144)return b;
        auto p=x.data(),q=bytes.data();
        U step=1021;
        U end=0,spent=0;
        for(U k=0;k+96<=x.size() && spent<x.size();k+=step){
            if(k+31<end)continue;
            U i=k+Scout::landmark(p+k);
            auto bits=key(p+i);
            auto h=bits*0x9e3779b185ebca87ULL;
            U record=slots[h>>47];
            if(!record || ((record^U(h))>>24))continue;
            U lane=((record>>19)&31)-1;
            if(lane>=used)continue;
            U stripe=(record>>5)&16383;
            constexpr U jump=509*40503u>>16;
            U j=offset[lane]+stripe*509+stripe*((lane+1)*jump%509)%509+(record&31);
            if(j+64>bytes.size())continue;
            if(key(p+i)!=key(q+j) || key(p+i+56)!=key(q+j+56))continue;
            if(key(p+i)==key(p+i+1) && key(p+i)==key(p+i+56))continue;
            U m=U(std::min(x.size()-i,bytes.size()-j));
            U before=0,after=0;
            while(after+32<=m){
                auto a=words::fetch(p+i+after),c=words::fetch(q+j+after);
                U diff=~U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,c)));
                after+=std::countr_zero(diff);
                if(diff)break;
            }
            if(after<64)continue;
            while(after<m && p[i+after]==q[j+after])++after;
            while(before+32<=std::min(i,j)){
                auto a=words::fetch(p+i-before-32),c=words::fetch(q+j-before-32);
                U diff=~U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,c)));
                before+=std::countl_zero(diff);
                if(diff)break;
            }
            while(before<std::min(i,j) && p[i-before-1]==q[j-before-1])++before;
            end=i+after;spent+=before+after;
            U n=std::min<U>(before+after,U(x.size())-131072);
            if(n>=4096){
                b.offer<16>({1,j-before,i-before,n},U(x.size()));
                if(b.length)step=263;
            }
        }
        if(b.length<65536)return {};
        return b;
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
    const Prefix* prefix=nullptr;
    View prior;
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
template<bool compact=false>
inline U rankJob(const Job& job){
    auto x=job.raw;
    const U n=U(x.size());
    if(n<128)return weight(x);
    const U left=n-std::min(n,job.borrow.length);
    // Estimate the share of actual search work between the two cheap extremes.
    U mass=0,dups=0;
    for(U i=0;i<8;i++){
        auto p=x.data()+i*(n-128)/7;
        uint64_t mask=0;
        for(U k=0;k<128;k+=4){
            U v;std::memcpy(&v,p+k,4);
            mask|=uint64_t(1)<<((v*2654435761u)>>26);
            mass+=!(v&0x80808080u) || !(v&0xff00);
        }
        dups+=32-std::popcount(mask);
    }
    // Three dense groups have few jobs left to absorb a cost underestimate.
    // Charge every byte for some work even on apparently sparse input.
    if constexpr(compact)return n*(320-dups);
    U rate=(mass<28 && dups<66)?1:dups<69?16:dups<93?23:dups<133?15:dups<190?9:4;
    return rate*left;
}
inline bool scanGroup(std::span<Job> group,Policy mode){
    size_t hits=0;
    for(auto& j:group){j.borrow={};hits+=Scout::structured(j.raw);}
    return hits>=2 && hits*3>=group.size()*(mode>=Multi?2:1);
}
// Reusable workers, one codec state per thread, one owner per output.
// Bound the dependency graph and the longest possible chain.
// Each edge points strictly backwards in packet order.
constexpr size_t maxJoinedJobs=384;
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
    bool linked=false,joinPrior=false;
    // Only the private joined reader lends checks to other workers. A frame
    // is immutable after its last splice. Descendants may read those bytes
    // before verification, but restore cannot publish them until all checks pass.
    // Joined resident reads already have a validated forward graph.
    // Give the parents of deep chains a head start. A local link and a
    // previous-group link both save residual work, regardless of tag.
    void prioritize(){
        std::array<size_t,maxJoinedJobs> cost,height;
        size_t mapped=0;
        for(size_t i=jobs.size();i-->0;){
            auto& j=jobs[i];
            auto wire=j.wire();
            auto tag=wire[11];
            bool link=linkedKind(tag)||pastKind(tag);
            size_t bytes=j.restored.size();
            size_t raw=link?bytes-j.borrow.length:bytes;
            // A wrapper hint only. Never trust it for parsing or validation.
            mapped+=(tag==Duo || link) && wire.size()>header &&
                (wire[header]==243 || wire[header]==130);
            size_t h=0;
            for(auto k=nodes[i].first;k!=SIZE_MAX;k=edges[k].next)
                h=std::max(h,height[edges[k].child]+1);
            height[i]=h;
            cost[i]=bytes+raw+wire.size()+h*frame;
        }
        if(mapped*4<jobs.size())return;
        std::stable_sort(order.begin(),order.end(),[&](auto a,auto b){return cost[a]>cost[b];});
    }
    bool lend=false;
    std::array<std::atomic<U>,maxJoinedJobs> checks;
    std::atomic<size_t> posted{0},taken{0};
    void verifyFrame(size_t i){
        auto& j=jobs[i];
        need(hash(j.restored)==j.borrow.check);
    }
    bool helpCheck(){
        auto k=taken.load(std::memory_order_relaxed);
        while(k<posted.load(std::memory_order_relaxed)){
            U slot=checks[k].load(std::memory_order_acquire);
            if(!slot)return false; // a producer is still filling this slot
            if(taken.compare_exchange_weak(k,k+1,std::memory_order_relaxed)){
                verifyFrame(slot-1);
                return true;
            }
        }
        return false;
    }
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
    std::function<void(size_t)> assistance;
    size_t pieces=0;
    void consume(size_t id){
        if(assistance){
            for(;;){
                size_t i=cursor.fetch_add(1,std::memory_order_relaxed);
                if(i>=pieces)return;
                assistance(i);
            }
        }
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
            if(k>=order.size()){
                if(lend)while(helpCheck()){}
                break;
            }
            auto& j=jobs[order[k]];
            if(write){
                if(mode!=Reference)j.plan=probe(j.raw);
                if(!scans.empty())gates[order[k]/cohort].wait(U(order[k]%cohort));
                if(writer && j.releaseAt)writer->wait(j.releaseAt);
                j.skip=0;
                bool past=false;
                if(j.prefix && j.plan.kind==Duo && !j.plan.inspect){
                    auto b=j.prefix->match(j.raw);
                    if(b.length>j.borrow.length)j.borrow=b,past=true;
                }
                if(mode>=Wide && j.borrow.length && j.plan.kind==Duo && !j.plan.inspect){
                    // A later probe in this cohort can still read this frame.
                    if(!j.disposable.empty() && !scans.empty())gates[order[k]/cohort].wait(cohort-1);
                    j.length=w.link(j.raw,j.packet,j.borrow,j.disposable,past);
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
                if(!joinPrior && pastKind(j.wire()[11])){
                    auto b=parseLinks(j.wire(),j.restored.size());
                    for(U k=0;k<b.count;k++){
                        const auto& r=b.spans[k];
                        need(r.back==1 && r.src<j.prior.size() && r.length<=j.prior.size()-r.src);
                    }
                    w.residual(j.wire(),j.restored,b);
                    for(U k=0;k<b.count;k++){
                        const auto& r=b.spans[k];
                        std::memcpy(j.restored.data()+r.dst,j.prior.data()+r.src,r.length);
                    }
                    need(hash(j.restored)==b.check);
                }else if(linkedKind(j.wire()[11]) || pastKind(j.wire()[11]))w.residual(j.wire(),j.restored,j.borrow);
                else w.decode(j.wire(),j.restored);
                if(linked)finish(order[k],0);
                if(lend)helpCheck();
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
    // Only the initial resident plan can borrow the idle codec team.
    bool compactRank=true;
    bool parallelScout=true;
    void parallelFor(size_t count,auto f){
        if(!count)return;
        pieces=count;assistance=f;
        try{dispatch();}catch(...){assistance={};throw;}
        assistance={};
    }
    bool serial()const{return workers.size()==1;}
    fringe::Budget wordWidth()const{
        auto& api=workers.front()->base.api;
        if(!api.word)return {};
        auto width=U(workers.size());
        return {width,api.history,api.fringe};
    }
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
    void run(std::span<Job> work,Policy policy,bool encode,const WriteFence* fence=nullptr,bool reserved=false,bool ranked=false,bool compact=false,std::span<const B> localIndex={}){
        residentWriter=reserved;
        writer=fence;
        jobs=work;mode=policy;write=encode;
        order.resize(work.size());
        std::iota(order.begin(),order.end(),size_t(0));
        bool heavy=workers.size()>1 && !jobs.empty() &&
            (write?(wordWidth() && words::choose(jobs.front().raw)):
             std::any_of(jobs.begin(),jobs.end(),[](auto& j){return j.wire().size()>=header && j.wire()[11]==Shrink;}));
        bool smooth=write && compact && compactRank && !heavy;
        if(smooth){
            size_t repeated=0;
            for(auto& j:jobs){
                j.plan={};
                j.plan.weight=rankJob<true>(j);
                repeated+=j.plan.weight<160*j.raw.size();
            }
            // In highly repetitive queues add back the old signal to
            // distinguish isolated expensive jobs from cheap neighbours.
            if(repeated*2>jobs.size())for(auto& j:jobs)j.plan.weight+=8*weight(j.raw);
        }else if(write)for(auto& j:jobs){
            j.plan={};
            if(mode>=Ordered && workers.size()>1)j.plan.weight=ranked || heavy?rankJob(j):weight(j.raw);
        }
        if(mode>=Ordered && workers.size()>1){
            auto cost=[&](size_t i){
                auto& j=jobs[i];
                if(write)return size_t(j.plan.weight);
                need(j.wire().size()>=header);
                if(heavy)return j.restored.size()+j.length*8;
                auto tag=B(j.wire()[11]);
                return j.restored.size()+((tag==Duo || linkedKind(tag) || tag==Short) && j.length<j.restored.size()?j.length*5:0);
            };
            // Leave bandwidth-bound and roughly uniform queues in input order.
            size_t low=SIZE_MAX,high=0;
            for(auto i:order){auto v=cost(i);low=std::min(low,v);high=std::max(high,v);}
            if(smooth || heavy || ((high>2*low || (write && ranked)) && high>4*frame))
                std::stable_sort(order.begin(),order.end(),[&](auto a,auto b){return cost(a)>cost(b);});
        }
        scans.clear();linked=false;joinPrior=!localIndex.empty();
        if(joinPrior)need(!write && jobs.size()==localIndex.size() && jobs.size()<=maxJoinedJobs);
        if(!write){
            for(size_t i=0;i<jobs.size();++i){
                auto wire=jobs[i].wire();
                need(wire.size()>=header);
                const bool prior=joinPrior && pastKind(wire[11]);
                if(!linkedKind(wire[11]) && !prior)continue;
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
                if(prior){
                    // In a joined queue each source range may straddle several
                    // parent frames. Count each parent once for each such span.
                    auto view=jobs[i].prior;
                    need(localIndex[i]<=i);
                    size_t start=i-localIndex[i];
                    U waiting=1;
                    for(U k=0;k<b.count;++k){
                        auto r=b.spans[k];
                        need(r.back==1 && r.src<view.size() && r.length<=view.size()-r.src);
                        if(!start)continue; // prior window is fully materialized
                        need(localIndex[start-1]<start);
                        size_t pos=0;
                        for(size_t p=start-1-localIndex[start-1];p<start;++p){
                            auto out=jobs[p].restored;
                            need(out.size()<=view.size()-pos && out.data()==view.data()+pos);
                            if(pos<r.src+r.length && pos+out.size()>r.src){
                                edges.push_back({i,nodes[p].first});nodes[p].first=edges.size()-1;
                                ++waiting;
                            }
                            pos+=out.size();
                        }
                        need(pos==view.size());
                    }
                    nodes[i].pending.store(waiting,std::memory_order_relaxed);
                    continue;
                }
                nodes[i].pending.store(b.count+1,std::memory_order_relaxed);
                for(U k=0;k<b.count;++k){
                    auto span=b.spans[k];
                    need(localIndex.empty() || (localIndex.size()==jobs.size() && localIndex[i]<=i));
                    need(span.back<=(localIndex.empty()?i:localIndex[i])%cohort);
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
            if(!scans.empty() && workers.size()>1 && !heavy)
                std::stable_sort(order.begin(),order.end(),[](auto a,auto b){return a%cohort<b%cohort;});
        }
        if(joinPrior && linked && !heavy)prioritize();
        lend=linked && joinPrior;
        if(lend){
            for(size_t i=0;i<jobs.size();++i)checks[i].store(0,std::memory_order_relaxed);
            posted.store(0,std::memory_order_relaxed);
            taken.store(0,std::memory_order_relaxed);
        }
        dispatch();
        if(lend){
            // No waiting for a missing producer on errors. Dispatch rethrows
            // after all workers exit. Drain any unclaimed suffix on success.
            size_t start=taken.load(std::memory_order_relaxed);
            size_t end=posted.load(std::memory_order_relaxed);
            need(start<=end && end<=jobs.size());
            parallelFor(end-start,[&](size_t k){
                U slot=checks[start+k].load(std::memory_order_relaxed);
                need(slot && slot<=jobs.size());
                verifyFrame(slot-1);
            });
        }
    }
private:
    // The last arrival owns the splice. One event per source span plus
    // one for the residual, including repeated edges to the same parent.
    void finish(size_t i,size_t depth){
        need(depth<(joinPrior?jobs.size():cohort));
        auto& j=jobs[i];
        const bool prior=joinPrior && pastKind(j.wire()[11]);
        if(prior || linkedKind(j.wire()[11])){
            if(nodes[i].pending.fetch_sub(1,std::memory_order_acq_rel)!=1)return;
            for(U k=0;k<j.borrow.count;++k){
                auto b=j.borrow.spans[k];
                auto fragment=prior?j.prior.subspan(b.src,b.length):View(jobs[i-b.back].restored.subspan(b.src,b.length));
                std::memcpy(j.restored.data()+b.dst,fragment.data(),b.length);
            }
            if(lend && depth && nodes[i].first!=SIZE_MAX){
                // Only the unique last arrival posts, at most once per job.
                auto at=posted.fetch_add(1,std::memory_order_relaxed);
                need(at<jobs.size());
                checks[at].store(U(i+1),std::memory_order_release);
            }else verifyFrame(i);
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
