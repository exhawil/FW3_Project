// A span is delimited by group indices and uncompressed byte offsets.
// An intervening forced coded group separates any two spans.
struct Range {uint16_t first,last;U from,to;};
template<U variant>
static inline U priceGroup(const U* score,const uint16_t* p){
    if constexpr(variant==1){
        U a=0,b=0,c=0,d=0;
        for(U k=0;k<64;k+=4){
            a+=score[p[k]];b+=score[p[k+1]];c+=score[p[k+2]];d+=score[p[k+3]];
        }
        return a+b+c+d;
    }
#ifdef __AVX2__
    if constexpr(variant==2){
        auto load=[&](U k){
            auto ids=_mm256_cvtepu16_epi32(_mm_loadu_si128((const __m128i*)(p+k)));
            return _mm256_i32gather_epi32(reinterpret_cast<const int*>(score),ids,4);
        };
        auto a=_mm256_add_epi32(load(0),load(8)),b=_mm256_add_epi32(load(16),load(24));
        auto c=_mm256_add_epi32(load(32),load(40)),d=_mm256_add_epi32(load(48),load(56));
        auto x=_mm256_add_epi32(_mm256_add_epi32(a,b),_mm256_add_epi32(c,d));
        auto y=_mm_add_epi32(_mm256_castsi256_si128(x),_mm256_extracti128_si256(x,1));
        y=_mm_add_epi32(y,_mm_srli_si128(y,8));
        return U(_mm_cvtsi128_si32(_mm_add_epi32(y,_mm_srli_si128(y,4))));
    }
#endif
    U sum=0;
    for(U k=0;k<64;++k)sum+=score[p[k]];
    return sum;
}
// Work in quarter bits. When D<0 both optimal successors come from raw,
// when D>192 both come from coded. A tie leaves both choices available.
// End on a coded tie. Only the committed raw ranges need to be stored.
template<U variant>
static U forwardRanges(const U* score,const uint16_t* sym,U groups,Range* spans,U& raw,U& bits){
    U first=0,from=0,startBits=0,pos=0,all=0,runs=0,last=0;
    int d=192;
    U batch[4];
    for(U g=0;g<groups;++g){
        U cost;
        if constexpr(variant>=3){
            if(!(g&3)){
                if(groups-g>=4){
                    for(U j=0;j<4;++j)batch[j]=priceGroup<variant%3>(score,sym+64*(g+j));
                }else for(U j=0;j<groups-g;++j)batch[j]=priceGroup<variant%3>(score,sym+64*(g+j));
            }
            cost=batch[g&3];
        }else cost=priceGroup<variant>(score,sym+64*g);
        U len=cost>>16,b=cost&65535;
        all+=b;pos+=len;
        d+=int(len*31)-int(b*4);
        if(d<0){
            if(!runs || last!=first){
                spans[runs].first=uint16_t(first);spans[runs].from=from;++runs;
            }
            last=g+1;
            spans[runs-1].last=uint16_t(last);spans[runs-1].to=pos;
            raw+=pos-from;bits+=all-startBits;
            d=0;
        }else if(d>192)d=192;
        else continue;
        first=g+1;from=pos;startBits=all;
    }
    return runs;
}
