#pragma once
#include "balance-cost.hpp"
#include "duo-wide.hpp"
namespace balance {
// Read only descriptors for scheduling. A failed estimate leaves the
// frame in the queue. Actual decoding and validation stay mandatory.
struct Census {
    unsigned commands=0,tokens=0,parts=0;
    template<bool exact>
    bool walk(Packet p,size_t n,unsigned tag){
        if(tag!=238 && tag!=239)return true;
        size_t h=10+(p[0]==243?(n+131071)/131072:0);
        if(h>=p.size() || p.size()-h<6)return false;
        auto f=p[h+4];
        if(f!=0xa0 && f!=0x60 && f!=0x20)return false;
        h+=5+(1u<<(f>>6));
        for(unsigned i=0;i<128;++i){
            if(h>p.size() || p.size()-h<3)return false;
            unsigned code=wide::load24(p.data()+h);h+=3;
            unsigned kind=(code>>1)&3,size=kind==1?1:code>>3;
            if(kind==3 || size>131072 || size>p.size()-h)return false;
            auto q=p.data()+h;
            h+=size;
            if(kind==2){
                if(size<3)return false;
                unsigned info=wide::load24(q),z=0;
                if((info&WIDE_MARK)==WIDE_MARK){
                    unsigned len=(info&WIDE_LEN)>>4;
                    if(info&WIDE_RAW)z=3+len;
                    else{
                        if(size<6)return false;
                        unsigned field=wide::load24(q+3);
                        auto t=field&0x3fffff;
                        if(!t || t>len || len>131072)return false;
                        tokens+=t;
                        if constexpr(exact){
                            unsigned char lengths[160];
                            unsigned head=field>>22?wide::widths::unpack(lengths,q+6,size-6,field>>22):160;
                            if(!head || 14+head>size)return false;
                            z=14+head;
                            for(unsigned j=6+head;j<14+head;j+=2)z+=q[j]+256*q[j+1];
                        }else{
                            // Approximate the command stream without expanding
                            // length codes or touching the next cache lines.
                            unsigned cost=96+(t*3)/4;
                            commands+=size>cost?(size-cost)/3:0;
                            ++parts;
                            if(code&1)return true;
                            continue;
                        }
                    }
                }else{
                    unsigned type=info&3,fmt=(info>>2)&3;
                    unsigned bytes=type<2?(fmt==1?2:fmt==3?3:1):(fmt<=1?3:fmt+2);
                    if(size<bytes)return false;
                    uint64_t field=0;std::memcpy(&field,q,bytes);
                    z=bytes+unsigned(type==0?field>>(bytes==1?3:4):type==1?1:field>>(4*bytes+2));
                }
                if(z>size-2)return false;
                commands+=q[z]+256*q[z+1];++parts;
            }
            if(code&1)return true;
        }
        return false;
    }
};
}
