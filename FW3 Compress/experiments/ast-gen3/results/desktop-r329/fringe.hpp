namespace fringe {
template<bool flip> inline size_t fold(View x,B* dst,B* table,size_t& offset){
    constexpr unsigned limit=4;
    size_t count=x.size()/512;
    auto sidecar=table;
    auto out=dst;
    for(size_t j=0;j<count;++j){
        if(size_t(out-dst)+512>frame-count*9)return 0;
        auto p=x.data()+j*512;
        auto bits=_mm256_setzero_si256();
        for(size_t k=0;k<512;k+=64){
            auto a=words::fetch(p+k),b=words::fetch(p+k+32);
            bits=_mm256_or_si256(bits,_mm256_or_si256(a,b));
            words::write(out+k/2,flip?words::high(a,b):words::low(a,b));
        }
        if(_mm256_testz_si256(bits,_mm256_set1_epi16(short(flip?255:65280)))){
            *sidecar++=0;out+=256;continue;
        }
        unsigned z=0;
        for(unsigned k=0;k<512;k+=64){
            auto a=words::fetch(p+k),b=words::fetch(p+k+32);
            auto side=flip?words::low(a,b):words::high(a,b);
            U mask=~U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(side,_mm256_setzero_si256())));
            if(!mask)continue;

            if(std::popcount(mask)+z>limit){z=255;break;}
            do{
                unsigned pos=k/2+std::countr_zero(mask);
                sidecar[2*z+1]=B(pos);sidecar[2*z+2]=p[2*pos+!flip];
                ++z;mask&=mask-1;
            }while(mask);
        }
        *sidecar++=B(z);
        if(z==255){std::memcpy(out,p,512);out+=512;}
        else sidecar+=2*z,out+=256;
    }
    auto tail=x.size()%512;
    if(size_t(out-dst)+tail>frame-count*9)return 0;
    if(tail)std::memcpy(out,x.data()+count*512,tail);
    size_t n=size_t(out-dst)+tail;
    if(n+size_t(sidecar-table)>=x.size()*7/8)return 0;
    offset=count*9-size_t(sidecar-table);
    std::memmove(table+offset,table,size_t(sidecar-table));
    return n+size_t(sidecar-table);
}
template<bool flip> inline void unfold(Out y,size_t len,uint64_t expected){
    size_t count=y.size()/512,tail=y.size()%512;
    // Each 512-byte item has one count and at most four index/value pairs.
    // len >= n/2 bounds this entire scan, even with malformed counts.
    need(y.size()<=frame && len>=y.size()/2 && len<y.size());
    auto begin=y.data()+y.size()-len;
    auto aux=begin;
    size_t bulk=0;
    for(size_t j=0;j<count;j++){
        auto z=*aux++;
        if(z==255){++bulk;continue;}
        need(z<=4);aux+=2*z;
    }
    size_t pos=size_t(aux-begin);
    need(len==pos+tail+(bulk+count)*256);
    B table[frame/512*9];
    std::memcpy(table,begin,pos);
    // At every step data - p equals 256 times the remaining folded
    // items. A 512-byte expansion never overwrites a future source.
    auto data=aux;
    auto saved=table;
    XXH3_state_t state;
    XXH3_64bits_reset(&state);
    constexpr size_t stride=64;
    size_t last=0;
    for(size_t j=0;j<count;j++){
        auto p=y.data()+512*j;
        unsigned z=*saved++;
        if(z==255){
            std::memmove(p,data,512);data+=512;
        }else{
            for(size_t k=0;k<512;k+=64){
                auto q=data+k/2;
                auto a=_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i*)q));
                auto b=_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i*)(q+16)));
                words::write(p+k,flip?_mm256_slli_epi16(a,8):a);
                words::write(p+k+32,flip?_mm256_slli_epi16(b,8):b);
            }
            for(unsigned i=0;i<z;i++){
                need(saved[2*i+1] && (!i || saved[2*i]>saved[2*i-2]));
                p[saved[2*i]*2+!flip]=saved[2*i+1];
            }
            saved+=2*z;data+=256;
        }
        if(j+1-last==stride){
            XXH3_64bits_update(&state,y.data()+512*last,512*stride);
            last=j+1;
        }
    }
    need(saved==table+pos && data==y.data()+y.size()-tail);
    {
        XXH3_64bits_update(&state,y.data()+512*last,y.size()-512*last);
        need(XXH3_64bits_digest(&state)==expected);
    }
}
}
