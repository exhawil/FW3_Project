// Rebuild literals from the original source. A removed match can change
// repeat history or turn a zero-literal command into a nonzero one.
// Resolve its successors against the original history before recoding.
static U32 resolve(const U32* rep,U32 code,bool zero){
    if(OFFBASE_IS_OFFSET(code))return OFFBASE_TO_OFFSET(code);
    const U32 slot=OFFBASE_TO_REPCODE(code)-1+zero;
    return slot==3?rep[0]-1:rep[slot];
}
static bool removeMatch(unsigned test,U32 n,U32 d,bool recent,bool zero){
    switch(test){
        case 1:return !recent && n==6;
        case 2:return !recent && n==7;
        case 3:return !recent && n==8;
        case 4:return !recent && n==6 && d>=65536;
        case 5:return !recent && n<=7 && d>=262144;
        case 6:return !recent && n<=8 && d>=1048576;
        case 7:return !recent && n<=8 && zero;
        case 8:return !recent && n<=8 && !zero;
        case 9:return recent && n==4;
        case 10:return recent && n<=5 && zero;
        case 11:return recent && n<=5 && !zero;
        case 12:return !recent && d>=1048576;
        case 13:return !recent && n<=8 && d<4096;
        default:return false;
    }
}
template<unsigned mode>
static size_t replayBlock(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,const void* src,size_t len){
    auto& a=ablate::data;
    U32 history[]={rep[0],rep[1],rep[2]};
    const size_t tail=parse<mode>(ms,seq,history,src,len);
    const auto original=*seq;
    const BYTE* anchor=static_cast<const BYTE*>(src);
    auto p=anchor;
    auto end=p+len;
    U32 prev[]={rep[0],rep[1],rep[2]};
    if(a.blocks>=sizeof(a.byBlock)/sizeof(*a.byBlock))std::abort();
    a.byBlock[a.blocks++]=U32(original.sequences-original.sequencesStart);
    seq->lit=seq->litStart;
    seq->sequences=seq->sequencesStart;
    seq->longLengthType=ZSTD_llt_none;
    seq->longLengthPos=0;
    for(auto it=original.sequencesStart;it!=original.sequences;++it){
        auto size=ZSTD_getSequenceLength(&original,it);
        const U32 code=it->offBase;
        const U32 dist=resolve(prev,code,!size.litLength);
        ZSTD_updateRep(prev,code,!size.litLength);
        p+=size.litLength;
        ++a.commands;
        a.matched+=size.matchLength;
        if(removeMatch(a.test,size.matchLength,dist,!OFFBASE_IS_OFFSET(code),!size.litLength)){
            ++a.removed;
            a.omitted+=size.matchLength;
            p+=size.matchLength;
            continue;
        }
        const bool zero=p==anchor;
        U32 next=code;
        if(a.test==14 || resolve(rep,code,zero)!=dist){
            next=OFFSET_TO_OFFBASE(dist);
            for(U32 i=1;i<=3;++i)if(resolve(rep,i,zero)==dist){next=i;break;}
        }
        a.changed+=next!=code;
        ZSTD_storeSeq(seq,size_t(p-anchor),anchor,end,next,size.matchLength);
        ZSTD_updateRep(rep,next,zero);
        p+=size.matchLength;
        anchor=p;
    }
    if(size_t(end-p)!=tail){
        std::fprintf(stderr,"block %u test %u, tail %zu vs %td, %td commands\n",
            a.blocks,a.test,tail,end-p,original.sequences-original.sequencesStart);
        std::abort();
    }
    return size_t(end-anchor);
}
