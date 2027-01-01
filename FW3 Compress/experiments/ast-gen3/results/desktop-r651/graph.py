from pathlib import Path
exec(Path(__file__).with_name('batch.py').read_text())
patch('resident.hpp','    void submit(Batch& b,','    bool hadAlias=false;\n    void submit(Batch& b,')
patch('resident.hpp','        if(queued)for(auto& j:b.jobs)if(pastKind(j.wire()[11])){flush();break;}','''        if(queued && hadAlias)for(auto& j:b.jobs)if(pastKind(j.wire()[11])){flush();break;}
        hadAlias=b.count!=b.jobs.size();''')
patch('schedule.hpp','    bool linked=false;','    bool linked=false,joinPrior=false;')
patch('schedule.hpp','        scans.clear();linked=false;', '''        scans.clear();linked=false;joinPrior=!localIndex.empty();
        if(joinPrior)need(!write && jobs.size()==localIndex.size() && jobs.size()<=384);''')
patch('schedule.hpp','                if(pastKind(j.wire()[11])){','                if(!joinPrior && pastKind(j.wire()[11])){')
patch('schedule.hpp','}else if(linkedKind(j.wire()[11]))w.residual','}else if(linkedKind(j.wire()[11]) || pastKind(j.wire()[11]))w.residual')
patch('schedule.hpp','                if(!linkedKind(wire[11]))continue;', '''                const bool prior=joinPrior && pastKind(wire[11]);
                if(!linkedKind(wire[11]) && !prior)continue;''')
patch('schedule.hpp','                nodes[i].pending.store(b.count+1,std::memory_order_relaxed);', '''                if(prior){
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
                nodes[i].pending.store(b.count+1,std::memory_order_relaxed);''')
patch('schedule.hpp','        need(depth<cohort);','        need(depth<(joinPrior?jobs.size():cohort));')
patch('schedule.hpp','        if(linkedKind(j.wire()[11])){','''        const bool prior=joinPrior && pastKind(j.wire()[11]);
        if(prior || linkedKind(j.wire()[11])){''')
patch('schedule.hpp','auto fragment=jobs[i-b.back].restored.subspan(b.src,b.length);','auto fragment=prior?j.prior.subspan(b.src,b.length):View(jobs[i-b.back].restored.subspan(b.src,b.length));')
(dst/'graph.cpp').write_text(main)
