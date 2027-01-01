namespace slab {
template<size_t step>
inline size_t fold(View x,B* dst,B* flags,bool flip){
    const size_t count=x.size()/step;
    std::memset(flags,0,(count+7)/8);
    B* out=dst;
    for(size_t j=0;j<count;++j){
        auto p=x.data()+j*step;
        auto bits=_mm256_setzero_si256();
        for(size_t k=0;k<step;k+=64){
            auto a=words::fetch(p+k),b=words::fetch(p+k+32);
            auto v=_mm256_or_si256(a,b);
            bits=_mm256_or_si256(bits,v);
            words::write(out+k/2,flip?words::high(a,b):words::low(a,b));
        }
        if(_mm256_testz_si256(bits,_mm256_set1_epi16(short(flip?255:65280)))){
            flags[j/8]|=B(1u<<(j%8));out+=step/2;
        }else{
            std::memcpy(out,p,step);out+=step;
        }
    }
    auto tail=x.size()-count*step;
    if(tail)std::memcpy(out,x.data()+count*step,tail);
    return size_t(out-dst)+tail;
}
template<size_t step>
inline void unfold(Out y,size_t len,View flags,bool flip){
    const size_t count=y.size()/step;
    size_t tail=y.size()%step;
    need(flags.size()==(count+7)/8 && len>=tail);
    if(count%8)need(!(flags.back()>>(count%8)));
    size_t left=len-tail;
    if(tail)std::memmove(y.data()+count*step,y.data()+left,tail);
    auto zero=_mm256_setzero_si256();
    for(size_t j=count;j--;){
        auto p=y.data()+j*step;
        if(flags[j/8]&(1u<<(j%8))){
            need(left>=step/2 && left<=(j+1)*step);
            left-=step/2;
            need(left<=j*step);
            for(size_t k=step;k;k-=64){
                auto v=words::fetch(y.data()+left+(k-64)/2);
                words::interleave(p+k-64,flip?zero:v,flip?v:zero);
            }
        }else{
            need(left>=step && left<=(j+1)*step);
            left-=step;
            std::memmove(p,y.data()+left,step);
        }
    }
    need(!left);
}
}
