// Alternate two key lengths without an additional probe per position.
// The two banks occupy exactly 2^hashLog entries together. Equal keys share a bank.
template<unsigned key>
static inline size_t probeHash(const BYTE* p,unsigned log){
    if constexpr(key<=7)return ZSTD_hashPtr(p,log,key);
    else {
    // Retain all of bytes 1..5 and a projection of the continuation.
    // Can two occurrences still vote for each other after a partial change?
    constexpr U64 suffixes[]={0x0001,0x0003,0x000f,0x0080,0x00c0,0x00f0,
                              0x01ff,0x0fff,0x80ff,0xc0ff,0xf0ff,0xc0c0,0xf0f0,0xff00};
    constexpr U64 mask=0xffffffffffULL|(suffixes[key-8]<<40);
    return ZSTD_hash7(MEM_readLE64(p)&mask,log,0);
    }
}
// Use a four-byte lookup, then allow the fifth and sixth byte on either
// side. Do not look behind the literal run or the accessible prefix.
enum class Check {scalar,window,forward};
template<unsigned minimum,Check check>
static inline bool enough(const BYTE* p,const BYTE* q,const BYTE* anchor,const BYTE* first){
    if constexpr(check==Check::window){
        static_assert(minimum==5);
        if(q==first)return ((MEM_readLE64(p)^MEM_readLE64(q))&0xffffffffffULL)==0;
        // Bytes [0,4] or [-1,3]. The latter may not cross the literal boundary.
        const U64 diff=MEM_readLE64(p-1)^MEM_readLE64(q-1);
        return ((diff&0xffffffffff00ULL)==0) | ((p!=anchor)&((diff&0xffffffffffULL)==0));
    }
    if constexpr(check==Check::forward){
        constexpr U64 mask=(1ULL<<(8*minimum))-1;
        return ((MEM_readLE64(p)^MEM_readLE64(q))&mask)==0;
    }
    if(MEM_read32(p)!=MEM_read32(q))return false;
    if constexpr(minimum==4)return true;
    if constexpr(minimum==5)
        return p[4]==q[4] || (p>anchor && q>first && p[-1]==q[-1]);
    if(MEM_read16(p+4)==MEM_read16(q+4))return true;
    if(p==anchor || q==first || p[-1]!=q[-1])return false;
    return p[4]==q[4] || (p-anchor>=2 && q-first>=2 && p[-2]==q[-2]);
}
template<unsigned A,unsigned B,unsigned stride,bool fill,unsigned minimum=4,Check check=Check::scalar>
static size_t weave(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,const void* src,size_t len){
    const auto base=ms->window.base;
    auto anchor=static_cast<const BYTE*>(src);
    const auto end=anchor+len;
    const U32 low=ZSTD_getLowestPrefixIndex(ms,U32(end-base),ms->cParams.windowLog);
    const auto first=base+low;
    U32* const table=ms->hashTable;
    const unsigned log=ms->cParams.hashLog-(A!=B);
    U32* const other=A==B?table:table+(1u<<log);
    auto a=[&](const BYTE* q)->U32&{return table[probeHash<A>(q,log)];};
    auto b=[&](const BYTE* q)->U32&{return other[probeHash<B>(q,log)];};
    U32 r0=rep[0],r1=rep[1],r2=rep[2];
    auto p=anchor;
    while(end-p>=12){
        // Independent lookup chains. Always seed both positions, including on rep hits.
        auto& u=a(p);
        auto& v=b(p+1);
        const U32 left=u,right=v,pos=U32(p-base);
        u=pos;v=pos+1;
        const BYTE* q;
        U32 distance,code;
        if(r0<=pos+2-low && MEM_read32(p+2)==MEM_read32(p+2-r0)){
            q=p+2;distance=r0;code=REPCODE1_TO_OFFBASE;
            if(q-distance>first && q[-1]==(q-distance)[-1])--q;
        }else{
            if(left>=low && left<pos && enough<minimum,check>(p,base+left,anchor,first)){
                q=p;distance=pos-left;
            }else if(right>=low && right<pos+1 && enough<minimum,check>(p+1,base+right,anchor,first)){
                q=p+1;distance=pos+1-right;
            }else{
                const size_t skip=stride+size_t(p-anchor)/128;
                if(skip>size_t(end-p))break;
                p+=skip;continue;
            }
            while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;
            code=OFFSET_TO_OFFBASE(distance);
            r2=r1;r1=r0;r0=distance;
        }
        size_t n=4+ZSTD_count(q+4,q+4-distance,end);
        ZSTD_storeSeq(seq,size_t(q-anchor),anchor,end,code,n);
        const auto probe=p;
        p=q+n;anchor=p;
        if(end-p<8)break;
        if constexpr(fill)a(probe+2)=U32(probe+2-base);
        b(p-2)=U32(p-2-base);
        while(end-p>=8 && r1<=U32(p-base)-low && MEM_read32(p)==MEM_read32(p-r1)){
            size_t k=4+ZSTD_count(p+4,p+4-r1,end);
            ZSTD_storeSeq(seq,0,p,end,REPCODE1_TO_OFFBASE,k);
            auto tmp=r1;r1=r0;r0=tmp;
            p+=k;anchor=p;
        }
    }
    rep[0]=r0;rep[1]=r1;rep[2]=r2;
    return size_t(end-anchor);
}
extern "C" size_t researchWeave(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,
                                const void* src,size_t len){
    switch(ms->cParams.targetLength){
        case 51:return weave<7,5,3,true>(ms,seq,rep,src,len);
        case 52:return weave<5,7,3,true>(ms,seq,rep,src,len);
        case 53:return weave<6,5,3,true>(ms,seq,rep,src,len);
        case 54:return weave<5,5,3,true>(ms,seq,rep,src,len);
        case 55:return weave<7,5,3,false>(ms,seq,rep,src,len);
        case 56:return weave<7,5,4,true>(ms,seq,rep,src,len);
        case 57:return weave<7,5,2,true>(ms,seq,rep,src,len);
        case 58:return weave<6,6,3,true>(ms,seq,rep,src,len);
#define PROJECTION(k) case 60+(k)-8:return weave<k,k,3,true>(ms,seq,rep,src,len)
        PROJECTION(8); PROJECTION(9); PROJECTION(10); PROJECTION(11);
        PROJECTION(12); PROJECTION(13); PROJECTION(14); PROJECTION(15);
        PROJECTION(16); PROJECTION(17); PROJECTION(18); PROJECTION(19);
        PROJECTION(20); PROJECTION(21);
#undef PROJECTION
        case 74:return weave<4,4,3,true,4>(ms,seq,rep,src,len);
        case 75:return weave<4,4,3,true,5>(ms,seq,rep,src,len);
        case 76:return weave<4,4,3,true,6>(ms,seq,rep,src,len);
        case 77:return weave<4,4,4,true,5>(ms,seq,rep,src,len);
        case 78:return weave<4,4,2,true,5>(ms,seq,rep,src,len);
        case 79:return weave<4,4,3,false,5>(ms,seq,rep,src,len);
#define CHECK_PAIR(id,key,min,kind) \
        case id:return weave<key,key,3,true,min,Check::kind>(ms,seq,rep,src,len); \
        case id+1:return weave<key,key,2,true,min,Check::kind>(ms,seq,rep,src,len)
        CHECK_PAIR(80,4,5,window);
        CHECK_PAIR(82,4,5,forward);
        CHECK_PAIR(84,5,5,forward);
        CHECK_PAIR(86,5,6,forward);
        CHECK_PAIR(88,6,6,forward);
        CHECK_PAIR(90,7,7,forward);
#undef CHECK_PAIR
        default:return weave<7,7,3,true>(ms,seq,rep,src,len);
    }
}
