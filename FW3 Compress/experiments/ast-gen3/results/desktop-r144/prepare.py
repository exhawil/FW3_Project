from pathlib import Path
import subprocess,sys
root=Path(__file__).resolve().parent
gen=root.parents[3]/'AST/Gen3'
arm=int(sys.argv[2])
assert arm in [140,144,145,146,147,148,149]
work=Path(sys.argv[1])
out=work/f'v{arm}'
subprocess.run([sys.executable,str(root.parent/'desktop-r135/encode.py'),str(out)],check=True)
def change(file,a,b):
 p=out/'stream'/file
 s=p.read_text(encoding='utf8')
 assert s.count(a)==1,a
 p.write_text(s.replace(a,b),encoding='utf8')
if arm==140:sys.exit()
s='schedule.hpp'
b='stream.hpp'
change(s,'    std::span<const size_t> shifts;', '''    std::span<const size_t> shifts;
    std::span<Out> destinations;
    bool residentWriter=false;
'''+(root/'publish.inc').read_text())
change(s,'            if(!shifts.empty()){','''            if(!destinations.empty()){
                if(k>=jobs.size())return;
                publishPacket(jobs[k],destinations[k]);
                continue;
            }
            if(!shifts.empty()){''')
change(s,'    void realign(','''    void publish(std::span<Out> spans){
        need(residentWriter && write && !writer && spans.size()==jobs.size());
        destinations=spans;
        try{dispatch();}catch(...){destinations={};throw;}
        destinations={};
    }
    void realign(''')
change(s,'const WriteFence* fence=nullptr){','const WriteFence* fence=nullptr,bool reserved=false){\n        residentWriter=reserved;')
change(b,'    Counts stats;\n    struct InputGroup', '''    constexpr bool reserved=requires{dst.reservePackets(size_t{});src.borrow(size_t{});};
    Counts stats;
    struct InputGroup''')
change(b,'        packetsOut.bind(batch.jobs,phase);','''        if constexpr(reserved)packetsOut.previous=0;
        packetsOut.bind(batch.jobs,phase);''')
change(b,'        pool.run(batch.jobs,first?Full4:Prepared,true,pending.valid()?&fence:nullptr);','''        if constexpr(reserved)pool.run(batch.jobs,first?Full4:Prepared,true,nullptr,true);
        else pool.run(batch.jobs,first?Full4:Prepared,true,pending.valid()?&fence:nullptr);''')
change(b,'        if(left){\n            std::array<Out,slots> packets{};', '''        if constexpr(reserved){
            std::array<Out,slots> targets;
            size_t count=0;
            for(auto& work:batch.jobs)targets[count++]=dst.reservePackets(work.length);
            pool.publish(std::span(targets).first(count));
        }else if(left){
            std::array<Out,slots> packets{};''')
if arm>=146:
 # Preserve the detector, non-repeating signature, table replacement
 # and partial-stripe logic of the frozen flat parser.
 f=(gen/'experiments/ast-research/flat.hpp').read_text()
 (out/'stream/flat-local.hpp').write_text(f)
 change('sparse.hpp','#include "../experiments/ast-research/flat.hpp"','#include "flat-local.hpp"')
 change('flat-local.hpp','if constexpr(!stream)std::memcpy','if constexpr(!stream && method!=4)std::memcpy')
 change('flat-local.hpp','if(copied<n)std::memcpy','if(method!=4 && copied<n)std::memcpy')
 change('sparse.hpp','std::vector<U>& table,bool parallel){','std::vector<U>& table,bool parallel,bool defer=false){')
 change('sparse.hpp','if(flat::dispatch<true>(parallel?210:211,','''if(defer ? flat::transfer<true,4>(s,dst.data()+13,digest,{table.data(),s.data()})
             : flat::dispatch<true>(parallel?210:211,''')
 change('route-run.hpp','size_t pack(View x,Out y,Out writable={})','size_t pack(View x,Out y,Out writable={},bool defer=false)')
 change('route-run.hpp','(x,y,slots,api.parallel);','(x,y,slots,api.parallel,defer);')
 change('engine.hpp','size_t* skip=nullptr,Out writable={})','size_t* skip=nullptr,Out writable={},bool defer=false)')
 change('engine.hpp','size_t z=compress(x,out,writable);','''size_t z=0;
            if(defer){
                need(skip && writable.empty());
                z=base.pack(x,out,writable,true);
            }else z=compress(x,out,writable);''')
 change(s,'mode>=Islands?&j.skip:nullptr,owned);','mode>=Islands?&j.skip:nullptr,owned,residentWriter);')
if arm>=147:
 change(s,'    View encoded;', '    View encoded;\n    Out predicted;\n    const B* landed=nullptr;')
 change(b,'        if constexpr(reserved)packetsOut.previous=0;', '''        size_t predicted=0;
        if constexpr(reserved){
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
        }''')
 change(b,'            pool.publish(std::span(targets).first(count));','''            pool.publish(std::span(targets).first(count));
            // A prediction may have extended beyond the real end of the
            // group. Never leave raw source material in private spare space.
            if(predicted){
                size_t actual=0;
                for(auto& job:batch.jobs)actual+=job.length;
                if(actual<predicted){
                    need(predicted-actual<=dst.data.size());
                    std::memset(dst.data.data(),0,predicted-actual);
                }
            }''')
 change(s,'owned,residentWriter);','owned,residentWriter,j.predicted,&j.landed);')
 change(s,'            transferPacket(job.raw,y.subspan(header));','''            if(job.landed!=y.data()+header)transferPacket(job.raw,y.subspan(header));''')
 change('engine.hpp','Out writable={},bool defer=false)','Out writable={},bool defer=false,Out predicted={},const B** landed=nullptr)')
 change('engine.hpp','base.pack(x,out,writable,true);','base.pack(x,out,writable,true,predicted,landed);')
 change('route-run.hpp','Out writable={},bool defer=false)','Out writable={},bool defer=false,Out predicted={},const B** landed=nullptr)')
 change('route-run.hpp','(x,y,slots,api.parallel,defer);','(x,y,slots,api.parallel,defer,predicted,landed);')
 change('sparse.hpp','bool parallel,bool defer=false)','bool parallel,bool defer=false,Out predicted={},const B** landed=nullptr)')
 change('sparse.hpp','    if(defer ? flat::transfer', '''    if(!predicted.empty()){
        need(defer && landed && predicted.size()==s.size());
        if(flat::transfer<true,2>(s,predicted.data(),digest,{table.data(),s.data()})){
            *landed=predicted.data();
            islands::put(dst.data()+10,0);
        }else{
            n=parse<mode>(s,dst.subspan(10),table.data(),digest);
            if(islands::get(dst.data()+10))dst[9]=244;
        }
    }else if(defer ? flat::transfer''')

if arm>=148:
 change(s,'    void publish(std::span<Out> spans){','''    bool serial()const{return workers.size()==1;}
    void publish(std::span<Out> spans){''')
 change(b,'    bool first=true,boost=false;', '''    bool first=true,boost=false;
    bool immediate=reserved;''')
 change(b,'        if constexpr(reserved){\n            packetsOut.previous=0;', '''        if constexpr(reserved)if(immediate){
            packetsOut.previous=0;''')
 change(b,'        if constexpr(reserved)pool.run(batch.jobs,first?Full4:Prepared,true,nullptr,true);','        if(immediate)pool.run(batch.jobs,first?Full4:Prepared,true,nullptr,true);')
 change(b,'        if constexpr(reserved){\n            std::array<Out,slots> targets;', '''        bool published=false;
        if constexpr(reserved)if(immediate){
            published=true;
            std::array<Out,slots> targets;''')
 change(b,'            pool.publish(std::span(targets).first(count));','''            bool landed=true;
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
            }''')
 change(b,'        }else if(left){\n            std::array<Out,slots> packets{};', '''        }
        if(!published && left){
            std::array<Out,slots> packets{};''')
 change(b,'        }else for(auto& work:batch.jobs)send(checked(work));','        }else if(!published)for(auto& work:batch.jobs)send(checked(work));')

if arm==149:
 change(s,'    bool serial()const{', '''    static void publishOne(const Job& job,Out target){publishPacket(job,target);}
    bool serial()const{''')
 change(b,'                pool.publish(std::span(targets).first(count));','''                if(pool.serial() && left){
                    // Publish this transition group asynchronously too.
                    // Snapshot only the spans and descriptors. Input stays
                    // immutable, and each packet slot is protected by fence.
                    std::vector<Job> descriptors=batch.jobs;
                    fence.begin();
                    pending=std::async(std::launch::async,
                        [descriptors=std::move(descriptors),targets,&fence]{
                        try{
                            for(size_t i=0;i<descriptors.size();++i){
                                std::remove_reference_t<decltype(pool)>::publishOne(descriptors[i],targets[i]);
                                fence.publish(i+1);
                            }
                        }catch(...){fence.publish(SIZE_MAX);throw;}
                        fence.publish(SIZE_MAX);
                    });
                }else pool.publish(std::span(targets).first(count));''')
