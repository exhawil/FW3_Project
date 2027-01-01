// Plan the spans before emitting bits. When the output can overwrite
// a later source span, stage the prefix in unused lane storage. A sum gives
// both byte length and bit cost of a 64-token group without carry.
#ifdef PLAN_CLOCK
struct PlanStats{
    W calls,bytes,tokens,groups,table,walk,back,emit,skipped,removed,records;
    static W now(){_mm_lfence();return __rdtsc();}
    void mark(W& tick,W& dest){auto stop=now();dest+=stop-tick;tick=stop;}
};
static PlanStats measured;
#endif
#ifdef PLAN_FORWARD
#include "plan-forward.inc"
#endif
struct Plan{
    const U* atoms;
    U mode;
#ifdef LITERAL_LAZY
    W triples;
#ifdef PLAN_FORWARD
    template<U method=PLAN_FORWARD>
#endif
#if defined(_MSC_VER)
    __declspec(noinline)
#else
    __attribute__((noinline))
#endif
#endif
    U execute(B*& dst,size_t& cap,const B* src,size_t& n,uint16_t* sym,U& t,
              const Code* code,U head,U& total,B* staging)const{
        U groups=t/64;
        if(!groups || (mode==4 && (n+3-head-total/8)*8>n))return 0;
        U score[alpha];
#ifdef PLAN_CLOCK
        auto tick=PlanStats::now();
        ++measured.calls;measured.bytes+=n;measured.tokens+=t;measured.groups+=groups;
#endif
#ifdef LITERAL_LAZY
        for(U i=0;i<256;++i)score[i]=65536|code[i].len;
        for(U i=256;i<alpha;++i)score[i]=(U(2+((triples>>(i-256))&1))<<16)|code[i].len;
#else
        for(U i=0;i<alpha;++i)score[i]=((atoms[i]>>24)<<16)|code[i].len;
#endif
#ifdef PLAN_PILOT
        // Sample actual full groups at a regular spacing before scanning
        // the whole section. A sampled deficit triggers the original search.
        if(mode>=8 && groups>=32){
            U step=mode==8?8:mode==9?16:32;
            U g=step/2;
            for(;g<groups;g+=step){
                U sum=priceGroup<0>(score,sym+64*g);
                if((sum>>16)*31<(sum&65535)*4)break;
            }
            if(g>=groups)return 0;
        }
#endif
        constexpr U maxGroups=limit/64;
#ifdef PLAN_CLOCK
        measured.mark(tick,measured.table);
#endif
#ifdef PLAN_FORWARD
        static_assert(method<=6);
        struct Legacy{U costs[maxGroups];B states[maxGroups];};
        struct Ranges{Range spans[(maxGroups+1)/2];};
        std::conditional_t<method==0,Legacy,Ranges> work;
        U raw=0,bits=0,runs=0;
        if constexpr(method){
            runs=forwardRanges<method-1>(score,sym,groups,work.spans,raw,bits);
        }else{
        auto& costs=work.costs;
        auto& states=work.states;
#else
        U raw=0,bits=0,runs=0;
        U costs[maxGroups];
        B states[maxGroups];
#endif
        int c=0,r=100000000;
        for(U g=0;g<groups;++g){
            auto p=sym+64*g;
            U sum=0;
            for(U k=0;k<64;++k)sum+=score[p[k]];
            costs[g]=sum;
            int nextC=std::min(c,r)+int(sum&65535)*4;
            int nextR=std::min(c+192,r)+int(sum>>16)*(mode>=3?31:32);
            states[g]=B((r<c)|((r<=c+192)<<1));
            c=nextC;r=nextR;
        }
#ifdef PLAN_CLOCK
        measured.mark(tick,measured.walk);
#endif
        U state=r<c;
        for(U g=groups;g-->0;){
            U prior=(states[g]>>state)&1;
            if(state){
                raw+=costs[g]>>16;bits+=costs[g]&65535;
                runs+=!prior;
            }
            states[g]=B(state);state=prior;
        }
#ifdef PLAN_CLOCK
        measured.mark(tick,measured.back);
#endif
#ifdef PLAN_FORWARD
        }
#endif
        if(!raw || raw>=n)return 0;
        U prefix=6+raw+6*runs;
        U upper=head+(total-bits)/8+4;
        // Reserve enough space for every possible stop-byte alignment.
        if(upper>=n-raw+3 || prefix+upper>cap || prefix+upper>=n+3 ||
           prefix+upper>head+total/8+1+(mode>=3?raw/32:0))return 0;
#ifdef LITERAL_MARK
        auto target=dst;
        if(std::uintptr_t(dst)<std::uintptr_t(src+n) && std::uintptr_t(src)<std::uintptr_t(dst+prefix))
            target=staging;
        writeSize(target,U(n),false);store24(target+3,runs|(1u<<21));
#else
        auto target=dst;
        dst[-1]=2;store24(dst,U(n));store24(dst+3,runs);
#endif
        auto w=target+6;
        U pos=0,kept=0,g=0;
#ifdef PLAN_FORWARD
        if constexpr(method){
            for(U i=0;i<runs;++i){
                auto r=work.spans[i];
                U count=(r.first-g)*64;
                if(kept!=g*64 && count)std::memmove(sym+kept,sym+64*g,count*sizeof(*sym));
                kept+=count;g=r.last;
                store24(w,r.from);store24(w+3,r.to-r.from);
                std::memcpy(w+6,src+r.from,r.to-r.from);w+=6+r.to-r.from;
            }
            U tail=t-g*64;
            std::memmove(sym+kept,sym+64*g,tail*sizeof(*sym));
            kept+=tail-t%64;
        }else{
        auto& costs=work.costs;
        auto& states=work.states;
#endif
        while(g<groups){
            U first=g,start=pos;
            bool skip=states[g]!=0;
            do{pos+=costs[g++]>>16;}while(g<groups && states[g]==skip);
            if(skip){
                store24(w,start);store24(w+3,pos-start);
                std::memcpy(w+6,src+start,pos-start);w+=6+pos-start;
            }else{
                if(first*64!=kept)std::memmove(sym+kept,sym+first*64,(g-first)*64*sizeof(*sym));
                kept+=(g-first)*64;
            }
        }
        std::memmove(sym+kept,sym+groups*64,(t%64)*sizeof(*sym));
#ifdef PLAN_FORWARD
        }
#endif
        if(target!=dst)std::memcpy(dst,target,prefix);
#ifdef PLAN_CLOCK
        measured.mark(tick,measured.emit);
        measured.skipped+=raw;measured.removed+=t-kept-t%64;measured.records+=runs;
#endif
        t=kept+t%64;dst+=prefix;cap-=prefix;n-=raw;total-=bits;
        return prefix;
    }
};
