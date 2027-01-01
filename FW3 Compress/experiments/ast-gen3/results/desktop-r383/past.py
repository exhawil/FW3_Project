from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
patch('plan.hpp','Shrink=14','Shrink=14,Past=15,PastMany=16')
patch('plan.hpp','inline bool linkedKind','inline bool pastKind(B kind){return kind==Past || kind==PastMany;}\ninline bool linkedKind')
patch('route-run.hpp','    bool fringe=false;', '    bool fringe=false;\n    View whole;\n    U arm=0;')
patch('engine.hpp','U width=0;', 'U width=0;\n    View whole;\n    U arm=0;')
patch('engine.hpp','type==Shrink)','type==Shrink || type==Past || type==PastMany)')
patch('engine.hpp','if(wire[11]==Linked)links.count=1;', 'if(wire[11]==Linked || wire[11]==Past)links.count=1;')
patch('engine.hpp','need(wire[11]==Bundle);','need(wire[11]==Bundle || wire[11]==PastMany);')
patch('engine.hpp','const Links& links,Out disposable={})','const Links& links,Out disposable={},bool past=false)')
patch('engine.hpp','return seal(wire,links.count>1?Bundle:Linked,','return seal(wire,past?(links.count>1?PastMany:Past):(links.count>1?Bundle:Linked),')
patch('engine.hpp','need((kind==Linked || kind==Bundle) && n==y.size());','need((kind==Linked || kind==Bundle || pastKind(kind)) && n==y.size());')
patch('schedule.hpp','struct Job {',(lab/'past.hpp').read_text()+'\nstruct Job {')
patch('schedule.hpp','    View encoded;', '    View encoded;\n    const Prefix* prefix=nullptr;\n    View prior;')
patch('schedule.hpp','return {width,api.fringe};','return {width,api.whole,api.arm,api.fringe};')
patch('schedule.hpp','                if(mode>=Wide && j.borrow.length && j.plan.kind==Duo && !j.plan.inspect){','''                bool past=false;
                if(j.prefix && j.plan.kind==Duo && !j.plan.inspect){
                    auto b=j.prefix->match(j.raw);
                    if(b.length>j.borrow.length)j.borrow=b,past=true;
                }
                if(mode>=Wide && j.borrow.length && j.plan.kind==Duo && !j.plan.inspect){''')
patch('schedule.hpp','j.length=w.link(j.raw,j.packet,j.borrow,j.disposable);','j.length=w.link(j.raw,j.packet,j.borrow,j.disposable,past);')
patch('schedule.hpp','                if(linkedKind(j.wire()[11]))w.residual','''                if(pastKind(j.wire()[11])){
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
                }else if(linkedKind(j.wire()[11]))w.residual''')
patch('stream.hpp','struct Batch {','struct Batch {\n    Prefix prefix;')
patch('stream.hpp','        auto maximum=quota(data,width);','''        auto maximum=quota(data,width);
        prefix.bytes={};
        if(width.arm && !width.whole.empty() && data.size()>=frame){
            auto pos=size_t(data.data()-width.whole.data());
            if(pos>=groupBytes)prefix.index(width.whole.subspan(pos-groupBytes,groupBytes),width.arm);
        }''')
patch('stream.hpp','        stats.jobs+=jobs.size();','        if(!prefix.bytes.empty())for(auto& j:jobs)j.prefix=&prefix;\n        stats.jobs+=jobs.size();')
patch('stream.hpp','    bool lastSpare=false;', '    View prior;\n    bool lastSpare=false;')
patch('stream.hpp','                job.restored={buf+pos,len};','                job.restored={buf+pos,len};\n                job.prior=prior;')
patch('stream.hpp','            // No background writer can hold this output.', '            if constexpr(requires{dst.keepsPrior();})prior={buf,n};\n            // No background writer can hold this output.')
patch('resident.hpp','struct Reserved:Destination {','struct Reserved:Destination {\n    void keepsPrior(){}')
for f in ['stream.hpp','window.hpp']:
    patch(f,'if(linkedKind(j.wire()[11])){','if(linkedKind(j.wire()[11]) || pastKind(j.wire()[11])){')
main=main.replace('api.predict=api.word=api.fringe=true;', 'need(arm<=6);api.predict=api.word=api.fringe=true;api.whole=x;api.arm=arm;')
(dst/'past.cpp').write_text(main)
