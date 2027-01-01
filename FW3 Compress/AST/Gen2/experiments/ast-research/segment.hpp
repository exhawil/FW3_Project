// In-memory 128 KiB split decisions. The only effect of a wrong guess
// is a different entropy block boundary. Each 32-byte load, including
// its predecessor, stays inside one slice.
#include <immintrin.h>
#include <bit>
namespace segment {
static thread_local unsigned variant=0;
extern "C" void researchSplit(unsigned mode){variant=mode;}
using Vec=__m128i;
static unsigned count(__m256i mask){
    return std::popcount(unsigned(_mm256_movemask_epi8(mask)));
}
template<bool extra>
static inline Vec sample(const BYTE* p,size_t stride){
    unsigned high=0,zero=0,low=0,dup=0,space=0,digit=0,common=0,ascii=0;
    const auto z=_mm256_setzero_si256();
    // Four unaligned probes avoid repeatedly looking at aligned record headers.
    for(unsigned i=0;i<4;++i){
        auto ptr=p+stride*(2*i+1)/8+i*37;
        auto x=_mm256_loadu_si256((const __m256i*)ptr);
        auto prev=_mm256_loadu_si256((const __m256i*)(ptr-1));
        high+=count(x);
        zero+=count(_mm256_cmpeq_epi8(x,z));
        low+=count(_mm256_cmpeq_epi8(_mm256_min_epu8(x,_mm256_set1_epi8(31)),x));
        dup+=count(_mm256_cmpeq_epi8(x,prev));
        if constexpr(extra){
            space+=count(_mm256_cmpeq_epi8(x,_mm256_set1_epi8(32)));
            auto digits=_mm256_sub_epi8(x,_mm256_set1_epi8(48));
            digit+=count(_mm256_cmpeq_epi8(_mm256_min_epu8(digits,_mm256_set1_epi8(9)),digits));
            common+=count(_mm256_cmpeq_epi8(_mm256_and_si256(x,_mm256_set1_epi8(15)),z));
            ascii+=count(_mm256_slli_epi16(x,1));
        }
    }
    return _mm_set_epi32(0,0,space+(digit<<8)+(common<<16)+(ascii<<24),
                         high+(zero<<8)+(low<<16)+(dup<<24));
}
static inline unsigned diff(Vec a,Vec b){
    return unsigned(_mm_cvtsi128_si32(_mm_sad_epu8(a,b)));
}
template<unsigned stride,bool extra,bool persist>
static size_t locate(const BYTE* p,unsigned threshold){
    constexpr size_t end=128u<<10;
    Vec a=sample<extra>(p,stride);
    for(size_t pos=stride;pos<end;pos+=stride){
        Vec b=sample<extra>(p+pos,stride);
        if(diff(a,b)>=threshold){
            if constexpr(persist){
                if(pos+stride==end)return end;
                Vec c=sample<extra>(p+pos+stride,stride);
                if(diff(a,c)>=threshold*3/4)return pos;
                a=c;pos+=stride;continue;
            }
            return pos;
        }
        // Compare with an exponentially weighted history of recent slices.
        a=_mm_avg_epu8(a,b);
    }
    return end;
}
// Reject homogeneous ends in two probes. When they disagree, walk
// toward the transition. Never allow a boundary inside the first 8 KiB.
template<bool extra,bool tight,unsigned depth>
static size_t bisect(const BYTE* p,unsigned threshold){
    constexpr size_t end=128u<<10;
    constexpr size_t span=tight?2048:8192;
    Vec a=sample<extra>(p,span),b=sample<extra>(p+end-span,span);
    if(diff(a,b)<threshold)return end;
    size_t lo=0,hi=end;
    for(unsigned j=0;j<depth;++j){
        const size_t mid=(lo+hi)/2;
        Vec c=sample<extra>(p+mid-span/2,span);
        unsigned left=diff(a,c),right=diff(b,c);
        if(left+threshold/4>=right && right+threshold/4>=left)return mid;
        if(left>right){hi=mid;b=_mm_avg_epu8(b,c);}
        else{lo=mid;a=_mm_avg_epu8(a,c);}
    }
    return (lo+hi)/2;
}
// Demand two samples on each side of a change. Score the strongest
// boundary over the whole window, with a penalty for very short blocks.
template<unsigned stride,bool extra>
static size_t peak(const BYTE* p,unsigned threshold){
    constexpr size_t end=128u<<10;
    Vec a=sample<extra>(p,stride),b=sample<extra>(p+stride,stride);
    Vec c=sample<extra>(p+2*stride,stride);
    size_t best=end;
    for(size_t pos=2*stride;pos<=end-2*stride;pos+=stride){
        Vec d=sample<extra>(p+pos+stride,stride);
        unsigned gap=diff(_mm_avg_epu8(a,b),_mm_avg_epu8(c,d));
        unsigned penalty=(diff(a,b)+diff(c,d))/4+(pos<32768?12:0);
        if(gap>threshold+penalty){threshold=gap-penalty;best=pos;}
        a=b;b=c;c=d;
    }
    return best;
}
}
extern "C" size_t researchStockSplit(const void*,size_t,int,void*,size_t);
extern "C" size_t ZSTD_splitBlock(const void* data,size_t size,int level,void* space,size_t bytes){
    using namespace segment;
    auto p=static_cast<const BYTE*>(data);
    if(size==(128u<<10) && level==0){
        switch(variant>=347?345:variant){
            case 327:return locate<8192,false,false>(p,48);
            case 328:return locate<8192,false,false>(p,72);
            case 329:return locate<8192,false,false>(p,96);
            case 330:return locate<8192,true,false>(p,72);
            case 331:return locate<8192,true,false>(p,104);
            case 332:return locate<8192,true,false>(p,136);
            case 333:return locate<8192,false,true>(p,48);
            case 334:return locate<8192,true,true>(p,72);
            case 335:return locate<4096,false,true>(p,56);
            case 336:return locate<16384,false,false>(p,56);
            case 337:return bisect<false,false,3>(p,48);
            case 338:return bisect<false,false,3>(p,72);
            case 339:return bisect<false,true,3>(p,48);
            case 340:return bisect<false,true,3>(p,72);
            case 341:return bisect<true,false,3>(p,72);
            case 342:return bisect<true,true,3>(p,72);
            case 343:return peak<16384,false>(p,36);
            case 344:return peak<16384,true>(p,56);
            case 345:return peak<8192,false>(p,36);
            case 346:return peak<8192,true>(p,56);
        }
    }
    return researchStockSplit(data,size,level,space,bytes);
}
