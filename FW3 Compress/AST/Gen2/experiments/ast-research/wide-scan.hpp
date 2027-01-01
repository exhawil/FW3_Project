#pragma once
// Included in namespace wide after the alphabet declarations. The
// overlap table uses a bit per candidate pair plus an incoming skip.
namespace scan {
struct alignas(16) Rule {
    B perm[16]{};
    U count=0,carry=0;
};
inline constexpr auto rules=[](){
    std::array<Rule,512> a{};
    for(U k=0;k<a.size();++k){
        auto& r=a[k];
        U skip=k>>8;
        for(U j=0;j<8;++j){
            if(skip){skip=0;continue;}
            r.perm[2*r.count]=B(j*2);
            r.perm[2*r.count+1]=B(j*2+1);
            ++r.count;
            skip=(k>>j)&1;
        }
        r.carry=skip<<8;
    }
    return a;
}();
static inline U load(const B* v){uint16_t k;std::memcpy(&k,v,2);return k;}
template<U algorithm>
static U group(const B* v,U n,const B* book,uint16_t* dst,U* hist){
    U i=0,t=0,carry=0;
    for(;i+8<n;i+=8){
        auto s=v+i;
        __m128i ids;
        if constexpr(algorithm==1){
            ids=_mm_setr_epi8(book[load(s)],book[load(s+1)],book[load(s+2)],book[load(s+3)],
                               book[load(s+4)],book[load(s+5)],book[load(s+6)],book[load(s+7)],
                               0,0,0,0,0,0,0,0);
        }else{
            // Gather the byte from a naturally aligned enclosing dword.
            auto even=_mm_loadl_epi64((const __m128i*)s);
            auto odd=_mm_loadl_epi64((const __m128i*)(s+1));
            auto k=_mm256_cvtepu16_epi32(_mm_unpacklo_epi16(even,odd));
            auto d=_mm256_i32gather_epi32((const int*)book,_mm256_srli_epi32(k,2),4);
            auto x=_mm256_srlv_epi32(d,_mm256_and_si256(_mm256_slli_epi32(k,3),_mm256_set1_epi32(24)));
            x=_mm256_and_si256(x,_mm256_set1_epi32(255));
            auto y=_mm_packus_epi32(_mm256_castsi256_si128(x),_mm256_extracti128_si256(x,1));
            ids=_mm_packus_epi16(y,_mm_setzero_si128());
        }
        auto nonzero=_mm_cmpgt_epi8(ids,_mm_setzero_si128());
        auto mask=U(_mm_movemask_epi8(nonzero));
        const auto& r=rules[mask+carry];
        auto lo=_mm_blendv_epi8(_mm_loadl_epi64((const __m128i*)s),_mm_add_epi8(ids,nonzero),nonzero);
        auto words=_mm_unpacklo_epi8(lo,_mm_sub_epi8(_mm_setzero_si128(),nonzero));
        auto commit=_mm_shuffle_epi8(words,_mm_load_si128((const __m128i*)r.perm));
        _mm_storeu_si128((__m128i*)(dst+t),commit);
        t+=r.count;carry=r.carry;
    }
    for(i+=carry>>8;i<n;){
        U a=i+1<n?book[load(v+i)]:0;
        dst[t++]=uint16_t(a?255+a:v[i]);i+=1+!!a;
    }
    U j=0;
    for(;j+4<=t;j+=4){
        ++hist[dst[j]];++hist[dst[j+1]];++hist[dst[j+2]];++hist[dst[j+3]];
    }
    for(;j<t;++j)++hist[dst[j]];
    return t;
}
// Split on safe edges. No allowed pair straddles a cut. Empty slices
// and long runs of overlapping edges are handled by the scalar tail.
template<U lanes,bool separate>
static U stripe(const B* v,U n,const B* book,uint16_t* dst,U* hist){
    U end[lanes],pos[lanes],base[lanes],out[lanes],low=n;
    alignas(64) U bins[lanes][alpha]{};
    for(U j=0;j<lanes;++j){
        U k=(j+1)*n/lanes;
        U b=j?end[j-1]:0;
        if(j+1<lanes)while(k>b && book[load(v+k-1)])--k;
        end[j]=k;pos[j]=out[j]=base[j]=b;
        low=std::min(low,k-b);
    }
    for(U left=low;left>=2;){
        U key[lanes],word[lanes];
        for(U j=0;j<lanes;++j){
            word[j]=load(v+pos[j]);key[j]=book[word[j]];
        }
        U next=n;
        for(U j=0;j<lanes;++j){
            U pair=key[j];
            U sym=pair?255+pair:word[j]&255;
            pos[j]+=1+(pair!=0);
            dst[out[j]++]=uint16_t(sym);
            ++(separate?bins[j]:hist)[sym];
            next=std::min(next,end[j]-pos[j]);
        }
        left=next;
    }
    U t=0;
    for(U j=0;j<lanes;++j){
        if constexpr(separate)for(U k=0;k<alpha;++k)hist[k]+=bins[j][k];
        U i=pos[j],q=out[j];
        for(;i<end[j];){
            U a=i+1<end[j]?book[load(v+i)]:0;
            U sym=a?255+a:v[i];i+=1+!!a;
            ++hist[sym];dst[q++]=uint16_t(sym);
        }
        if(base[j]!=t)std::memmove(dst+t,dst+base[j],2*(q-base[j]));
        t+=q-base[j];
    }
    return t;
}
}
