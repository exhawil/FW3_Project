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
            bool transform=(tag==Duo || link) && wire.size()>header &&
                (wire[header]==243 || wire[header]==130);
            mapped+=transform;
            size_t h=0;
            for(auto k=nodes[i].first;k!=SIZE_MAX;k=edges[k].next)
                h=std::max(h,height[edges[k].child]+1);
            height[i]=h;
            size_t map=transform?raw:0;
            cost[i]=bytes+raw+wire.size()+2*map+h*frame;
            if(option==2)cost[i]=bytes+raw+wire.size()+map+h*frame;
            if(option==3)cost[i]=bytes+raw+wire.size()+2*map+h*frame/2;
            if(option==4)cost[i]=bytes+raw+wire.size()+2*map+h*frame*2;
            if(option==5)cost[i]=bytes+raw+wire.size()+h*frame;
            if(option==6)cost[i]=wire.size()*2+raw+map+h*frame;
        }
        if(mapped*4<jobs.size())return;
        std::stable_sort(order.begin(),order.end(),[&](auto a,auto b){return cost[a]>cost[b];});
    }
