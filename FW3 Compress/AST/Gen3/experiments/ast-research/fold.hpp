#pragma once
#include <cstdint>
// The first (2^cut)-1 ranks have no bypass field. Later ranks keep
// the existing logarithmic buckets, shifted by the additional symbols.
namespace folded {
using U=uint32_t;
template<U cut>struct Code{
    static_assert(cut>=1 && cut<=5);
    static constexpr U direct=(1u<<cut)-1,bias=direct-cut,symbols=23+bias;
    static U slot(U rank,U width){return width<cut?rank-1:width+bias;}
    static U bits(U slot){return slot<direct?0:slot-bias;}
    static U base(U slot){return slot<direct?slot+1:1u<<(slot-bias);}
};
#ifdef CMD_FOLD
constexpr U selected=CMD_FOLD;
#else
constexpr U selected=1;
#endif
}
