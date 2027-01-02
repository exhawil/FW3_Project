#pragma once
#include <cstdint>
#include <cstring>
#ifndef _WIN32
#define AST4_EXPORT
#else
#define AST4_EXPORT __declspec(dllexport)
#endif
namespace fw3::ast4 {
using B=uint8_t;
using U=uint32_t;
constexpr U tile=65536;
// Only insert zero bits. A short leading field and the last word are padded
// individually. The CPU inverse needs no GPU, file type or external dictionary.

extern "C" AST4_EXPORT int insert4(const B* src,U n,U width,U start,B* dst,U capacity){
    if(!n||n>tile||width<3||width>tile*8||start>=width)return -1;
    U used=0;
    for(U i=0;i<n*8;){
        U len=(!i && start)?start:width;
        if(len>n*8-i)len=n*8-i;
        U bytes=(len+7)/8;
        if(used+bytes>capacity)return -1;
        for(U j=0;j<len;j+=8){
            U k=i+j,l=k>>3;
            U bits=src[l]|(l+1<n?U(src[l+1])<<8:0);
            U take=len-j>8?8:len-j;
            dst[used++]=(bits>>(k&7))&((1u<<take)-1);
        }
        i+=len;
    }
    return used;
}
extern "C" AST4_EXPORT int remove4(const B* src,U bytes,U width,U start,B* dst,U n){
    if(!n||n>tile||width<3||width>tile*8||start>=width)return -1;
    memset(dst,0,n);
    U used=0;
    for(U i=0;i<n*8;){
        U len=(!i && start)?start:width;
        if(len>n*8-i)len=n*8-i;
        if(used+(len+7)/8>bytes)return -1;
        for(U j=0;j<len;j+=8){
            U k=i+j,l=k>>3,take=len-j>8?8:len-j;
            U bits=src[used++];
            if(bits>>take)return -1;
            dst[l]|=B(bits<<(k&7));
            if(take+(k&7)>8)dst[l+1]|=B(bits>>(8-(k&7)));
        }
        i+=len;
    }
    return used==bytes?0:-1;
}
}
#undef AST4_EXPORT
