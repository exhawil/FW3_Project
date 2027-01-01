// Same decisions as 175. Only for no-dictionary, one-shot frames <= 4 MiB.
// Read the next two slots after both writes, since hashes can alias.
// Never commit a speculative write. All conditional loads stay inside
// the accessible prefix, including when the table still has stale indices.
namespace lookahead {
struct Pair { U32 a,b,left,right; };
static inline Pair readPair(const BYTE* p,U32* table){
    const U32 a=U32(ZSTD_hash6Ptr(p,17)),b=U32(ZSTD_hash6Ptr(p+1,17));
    return {a,b,table[a],table[b]};
}
static inline bool six(const BYTE* a,const BYTE* b){
    return ((MEM_readLE64(a)^MEM_readLE64(b))&0xffffffffffffULL)==0;
}
template<unsigned policy>
static size_t parse(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,const void* src,size_t len){
    if(ms->cParams.hashLog!=17)
        return weave<6,6,2,true,6,Check::forward>(ms,seq,rep,src,len);
    const auto base=ms->window.base;
    auto p=static_cast<const BYTE*>(src);
    const auto end=p+len;
    const U32 low=ZSTD_getLowestPrefixIndex(ms,U32(end-base),ms->cParams.windowLog);
    const auto first=base+low;
    auto* table=ms->hashTable;
    U32 r0=rep[0],r1=rep[1],r2=rep[2];
    constexpr bool dual=policy==1 || policy==3 || policy==5;
    constexpr bool ahead=policy==2 || policy==3;
    constexpr bool twice=policy==4 || policy==5;
    while(end-p>=12){
        auto anchor=p;
        Pair cur=readPair(p,table);
        const BYTE* q;
        U32 distance,code;
        for(;;){
            const auto pos=U32(p-base);
            table[cur.a]=pos;table[cur.b]=pos+1;
            const auto skip=2+size_t(p-anchor)/128;
            const bool more=skip<=size_t(end-p)-12;
            Pair next{};
            if constexpr(ahead){
                if(more)next=readPair(p+skip,table);
            }else if constexpr(policy==6 || policy==7){
                if(more){
                    auto a=ZSTD_hash6Ptr(p+skip,17),b=ZSTD_hash6Ptr(p+skip+1,17);
                    if constexpr(policy==6){
                        PREFETCH_L1(table+a);
                        PREFETCH_L1(table+b);
                    }else{
                        next.a=U32(a);next.b=U32(b);
                    }
                }
            }
            const auto left=cur.left,right=cur.right;
            const bool lv=left>=low && left<pos,rv=right>=low && right<=pos;
            bool l=false,r=false;
            if constexpr(dual){
                l=lv & six(p,base+(lv?left:low));
                r=rv & six(p+1,base+(rv?right:low));
            }
            if(r0<=pos+2-low && MEM_read32(p+2)==MEM_read32(p+2-r0)){
                q=p+2;distance=r0;code=REPCODE1_TO_OFFBASE;
                if(q-distance>first && q[-1]==(q-distance)[-1])--q;
                goto match;
            }
            if constexpr(!dual){
                l=lv && six(p,base+left);
                if(!l)r=rv && six(p+1,base+right);
            }
            if(l|r){
                q=p+!l;distance=l?pos-left:pos+1-right;
                goto found;
            }
            if(!more)goto done;
            p+=skip;
            if constexpr(ahead)cur=next;
            else if constexpr(policy==7)cur={next.a,next.b,table[next.a],table[next.b]};
            else cur=readPair(p,table);
            if constexpr(twice){
                // A second pair uses exactly the same acceptance order. This
                // removes a loop edge without probing across an accepted match.
                const auto k=U32(p-base);
                table[cur.a]=k;table[cur.b]=k+1;
                if(r0<=k+2-low && MEM_read32(p+2)==MEM_read32(p+2-r0)){
                    q=p+2;distance=r0;code=REPCODE1_TO_OFFBASE;
                    if(q-distance>first && q[-1]==(q-distance)[-1])--q;
                    goto match;
                }
                if(cur.left>=low && cur.left<k && six(p,base+cur.left)){
                    q=p;distance=k-cur.left;goto found;
                }
                if(cur.right>=low && cur.right<=k && six(p+1,base+cur.right)){
                    q=p+1;distance=k+1-cur.right;goto found;
                }
                const auto step=2+size_t(p-anchor)/128;
                if(step>size_t(end-p)-12)goto done;
                p+=step;
                cur=readPair(p,table);
            }
        }
found:
        while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;
        code=OFFSET_TO_OFFBASE(distance);
        r2=r1;r1=r0;r0=distance;
match:
        {
        const size_t n=4+ZSTD_count(q+4,q+4-distance,end);
        ZSTD_storeSeq(seq,size_t(q-anchor),anchor,end,code,n);
        const auto probe=p;
        p=q+n;
        if(end-p<8)break;
        table[ZSTD_hash6Ptr(probe+2,17)]=U32(probe+2-base);
        table[ZSTD_hash6Ptr(p-2,17)]=U32(p-2-base);
        while(end-p>=8 && r1<=U32(p-base)-low && MEM_read32(p)==MEM_read32(p-r1)){
            const size_t k=4+ZSTD_count(p+4,p+4-r1,end);
            ZSTD_storeSeq(seq,0,p,end,REPCODE1_TO_OFFBASE,k);
            auto tmp=r1;r1=r0;r0=tmp;
            p+=k;
        }
        continue;
        }
done:
        p=anchor;
        break;
    }
    rep[0]=r0;rep[1]=r1;rep[2]=r2;
    return size_t(end-p);
}
}
extern "C" size_t researchAhead(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,const void* src,size_t len){
#define AHEAD(i) case 92+i:return lookahead::parse<i>(ms,seq,rep,src,len)
    switch(ms->cParams.targetLength){
        AHEAD(0);AHEAD(1);AHEAD(2);AHEAD(3);AHEAD(4);AHEAD(5);AHEAD(6);AHEAD(7);
    }
#undef AHEAD
    return len;
}
