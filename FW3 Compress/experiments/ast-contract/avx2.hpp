#pragma once
#ifdef _MSC_VER
#include <intrin.h>
#endif

// Only included by x86-64 targets that build isolated AVX2 implementations.
namespace fw3::ast::cpu {
inline bool supportsAVX2() noexcept {
#ifdef _MSC_VER
    int r[4];
    __cpuid(r,0);
    if(r[0]<7)return false;
    __cpuidex(r,1,0);
    constexpr int required=(1<<27)|(1<<28);
    if((r[2]&required)!=required || (_xgetbv(0)&6)!=6)return false;
    __cpuidex(r,7,0);
    return (r[1]&(1<<5))!=0;
#else
    return __builtin_cpu_supports("avx2");
#endif
}
}
