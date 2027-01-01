#pragma once
#include <array>
#include <algorithm>
#include <cstdint>
extern "C" void leadBlock(unsigned,const uint64_t*,size_t);
namespace orbit {
template<unsigned bits> struct Leads {
    static constexpr unsigned modes=16;
    std::array<uint64_t,8+3*modes+65> sums{};
    unsigned last=0,older=0,priorSlot=0;
    unsigned hist[8][1024]{};
    bool pending=false;
    bool wasRight[modes]{};
    ~Leads(){leadBlock(bits,sums.data(),sums.size());}
    void note(const BYTE* p,const BYTE* end,const BYTE* stop,const BYTE* anchor,
              const BYTE* base,U32* wide,U32 lo,U32 off,U32 h,U32 k,bool hit){
        ++sums[1];
        if(p==anchor)++sums[2];
        const bool hot=hit && p==anchor;
        if(!hot){pending=false;return;}
        ++sums[3];
        if(pending){
            ++sums[4];
            for(unsigned j=0;j<modes;++j)if(wasRight[j])++sums[8+2*modes+j];
        }
        pending=false;
        unsigned len=unsigned(stop-p);
        ++sums[8+3*modes+std::min(len,64u)];
        if(end-stop>=9){
            auto w=MEM_readLE64(stop);
            auto f=wide[ZSTD_hash8(w,bits,0)];
            bool valid=f>lo && f<U32(p-base) && MEM_readLE64(base+f)==w;
            if(valid)++sums[5];
            if(valid && U32(w>>8)!=MEM_readLE32(stop+1-off))++sums[6];
            if(valid && f==U32(p-base)-off+len)++sums[7];
        }
        const unsigned ix[]={h&1023u,k&1023u,off&1023u,priorSlot&1023u,last&1023u,
            (unsigned(p-base)-off)&1023u,p[0],(off^last)&1023u};
        unsigned forecasts[modes]={8,12,16,24,32,last,older,last==older?last:0};
        for(unsigned j=0;j<8;++j){
            forecasts[8+j]=hist[j][ix[j]];
            hist[j][ix[j]]=len;
        }
        for(unsigned j=0;j<modes;++j){
            auto v=forecasts[j];
            bool attempt=v && size_t(end-p)>=v+9;
            wasRight[j]=attempt && len==v;
            sums[8+j]+=attempt;
            sums[8+modes+j]+=wasRight[j];
        }
        pending=true;priorSlot=h;older=last;last=len;
    }
};
}
