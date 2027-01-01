from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
sub('    bool lend=false;', '''    // Joined resident reads already have a validated forward graph.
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
    bool lend=false;''')
sub('        lend=linked && joinPrior;', '''        if(joinPrior && linked && !heavy)prioritize();
        lend=linked && joinPrior;''')
(dst/'selected.cpp').write_text(main)
