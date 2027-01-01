#pragma once
#include "../ast-engine/compact_count.hpp"
#include "orbit-front.hpp"
#ifdef JOIN_TAG
#include "join-tag.hpp"
#endif
namespace joined {
// Thread-local experiment selector. Bits 0, 1 and 2 replace the text,
// ordinary and transformed frame parsers respectively. Keep both coders
// on exactly the same preprocessing, table lifetime and search parameters.
struct Audit {unsigned long long calls[6]{},bytes[6]{};};
static thread_local Audit audit;
static thread_local unsigned mask=7,route=0;
#ifdef JOIN_TAG
static thread_local const BYTE* origin;
static thread_local unsigned long long fastBytes;
extern "C" __declspec(dllexport) unsigned long long readFastBytes(){
    auto result=fastBytes;fastBytes=0;return result;
}
#endif
extern "C" __declspec(dllexport) void setJoin(unsigned m){mask=m;audit={};}
extern "C" __declspec(dllexport) void readJoin(Audit* p){*p=audit;audit={};}
inline bool start(std::vector<U32>& table,unsigned mode){
    route=mode==262?0:mode==285?1:mode==290?2:3;
    if(route==3 || !(mask&(1u<<route)))return false;
    table.assign((route==0?1u<<15:1u<<17)+(1u<<13),0);
    return true;
}
inline bool take(size_t n){
    if(route>=3)return false;
    bool use=(mask&(1u<<route))!=0;
    auto i=route+3*unsigned(use);
    audit.calls[i]++;audit.bytes[i]+=n;
    return use;
}
inline size_t run(ZSTD_MatchState_t* m,SeqStore_t* s,U32* r,const void* p,size_t n,U32* table){
    if(n<9)return n;
#ifdef JOIN_TAG
    if((mask>>3) && duoMode==4 && origin){
        const auto end=static_cast<const BYTE*>(p)+n;
        auto floor=m->window.base+ZSTD_getLowestPrefixIndex(m,U32(end-m->window.base),m->cParams.windowLog);
        if(floor>=origin && floor<=static_cast<const BYTE*>(p) && size_t(end-origin)<=(1u<<22)){
            startDirect(s);fastBytes+=n;
#define SEALED_CASE(i) case i:return route==0?tagged<15,i>(m,s,r,p,n,table,origin):tagged<17,i>(m,s,r,p,n,table,origin)
            switch(mask>>3){
                SEALED_CASE(1);SEALED_CASE(2);SEALED_CASE(3);
                SEALED_CASE(4);SEALED_CASE(5);SEALED_CASE(6);
            }
#undef SEALED_CASE
        }
    }
#endif
    // Unlike the upstream fast parser, Orbit needs two full tables.
    // Never alias the small stock hash area or depend on a chain table.
    auto wide=m->hashTable,slim=m->chainTable;
    m->hashTable=table;
    m->chainTable=table+(route==0?1u<<15:1u<<17);
    size_t tail;
#ifdef JOIN_DIRECT
    if(startDirect(s))
        tail=route==0?orbit::front<15,4,26,0,true>(m,s,r,p,n):orbit::front<17,4,0,0,true>(m,s,r,p,n);
    else
#endif
        tail=route==0?orbit::front<15,4,26>(m,s,r,p,n):orbit::front<17,4>(m,s,r,p,n);
    m->hashTable=wide;m->chainTable=slim;
    return tail;
}
}
