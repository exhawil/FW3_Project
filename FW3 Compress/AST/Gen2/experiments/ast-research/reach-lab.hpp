#pragma once
// Inside slots. Diagnostics observe the completed match stream only.
namespace reach {
// One-way expansion on an entropy-block boundary. Keep a fixed tag
// across levels. Both children inherit the old position. A false
// child cannot match because the first 16 bucket bits and the low
// 32 source bits still identify the full six-byte input.
static thread_local unsigned level;
static inline unsigned target(unsigned id,size_t processed){
    constexpr size_t unit=1u<<17;
    if(id>=812){
        auto v=id-812;
        return 16+unsigned(processed>=(1u+v/4)*unit)
                 +unsigned(processed>=(22u+2u*(v%4))*unit);
    }
    unsigned k=id-800;
    if(k<=3)return 16+unsigned(processed>=(2u<<k)*unit);
    if(k<=7)return 17+unsigned(processed>=(8u+4u*(k-4))*unit);
    return 16+unsigned(processed>=(k&1?8u:4u)*unit)
             +unsigned(processed>=(k<10?16u:20u)*unit);
}
static inline void start(std::vector<U32>& v,unsigned id){
    level=target(id,0);
    size_t n=size_t(1)<<level;
    if(v.size()<n)v.resize(n);
    std::fill_n(v.data(),n,0u);
}
static inline void expand(std::vector<U32>& v){
    auto n=size_t(1)<<level;
    if(v.size()<2*n)v.resize(2*n);
    auto p=v.data();
#if defined(__AVX2__) || defined(_M_AVX2)
    for(size_t j=n;j;j-=8){
        auto a=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(p+j-8));
        auto lo=_mm256_permutevar8x32_epi32(a,_mm256_setr_epi32(0,0,1,1,2,2,3,3));
        auto hi=_mm256_permutevar8x32_epi32(a,_mm256_setr_epi32(4,4,5,5,6,6,7,7));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(p+2*j-8),hi);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(p+2*j-16),lo);
    }
#else
    for(size_t j=n;j;--j){U32 x=p[j-1];p[2*j-1]=x;p[2*j-2]=x;}
#endif
    ++level;
}
#if !defined(WALK_FIXED) || WALK_FIXED==799
struct Row{
    U64 len,literals,commands,repeat,count[6],sample[6],longCopy[6];
};
struct Audit{
    Row rows[64]{};
    unsigned used=0;
    void record(size_t len,size_t literals,const SeqDef* it,const SeqDef* end){
        if(used>=64){used=65;return;}
        auto& row=rows[used++];
        row={};
        row.len=len;row.literals=literals;row.commands=U64(end-it);
        unsigned i=0;
        for(;it!=end;++it,++i){
            auto c=it->offBase;
            if(c<=3){++row.repeat;continue;}
            U32 d=c-3;
            auto j=(d>4096)+(d>32768)+(d>131072)+(d>262144)+(d>524288);
            ++row.count[j];
            row.sample[j]+=(i%32)==0;
            row.longCopy[j]+=(it->mlBase>=12-MINMATCH);
        }
    }
};
static thread_local Audit stats;
extern "C" __declspec(dllexport) size_t readReach(void* out,size_t n){
    if(n!=sizeof(stats.rows))return 0;
    ZSTD_memcpy(out,stats.rows,n);
    return stats.used;
}
#endif
}
