// Included inside flat. Update complete 1 KiB XXH3 blocks on the fly.
// For a literal gap, hash directly from its input during copying. Across
// gap boundaries hash the already available original or restored bytes.
// Never consume the final block until the final overlapping stripe.
#if defined(RESEARCH_GAP_FIXED) && defined(RESEARCH_GAP_MOVE)
#error Select either the fixed or the comparative gap kernel
#endif
#if defined(RESEARCH_GAP_MOVE) || defined(RESEARCH_GAP_SWEEP)
static thread_local unsigned moveMode=0;
extern "C" __declspec(dllexport) void setGapMove(unsigned v){moveMode=v<=3?v:0;}
#endif
template<bool decode,bool stream,unsigned cutoff=16384>
struct GapCopy{
    Input raw;
    size_t next=0;
    alignas(64) xxh_u64 acc[XXH_ACC_NB]=XXH3_INIT_ACC;
    void flush(size_t end){
        for(;next<end;next+=1024){
            XXH3_accumulate(acc,raw.data()+next,XXH3_kSecret,16);
            XXH3_scrambleAcc(acc,XXH3_kSecret+128);
        }
    }
    void operator()(Byte* d,const Byte* p,size_t n){
        if(n<2048){std::memcpy(d,p,n);return;}
        const size_t begin=size_t((decode?d:p)-raw.data());
        const size_t start=(begin+1023)&~size_t(1023);
        const size_t stop=std::min(begin+n,raw.size()-1)&~size_t(1023);
        size_t copied=start-begin;
#if defined(__AVX2__) || defined(_M_AVX2)
        static_assert(cutoff>=2048);
        const bool nt=stream && n>=cutoff;
        const size_t shift=nt?(-reinterpret_cast<uintptr_t>(d+copied)&63u):0;
        copied+=shift;
#endif
        std::memcpy(d,p,copied);
        flush(start);
        for(;next<stop;next+=1024){
            const auto offset=next-begin;
            if(offset+5120<n){
#if defined(__AVX2__) || defined(_M_AVX2)
                for(size_t j=0;j<1024;j+=64)
                    _mm_prefetch(reinterpret_cast<const char*>(p+offset+4096+j),_MM_HINT_T0);
#endif
            }
            for(size_t j=0;j<16;++j){
                XXH3_accumulate_512(acc,p+offset+64*j,XXH3_kSecret+8*j);
            }
            XXH3_scrambleAcc(acc,XXH3_kSecret+128);
#if defined(__AVX2__) || defined(_M_AVX2)
            if(nt){
                if(n-copied>=1024){
                    for(size_t j=0;j<1024;j+=32)
                        _mm256_stream_si256(reinterpret_cast<__m256i*>(d+copied+j),
                            _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p+copied+j)));
                    copied+=1024;
                }
                continue;
            }
#endif
            std::memcpy(d+offset,p+offset,1024);
            copied+=1024;
        }
#if defined(__AVX2__) || defined(_M_AVX2)
        // Unlike the encoder, a reader can immediately reuse any part of
        // the destination as match history or input for the next hash block.
        if constexpr(stream && decode)if(nt)_mm_mfence();
#endif
        if(n>copied)std::memcpy(d+copied,p+copied,n-copied);
    }
    uint64_t finish(){
#if defined(__AVX2__) || defined(_M_AVX2)
        if constexpr(stream && !decode)_mm_sfence();
#endif
        size_t n=raw.size();
        if(n<=XXH3_MIDSIZE_MAX)return XXH3_64bits(raw.data(),n);
        flush((n-1)&~size_t(1023));
        XXH3_accumulate(acc,raw.data()+next,XXH3_kSecret,(n-next-1)/64);
        XXH3_accumulate_512(acc,raw.data()+n-64,XXH3_kSecret+128-XXH_SECRET_LASTACC_START);
        return XXH3_finalizeLong_64b(acc,XXH3_kSecret,n);
    }
};
template<bool stream,unsigned format=0,auto ballot=islands::landmarks<255>,unsigned cutoff=16384,unsigned batch=1>
static size_t gaps(Input src,Output payload,std::vector<uint32_t>& table,uint64_t& digest){
    GapCopy<false,stream,cutoff> copy{src};
    auto n=islands::encode<255,14,12,true,format,ballot,batch>(src,payload,table,copy);
    digest=copy.finish();
    return n;
}
template<unsigned format=0,unsigned cutoff=0>static void restoreGaps(Input src,Output dst){
    expect(src.size()>=13 && dst.size()<=limit);
    GapCopy<true,(cutoff!=0),cutoff?cutoff:16384> copy{dst};
    uint64_t digest;
    if constexpr(format==11 || format==12){
        islands::decode<format>(src.subspan(10),dst);
        digest=XXH3_64bits(dst.data(),dst.size());
    }else{
        islands::decode<format>(src.subspan(10),dst,copy);
        digest=copy.finish();
    }
    for(unsigned j=0;j<8;++j)expect(src[1+j]==Byte(digest>>(8*j)));
}
#ifdef RESEARCH_GAP_MOVE
static void moveRestore(Input src,Output dst){
    switch(moveMode){
    case 1:return restoreGaps<4,32768>(src,dst);
    case 2:return restoreGaps<4,8192>(src,dst);
    case 3:return restoreGaps<4,2048>(src,dst);
    default:return restoreGaps<4>(src,dst);
    }
}
#endif
