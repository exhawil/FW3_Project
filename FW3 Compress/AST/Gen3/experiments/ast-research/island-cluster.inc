// Included inside flat. Index only groups containing several signals.
// A bit denotes the first byte of an eight-byte key. No extra marker,
// mode bit or threshold is needed by the reader.
static thread_local unsigned clusterMode=18;
extern "C" __declspec(dllexport) void setCluster(unsigned policy){
    clusterMode=policy==0 || policy==1 || policy==13?policy:18;
}
template<bool adjacent>
static inline unsigned cluster(const Byte* p){
#if defined(__AVX2__) || defined(_M_AVX2)
    auto read=[&](unsigned i){return _mm256_loadu_si256((const __m256i*)(p+i));};
    auto x=read(0);
    auto hits=_mm256_or_si256(_mm256_cmpeq_epi8(x,_mm256_setzero_si256()),_mm256_cmpeq_epi8(x,read(4)));
    if constexpr(adjacent)hits=_mm256_or_si256(hits,_mm256_cmpeq_epi8(x,read(1)));
    unsigned mask=unsigned(_mm256_movemask_epi8(hits));
#else
    unsigned mask=0;
    for(unsigned i=0;i<32;++i)mask|=unsigned(!p[i] || p[i]==p[i+4] || (adjacent && p[i]==p[i+1]))<<i;
#endif
    return std::popcount(mask)>=3?mask:0;
}
