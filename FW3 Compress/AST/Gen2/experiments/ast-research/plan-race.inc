// Local, single-worker diagnostic. Replay only the decision and compaction
// on the exact tokens, tree and bytes produced by the normal writer.
static unsigned raceSet,raceFrame,raceId;
static void race(const Plan& plan,size_t cap,const B* in,U n,const uint16_t* sym,U t,
                 const Code* code,U head,U total){
    static uint16_t tmp[limit],gold[limit];
    static B dst[limit+64],scratch[limit+64],original[limit+64];
    U want=0,kept=0,bits=0,bytes=0;
    const auto id=raceId++;
    for(int pass=-1;pass<7;++pass)for(U j=0;j<7;++j){
        U m=pass<0?j:(j+pass+id)%7;
        std::memcpy(tmp,sym,t*2);
        B* dest=dst;size_t remaining=cap,raw=n;
        U count=t,cost=total,prefix=0;
        _mm_lfence();auto start=__rdtsc();
        switch(m){
#define RUN(k) case k:prefix=plan.execute<k>(dest,remaining,in,raw,tmp,count,code,head,cost,scratch);break
            RUN(0);RUN(1);RUN(2);RUN(3);RUN(4);RUN(5);RUN(6);
#undef RUN
        }
        _mm_lfence();auto elapsed=__rdtsc()-start;
        if(pass<0 && !j){
            want=prefix;kept=count;bytes=U(raw);bits=cost;
            std::memcpy(original,dst,want);std::memcpy(gold,tmp,kept*2);
        }
        if(prefix!=want || cost!=bits || raw!=bytes || kept!=count || dest!=dst+want ||
           remaining!=cap-want || std::memcmp(original,dst,want) || std::memcmp(gold,tmp,kept*2))
            throw std::runtime_error("plan output differs");
        printf("%u,%u,%u,%d,%u,%u,%u,%u,%u,%u,%llu\n",raceSet,raceFrame,id,pass,m,n,t,want,bytes,kept,elapsed);
    }
}
