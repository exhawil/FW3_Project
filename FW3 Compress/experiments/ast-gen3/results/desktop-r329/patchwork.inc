namespace fringe {
inline size_t fold(View x,B* dst,B* table,bool flip,unsigned limit){
    size_t count=x.size()/512;
    auto out=dst;
    for(size_t j=0;j<count;++j){
        auto p=x.data()+j*512;
        auto bits=_mm256_setzero_si256();
        for(size_t k=0;k<512;k+=64){
            auto a=words::fetch(p+k),b=words::fetch(p+k+32);
            bits=_mm256_or_si256(bits,_mm256_or_si256(a,b));
            words::write(out+k/2,flip?words::high(a,b):words::low(a,b));
        }
        if(_mm256_testz_si256(bits,_mm256_set1_epi16(short(flip?255:65280)))){
            table[j]=0;out+=256;continue;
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
                out[256+2*z]=B(pos);out[257+2*z]=p[2*pos+!flip];
                ++z;mask&=mask-1;
            }while(mask);
        }
        table[j]=B(z);
        if(z==255){std::memcpy(out,p,512);out+=512;}
        else out+=256+2*z;
    }
    auto tail=x.size()%512;
    if(tail)std::memcpy(out,x.data()+count*512,tail);
    return size_t(out-dst)+tail;
}
inline void unfold(Out y,size_t len,bool flip){
    size_t count=y.size()/512,tail=y.size()%512;
    B table[frame/512];
    need(len>=count+tail && len<y.size());
    std::memcpy(table,y.data()+len-count,count);
    size_t left=len-count-tail;
    if(tail)std::memmove(y.data()+count*512,y.data()+left,tail);
    for(size_t j=count;j--;){
        auto p=y.data()+512*j;
        unsigned z=table[j];
        need(z==255 || z<=64);
        unsigned n=z==255?512:256+2*z;
        need(left>=n && left-n<=j*512);
        left-=n;
        auto q=y.data()+left;
        if(z==255){std::memmove(p,q,512);continue;}
        B saved[128];
        if(z)std::memcpy(saved,q+256,2*z);
        for(size_t k=512;k;k-=64){
            auto t=q+(k-64)/2;
            auto a=_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i*)t));
            auto b=_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i*)(t+16)));
            words::write(p+k-32,flip?_mm256_slli_epi16(b,8):b);
            words::write(p+k-64,flip?_mm256_slli_epi16(a,8):a);
        }
        for(unsigned i=0;i<z;i++){
            need(saved[2*i+1] && (!i || saved[2*i]>saved[2*i-2]));
            p[saved[2*i]*2+!flip]=saved[2*i+1];
        }
    }
    need(!left);
}
}
