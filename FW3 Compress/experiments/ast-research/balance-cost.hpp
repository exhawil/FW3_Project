#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
#include <numeric>
#include <span>
#include <vector>
namespace balance {
using std::size_t;
using Packet=std::span<const unsigned char>;
struct Hints{
    unsigned tag=0,tiles=0,records=0;
    static Hints read(Packet p,size_t n){
        Hints result{};
        if(p.size()<10 || n>4194304)return result;
        if(p[0]==243){
            size_t count=(n+131071)/131072;
            if(p.size()<10+count)return result;
            result.tag=p[9+count];
            for(size_t j=0;j<count;++j)result.tiles+=std::popcount(p[9+j]);
        }else if(p[0]==151){
            result.tag=p[9];
            if(result.tag==139 && p.size()>=13)
                result.records=std::min<unsigned>(p[10]+(p[11]<<8)+(p[12]<<16),unsigned((p.size()-13)/9));
        }
        return result;
    }
};
}
