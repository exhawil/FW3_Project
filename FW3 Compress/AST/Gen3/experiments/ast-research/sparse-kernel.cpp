// Private to the AST experiment. Keep the sparse operator outside the
// link-time optimizer so its copy policy cannot affect the general parser.
#include <algorithm>
#include <bit>
#include <span>
#include <cstdint>
#include <cstring>
#include <vector>
#include <stdexcept>
#include <immintrin.h>
#define XXH_INLINE_ALL
#include <xxhash.h>
using Byte=unsigned char;
using Input=std::span<const Byte>;
using Output=std::span<Byte>;
constexpr size_t limit=4u<<20;
static void expect(bool ok){if(!ok)throw std::runtime_error("invalid block");}
#include "islands.hpp"
#include "flat.hpp"
#include "sparse-kernel.hpp"
size_t sparse_kernel::pack(Input src,Output dst,std::vector<uint32_t>& table,unsigned mode,bool parallel){
    if(mode==214)switch(flat::clusterMode){
    case 1:return flat::seal<4>(src,dst,table,mode,parallel);
    case 13:return flat::seal<4,flat::cluster<true>>(src,dst,table,mode,parallel);
    case 18:return flat::seal<4,flat::cluster<false>>(src,dst,table,mode,parallel);
    }
    return flat::seal(src,dst,table,mode,parallel);
}
void sparse_kernel::restore(Input s,Output dst){
    expect(s.size()>=13 && s[0]==151);
    auto records=islands::get(s.data()+10);
    if(s[9]==244){
        expect(records!=0);
#ifdef RESEARCH_GAP_FIXED
        flat::restoreGaps<4,2048>(s,dst);
#else
        flat::restoreGaps<4>(s,dst);
#endif
    }else{
        expect(s[9]==139);
        if(records)flat::restoreGaps(s,dst);
        else flat::open(s,dst,214);
    }
}
