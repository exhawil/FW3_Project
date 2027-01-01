    static size_t sequences(View s,size_t raw,size_t limit){
        if(s.size()<20 || !raw || raw>frame)return 0;
        size_t extra=(s[0]==243 || s[0]==130)?(raw+131071)/131072:0;
        if((s[0]!=151 && s[0]!=243 && s[0]!=130) || s.size()<20+extra)return 0;
        s=s.subspan(10+extra);
        if(load(s.data())!=0xfd2fb528u)return 0;
        auto desc=s[4];
        if(desc&0x1f)return 0;
        size_t head=5+((desc&32)?0:1)+(desc>>6?size_t(1)<<(desc>>6):size_t((desc&32)!=0));
        if(head>=s.size())return 0;
        s=s.subspan(head);
        size_t sum=0;
        for(size_t n=1;n<=limit;++n){
            if(s.size()<3)return 0;
            auto p=s.data();
            U h=U(p[0])+(U(p[1])<<8)+(U(p[2])<<16);
            auto kind=(h>>1)&3;
            size_t len=kind==1?1:h>>3;
            if(kind==3 || len>s.size()-3)return 0;
            p+=3;
            if(kind==2){
                if(len<5)return 0;
                auto v=load(p);
                U mode=(v>>2)&3;
                size_t pos;
                if((v&0x80000c)==0x80000c){
                    size_t literals=(v&0x3ffff0)>>4;
                    if(v&0x400000)pos=3+literals;
                    else{
                        if(len<14)return 0;
                        B lengths[160];
                        U selector=p[5]>>6;
                        U header=selector?measure::widths::unpack(lengths,p+6,len-6,selector):160;
                        if(!header || 14+header>len)return 0;
                        pos=14+header;
                        for(U i=6+header;i<14+header;i+=2)pos+=p[i]+256*p[i+1];
                    }
                }else if(v&2){
                    pos=mode<=1?3+((v>>14)&1023):mode==2?4+(v>>18):5+(v>>22)+(U(p[4])<<10);
                }else{
                    size_t count=(mode&1)?mode==1?(v>>4)&4095:(v>>4)&1048575:(v&255)>>3;
                    pos=((mode&1)?mode==1?2:3:1)+((v&1)?1:count);
                }
                if(pos>len-2)return 0;
                sum+=p[pos]+256*p[pos+1];
            }
            if(h&1)return sum;
            s=s.subspan(3+len);
        }
        return sum*((raw+131071)/131072)/limit;
    }
    void orderSeq(){
        std::array<size_t,maxJoinedJobs> cost{},height{};
        for(size_t i=jobs.size();i-->0;){
            auto& j=jobs[i];
            if(linked)for(auto k=nodes[i].first;k!=SIZE_MAX;k=edges[k].next)
                height[i]=std::max(height[i],height[edges[k].child]+1);
            auto wire=j.wire();
            auto tag=wire[11];
            bool dep=linkedKind(tag)||pastKind(tag);
            size_t bytes=j.restored.size();
            size_t n=dep?bytes-j.borrow.length:bytes;
            size_t seq=0,map=0;
            if(tag==Duo || dep){
                auto s=wire.subspan(header);
                if(dep)s=s.first(s.size()-j.borrow.trailer());
                seq=sequences(s,n,option>=4?1:4);
                if(s.size() && (s[0]==243 || s[0]==130))map=n;
            }
            cost[i]=bytes+n+map*2+seq*64+wire.size();
            if(option%3==2)cost[i]+=height[i]*frame;
        }
        auto first=order.begin();
        if(option%3==0 && order.size()>workers.size()*2)first=order.end()-workers.size()*2;
        std::stable_sort(first,order.end(),[&](auto a,auto b){return cost[a]>cost[b];});
    }
