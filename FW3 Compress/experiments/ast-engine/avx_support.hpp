#pragma once
#include <intrin.h>

// Only baseline MSVC x64 translation units may call this before dispatch.
namespace fw3::ast::engine::detail {
inline bool supportsSequenceISA() noexcept {
    int r[4];
    __cpuid(r,0);
    if(r[0]<7)return false;
    __cpuidex(r,1,0);
    constexpr int state=(1<<27)|(1<<28);
    if((r[2]&state)!=state || (_xgetbv(0)&6)!=6)return false;
    __cpuidex(r,7,0);
    constexpr int features=(1<<3)|(1<<5)|(1<<8); // BMI1, AVX2, BMI2
    return (r[1]&features)==features;
}
}
