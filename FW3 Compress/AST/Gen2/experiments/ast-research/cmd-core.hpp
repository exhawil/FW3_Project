#pragma once
#ifdef CMD_NATIVE
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <type_traits>
#include <immintrin.h>
extern "C" {
#include "compress/zstd_compress_internal.h"
}
#include "duo-wide.hpp"
namespace streamlab {
using U=uint32_t;
using W=uint64_t;
using B=uint8_t;
struct Cmd{U literal,match,distance;};
}
#else
#include "cmd-parts.hpp"
#endif
namespace streamlab {
struct History{
    U a=1,b=4,c=8;
    U rank(U d)const{return d==a?1:d==b?2:d==c?3:d+3;}
    U resolve(U r)const{return r>3?r-3:r==1?a:r==2?b:c;}
    void insert(U d){c=b;b=a;a=d;}
};
}
