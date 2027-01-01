// Offline causal probe. All marks are derived after decoding 757 and
// 1417. No hints enter an archive or a non-instrumented encoder.
static void study(size_t frame,size_t n,U tag,const Trace& base,const Trace& dense,
                  size_t regular,size_t teacher,Context& ref,Context& audit,
                  Bytes& orig,Bytes& buf,Context& stock,auto lead,auto set,auto watch){
    std::vector<Hit> all,heads;
    Bytes which(n);
    size_t groups=0,multi=0,count=0,last=0,section=0;
    size_t miss=0,first=0,follow=0,shortOnly=0;
    bool seen=false;
    for(auto h:dense.hits){
        auto start=base.used.begin()+h.start;
        auto gap=size_t(std::count(start,start+h.n,0));
        if(!gap){count=0;continue;}
        if(!count || h.section!=section || h.start-last>=64){
            ++groups;count=0;seen=false;
        }
        if(++count==2)++multi;
        last=h.start+h.n;section=h.section;miss+=gap;
        if(h.n>=6)all.push_back(h);
        char category;
        if(seen){category=2;follow+=gap;}
        else if(h.n>=6){category=1;first+=gap;heads.push_back(h);seen=true;}
        else{category=3;shortOnly+=gap;}
        for(size_t i=h.start;i<last;++i)if(!base.used[i])which[i]=category;
    }
    check(first+follow+shortOnly==miss);
    std::vector<U> hint(n);
    const auto initial=lookups,initialSlots=slots;
    for(U mode=0;mode<(tag==139?1u:10u);++mode){
        size_t hints=0;
        std::fill(hint.begin(),hint.end(),0);
        auto put=[&](size_t i,U x){
            check(i<n);hints+=!hint[i];hint[i]=std::max(hint[i],x);
        };
        for(auto h:mode>=6 && mode<=8?all:heads){
            if(mode==0)continue;
            // Natural table with target / source / both positions.
            if(mode==2 || mode==3 || mode==7)put(h.start-h.d,1);
            if(mode==1 || mode==3 || mode==6 || mode==7)put(h.start,1);
            // Also supply a verified distance in teacher-assisted arms.
            if(mode==4 || mode==8)put(h.start,U(h.d+1));
            if(mode==5 && h.n>6)put(h.start+h.n-6,1);
            else if(mode==5)put(h.start,1);
            // Negative control shifts each target within the frame.
            if(mode==9)put((h.start+997)%n,1);
        }
        U stats[3]{};
        slots=lookups=0;
        set(observe);lead(hint.data(),nullptr);
        auto bytes=audit.pack(raw,n,buf.data());
        lead(nullptr,stats);set(nullptr);
        ref.restore(buf.data(),bytes,raw,dst,n);
        check((unsigned char)buf[0]==151 && (unsigned char)buf[9]==tag);
        if(mode==0){
            check(regular==bytes && !memcmp(orig.data(),buf.data(),bytes));
            check(initial==lookups && initialSlots==slots);
        }
        size_t covered[4]{},lost=0;
        Trace replay(n);
        if(tag!=139){
            tr=&replay;watch(emit);stock.restore(buf.data(),bytes,raw,dst,n);watch(nullptr);
            check(replay.compressed);
            for(size_t i=0;i<n;++i){
                if(replay.used[i] && !base.used[i])++covered[which[i]];
                if(base.used[i] && !replay.used[i])++lost;
            }
            check(base.copied+covered[0]+covered[1]+covered[2]+covered[3]==replay.copied+lost);
        }
        printf("%zu,%u,%zu,%u,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%u,%u,%u,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu\n",
               frame,mode,n,tag,regular,teacher,bytes,groups,multi,miss,first,follow,shortOnly,hints,
               stats[0],stats[1],stats[2],covered[1]+covered[2]+covered[3],covered[1],covered[2],
               covered[3],covered[0],lost,lookups,slots,replay.litBytes,replay.seqBytes);
    }
}
