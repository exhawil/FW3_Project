// For complete, verified, locally encoded Zstd frames only.
// Count the entire serialized literal and sequence sections, including tables.
extern "C" size_t ZSTD_frameHeaderSize(const void*,size_t);
static void budget(io::View frame){
    if(frame[4]!=2)return;
    auto v=frame.subspan(eng::header);
    auto fh=ZSTD_frameHeaderSize(v.data(),v.size());
    require(fh>=5 && fh<=v.size());
    size_t checksum=(v[4]&4)?4:0;
    size_t overhead=fh+checksum,unmatched=0;
    v=v.subspan(fh);
    bool last=false;
    while(!last){
        auto code=getField(v,3);
        v=v.subspan(3);overhead+=3;
        last=(code&1)!=0;
        unsigned kind=(code>>1)&3,n=code>>3;
        size_t bytes=kind==1?1:n;
        require(kind<3 && bytes<=v.size());
        auto block=v.first(bytes);v=v.subspan(bytes);
        if(kind<2){
            grouped[4][1+kind].add({1,bytes,n,0});unmatched+=n;
            continue;
        }
        require(bytes>=2);
        unsigned type=block[0]&3,fmt=(block[0]>>2)&3;
        size_t h,packed,raw;
        if(type<2){
            h=fmt==1?2:fmt==3?3:1;
            raw=getField(block,int(h))>>(h==1?3:4);
            packed=type==0?raw:1;
        }else{
            h=fmt<2?3:fmt+2;
            require(h<=block.size());
            const auto head=getField(block,int(std::min<size_t>(4,h)));
            const unsigned width=10+unsigned(h-3)*4;
            raw=(head>>4)&((1u<<width)-1);
            packed=(head>>(4+width))&((1u<<width)-1);
            if(h==5)packed+=size_t(block[4])<<10;
        }
        require(h+packed<bytes && raw<=131072);
        unmatched+=raw;
        auto seq=block.subspan(h+packed);
        size_t count=seq[0];
        if(count>=128){
            require(seq.size()>=2);
            count=count==255?0x7f00+getField(seq.subspan(1),2):((count-128)<<8)+seq[1];
        }
        require(count || seq.size()==1);
        grouped[4][3].add({1,h+packed,raw,h});
        grouped[4][4].add({1,seq.size(),0,count});
        grouped[5][type].add({1,h+packed,raw,h});
    }
    require(v.size()==checksum);
    auto size=getField(frame.subspan(5),3);
    require(unmatched<=size);
    grouped[4][0].add({1,overhead,size-unmatched,eng::header});
}
#ifdef ORBIT_LEDGER
static void ledger(const char* name,size_t record,size_t frame,io::View payload,const Counters& prev){
    if(payload[4]!=2)return;
    const auto& cur=grouped[4];
    std::fprintf(stderr,"%s,%zu,%zu,%u,%zu",name,record,frame,getField(payload.subspan(5),3),payload.size());
    for(unsigned k=0;k<5;++k)std::fprintf(stderr,",%zu",cur[k].bytes-prev[k].bytes);
    std::fprintf(stderr,",%zu,%zu,%zu\n",cur[0].matched-prev[0].matched,
                 cur[4].items-prev[4].items,cur[3].matched-prev[3].matched);
}
#endif
