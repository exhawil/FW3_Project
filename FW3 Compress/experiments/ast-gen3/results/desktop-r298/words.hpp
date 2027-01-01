// Private word transform. No assumption about text validity or byte order.
namespace words {
inline unsigned choose(View x){
    if(x.size()<262144)return 0;
    U even=0,odd=0;
    for(size_t i=0;i<16;++i){
        auto off=((x.size()-64)*i/15)&~size_t(1);
        for(size_t j:{0,32}){
            auto a=_mm256_loadu_si256((const __m256i*)(x.data()+off+j));
            auto m=U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,_mm256_setzero_si256())));
            even+=std::popcount(m&0x55555555u);odd+=std::popcount(m&0xaaaaaaaau);
        }
    }
    if(std::max(odd,even)<384 || std::min(odd,even)>128)return 0;
    return odd>=even?1:2;
}
inline __m256i fetch(const B* p){return _mm256_loadu_si256((const __m256i*)p);}
inline void write(B* p,__m256i v){_mm256_storeu_si256((__m256i*)p,v);}
inline __m256i join(__m256i a,__m256i b){return _mm256_permute4x64_epi64(_mm256_packus_epi16(a,b),0xd8);}
inline __m256i low(__m256i a,__m256i b){
    auto mask=_mm256_set1_epi16(255);
    return join(_mm256_and_si256(a,mask),_mm256_and_si256(b,mask));
}
inline __m256i high(__m256i a,__m256i b){return join(_mm256_srli_epi16(a,8),_mm256_srli_epi16(b,8));}
inline void interleave(B* p,__m256i l,__m256i h){
    auto a=_mm256_unpacklo_epi8(l,h),b=_mm256_unpackhi_epi8(l,h);
    write(p,_mm256_permute2x128_si256(a,b,0x20));write(p+32,_mm256_permute2x128_si256(a,b,0x31));
}
inline size_t split(View x,B* out,bool flip,U mode){
    size_t i=0,n=x.size()/2;
    auto extra=out+n;
    auto zero=_mm256_setzero_si256();
    if(mode==4){
        auto dst=out;
        for(;i+32<=n;i+=32){
            if(size_t(dst-out)+96>2*n)return 0;
            auto a=fetch(x.data()+2*i),b=fetch(x.data()+2*i+32);
            auto l=low(a,b),h=high(a,b);
            if(flip)std::swap(l,h);
            auto overflow=_mm256_cmpeq_epi8(h,zero);
            auto escape=_mm256_cmpeq_epi8(l,_mm256_set1_epi8(-1));
            if(_mm256_movemask_epi8(_mm256_andnot_si256(escape,overflow))==-1){
                write(dst,l);dst+=32;
            }else for(unsigned j=0;j<32;++j){
                auto p=x.data()+2*(i+j);B lo=p[flip],hi=p[!flip];
                if(hi || lo==255){*dst++=255;*dst++=lo;*dst++=hi;}
                else *dst++=lo;
            }
        }
        for(;i<n;++i){
            if(size_t(dst-out)+3>2*n)return 0;
            auto p=x.data()+2*i;B lo=p[flip],hi=p[!flip];
            if(hi || lo==255){*dst++=255;*dst++=lo;*dst++=hi;}
            else *dst++=lo;
        }
        return dst-out;
    }
    if(mode==1){
        for(;i+32<=n;i+=32){
            auto a=fetch(x.data()+2*i),b=fetch(x.data()+2*i+32);
            auto l=low(a,b),h=high(a,b);
            write(out+i,flip?h:l);write(extra+i,flip?l:h);
        }
        for(;i<n;++i){out[i]=x[2*i+flip];extra[i]=x[2*i+!flip];}
        return 2*n;
    }
    // One occupancy bit per 32 words. Only nonempty segments carry
    // a lane bitmap followed by nonzero values in source order.
    while(i+32<=n){
        if(size_t(extra-out)+4>2*n)return 0;
        auto start=extra;extra+=4;U active=0;
        for(unsigned k=0;k<32 && i+32<=n;++k,i+=32){
            auto a=fetch(x.data()+2*i),b=fetch(x.data()+2*i+32);
            auto l=low(a,b),h=high(a,b);
            if(flip)std::swap(l,h);
            write(out+i,l);
            U mask=~U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(h,zero)));
            if(!mask)continue;
            if(size_t(extra-out)+36>2*n)return 0;
            active|=1u<<k;put(extra,mask);extra+=4;
            B lanes[32];write(lanes,h);
            do{*extra++=lanes[std::countr_zero(mask)];mask&=mask-1;}while(mask);
        }
        put(start,active);
    }
    if(size_t(extra-out)+(n-i)>2*n)return 0;
    for(;i<n;++i){out[i]=x[2*i+flip];*extra++=x[2*i+!flip];}
    return extra-out;
}
inline void merge(View data,View aux,Out y,bool flip,U mode){
    const size_t n=y.size()/2;size_t i=0;
    auto zero=_mm256_setzero_si256();
    if(mode==4){
        while(i<n){
            if(i+32<=n && data.size()>=32){
                auto l=fetch(data.data());
                if(!_mm256_movemask_epi8(_mm256_cmpeq_epi8(l,_mm256_set1_epi8(-1)))){
                    interleave(y.data()+2*i,flip?zero:l,flip?l:zero);
                    i+=32;data=data.subspan(32);continue;
                }
            }
            need(!data.empty());
            bool esc=data[0]==255;need(!esc || data.size()>=3);
            y[2*i+flip]=data[esc];y[2*i+!flip]=esc?data[2]:0;
            ++i;data=data.subspan(esc?3:1);
        }
        need(data.empty() && aux.empty());return;
    }
    need(data.size()==n);
    if(mode==1){
        need(aux.size()==n);
        for(;i+32<=n;i+=32){
            auto l=fetch(data.data()+i),h=fetch(aux.data()+i);
            interleave(y.data()+2*i,flip?h:l,flip?l:h);
        }
        aux=aux.subspan(i);
    }
    while(i+32<=n){
        need(aux.size()>=4);
        auto active=load(aux.data());aux=aux.subspan(4);
        for(unsigned k=0;k<32 && i+32<=n;++k,i+=32,active>>=1){
            auto l=fetch(data.data()+i),h=zero;
            if(active&1){
                need(aux.size()>=4);U mask=load(aux.data());aux=aux.subspan(4);
                need(mask && aux.size()>=size_t(std::popcount(mask)));
                B lanes[32]={};
                auto p=aux.data();
                do{lanes[std::countr_zero(mask)]=*p++;mask&=mask-1;}while(mask);
                aux=aux.subspan(p-aux.data());h=fetch(lanes);
            }
            interleave(y.data()+2*i,flip?h:l,flip?l:h);
        }
        need(!active);
    }
    need(aux.size()==n-i);
    for(size_t j=0;i<n;++i,++j){y[2*i+flip]=data[i];y[2*i+!flip]=aux[j];}
}
}
