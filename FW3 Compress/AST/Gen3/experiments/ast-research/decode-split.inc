{
    int const count=nbSeq;
    int i;
    long long t0,t1,t2;
    RETURN_ERROR_IF((unsigned)count>(1u<<16),corruption_detected,"");
    t0=ticks();
    for(i=0;i<count;++i)decoded[i]=ZSTD_decodeSequence(&seqState,isLongOffset,i+1==count);
    t1=ticks();
    for(i=0;i<count;++i){
        size_t const n=ZSTD_execSequence(op,oend,decoded[i],&litPtr,litEnd,prefixStart,vBase,dictEnd);
        if(ZSTD_isError(n))return n;
        op+=n;
    }
    t2=ticks();
    tally[0]+=t1-t0;tally[1]+=t2-t1;
    ++tally[2];tally[3]+=count;
    for(i=0;i<count;++i){
        seq_t const x=decoded[i];
        tally[4]+=x.litLength;tally[5]+=x.matchLength;
        tally[6]+=x.litLength==0;tally[7]+=x.litLength<=8;
        tally[8]+=x.matchLength<=6;tally[9]+=x.matchLength<=8;
        tally[10]+=x.matchLength<=16;tally[11]+=x.matchLength>32;
        tally[12]+=x.offset<8;tally[13]+=x.offset<16;
        tally[14]+=x.offset>=32768;tally[15]+=x.offset>=524288;
    }
    nbSeq=0;
}
