template<bool flip> inline void unfold(Out y,size_t len,uint64_t expected,U option){
    size_t count=y.size()/512,tail=y.size()%512;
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
    auto data=aux;
    auto saved=table;
    XXH3_state_t state;
    if(option>1)XXH3_64bits_reset(&state);
    size_t stride=option==2?16:option==3?64:option==4?256:512;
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
        if(option>1 && j+1-last==stride){
            XXH3_64bits_update(&state,y.data()+512*last,512*stride);
            last=j+1;
        }
    }
    need(saved==table+pos && data==y.data()+y.size()-tail);
    if(option>1){
        XXH3_64bits_update(&state,y.data()+512*last,y.size()-512*last);
        need(XXH3_64bits_digest(&state)==expected);
    }else need(hash(y)==expected);
}
