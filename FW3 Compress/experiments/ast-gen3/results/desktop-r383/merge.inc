    bool combine(Links& local,Links b,U n)const{
        bool choose=b.length>local.length;
        if(!b.length)return false;
        if(arm<=2 || !local.length){
            if(choose)local=b;
            return choose;
        }
        const auto floor=arm==3?4096u:arm==4?32768u:arm==5?65536u:131072u;
        // Keep the longer list intact. Subtract it from each candidate in the
        // other list before ranking disjoint extras, with exact source shifts.
        auto& keep=choose?b:local;
        auto& add=choose?local:b;
        std::array<Borrow,Links::limit*2> parts;
        U count=0;
        for(U i=0;i<b.count;i++)b.spans[i].back=0;
        for(U i=0;i<add.count;i++){
            auto a=add.spans[i];
            U cur=a.dst,end=a.dst+a.length;
            auto take=[&](U stop){
                if(stop>=cur+floor){
                    need(count<parts.size());
                    parts[count++]={a.back,a.src+cur-a.dst,cur,stop-cur};
                }
            };
            for(U k=0;k<keep.count && cur<end;k++){
                auto s=keep.spans[k];
                if(s.dst>=end)break;
                take(s.dst);cur=std::max(cur,s.dst+s.length);
            }
            if(cur<end)take(end);
        }
        std::sort(parts.begin(),parts.begin()+count,[](auto a,auto b){return a.length>b.length || (a.length==b.length && a.dst<b.dst);});
        auto initial=keep.count;
        for(U i=0;i<count && keep.count<Links::limit;i++){
            auto a=parts[i];
            if(keep.length+a.length>n-131072)continue;
            keep.spans[keep.count++]=a;
            keep.length+=a.length;
        }
        if(keep.count!=initial){
            std::sort(keep.spans.begin(),keep.spans.begin()+keep.count,[](auto a,auto b){return a.dst<b.dst;});
            if(choose)local=keep;
            return false;
        }
        if(choose){
            for(U i=0;i<b.count;i++)b.spans[i].back=1;
            local=b;
        }
        return choose;
    }
