#pragma once
#include <cstdint>
extern "C" void shortRows(unsigned,const uint64_t*);
namespace orbit {
template<unsigned bits>
struct ShortAudit {
    // Four probe classes. Count which of the short-source reads have
    // information absent from the full candidate or the recent offset.
    uint64_t rows[4][16]{};
    unsigned prev=0;
    void add(bool boundary,bool same,bool full,bool part,U32 rx,U32 ry,U32 current,
             U32 back,const BYTE* base,U32 pos,U32 origin){
        auto& r=rows[(boundary?0:1)+(prev?2:0)];
        ++r[0];
        if(same)++r[1];else if(full)++r[2];else if(!ry)++r[3];
        else if(ry==rx)++r[4];else if(ry==back)++r[5];else ++r[6];
        r[7]+=part && !same && !full;
        r[8]+=part && !same && !full && ry!=rx && ry!=back;
        r[9]+=ry && ry==rx;
        r[10]+=ry!=0;
        r[11]+=rx!=0;
        r[12]+=ry && !same && !full && (pos-ry<origin);
        r[13]+=ry && !same && !full && (BYTE(current)!=base[pos-ry]);
        r[14]+=ry && !same && !full && ry>8192;
        r[15]+=ry && !same && !full && ry>32768;
        prev=full && !same;
    }
    ~ShortAudit(){for(unsigned j=0;j<4;++j)shortRows(bits*4+j,rows[j]);}
};
}
