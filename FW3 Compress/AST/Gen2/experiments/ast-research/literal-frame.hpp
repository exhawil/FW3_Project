#pragma once
#include "duo-wide.hpp"
namespace wide {
// The section may be followed by commands. Return only bytes consumed.
// Decode into the suffix of the existing padded literal buffer and close
// the gaps from left to right. No history is modified by this expansion.
inline size_t readPlanned(Decoder& dec,B* dst,size_t& count,const B* p,size_t cap){
    if(cap<6 || (load24(p)&WIDE_RAW) || !(load24(p+3)&(1u<<21)))
        return dec.read<4,5>(dst,count,p,cap);
    U h=load24(p),n=(h&WIDE_LEN)>>4,runs=load24(p+3)^(1u<<21);
    if((h&WIDE_MARK)!=WIDE_MARK || n>limit || !runs || runs>n/64)return fail;
    U pos=0,raw=0,off=6;
    for(U i=0;i<runs;++i){
        if(cap-off<6)return fail;
        U at=load24(p+off),len=load24(p+off+3);off+=6;
        if((i && at<=pos) || at>n || len<64 || len>n-at || len>cap-off)return fail;
        pos=at+len;raw+=len;off+=len;
    }
    if(raw>=n || cap-off<6)return fail;
    // Validate before reading into a smaller buffer, including bad n.
    U rh=load24(p+off);
    if((rh&(WIDE_RAW|WIDE_MARK))!=WIDE_MARK || ((rh&WIDE_LEN)>>4)!=n-raw)return fail;
    size_t len=0;
    auto used=dec.read<4,5>(dst+raw,len,p+off,cap-off);
    if(used>cap-off || len!=n-raw)return fail;
    U w=0,left=raw;
    const B* q=p+6;
    for(U i=0;i<runs;++i){
        U at=load24(q),size=load24(q+3);q+=6;
        if(at!=w)std::memmove(dst+w,dst+w+left,at-w);
        std::memcpy(dst+at,q,size);q+=size;
        w=at+size;left-=size;
    }
    // After the last run the remaining suffix is already in place.
    count=n;return off+used;
}
}
