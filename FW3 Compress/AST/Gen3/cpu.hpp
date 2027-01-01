#pragma once
#include <intrin.h>
namespace fw3::archive {
inline bool available(){
    static const bool supported=[]{
        int r[4]{};
        __cpuid(r,0);
        if(r[0]<7)return false;
        __cpuid(r,1);
        constexpr unsigned required=(1u<<0)|(1u<<9)|(1u<<12)|(1u<<13)|(1u<<19)|(1u<<20)|
                                    (1u<<22)|(1u<<23)|(1u<<27)|(1u<<28)|(1u<<29);
        if((r[2]&required)!=required || (_xgetbv(0)&6)!=6)return false;
        __cpuidex(r,7,0);
        if((r[1]&0x128)!=0x128)return false; // BMI1, AVX2, BMI2
        __cpuid(r,0x80000000);
        if(unsigned(r[0])<0x80000001u)return false;
        __cpuid(r,0x80000001);
        return (r[2]&33)==33;
    }();
    return supported;
}
}
