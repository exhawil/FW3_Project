template<unsigned mode>
static void slots97(Output data,size_t origin){
    Byte* p=data.data();
    size_t i=0;
    unsigned skip=0;
    Masks next{};
    constexpr unsigned count=1+mode%4;
    constexpr bool scratch=mode&4;
    constexpr bool sentinel=mode&8;
    alignas(64) Byte dummy[64]{};
    if(data.size()>=69)next=detect<true>(p);
    for(;i+69<=data.size();i+=64){
        auto [one,two]=next;
        if(i+133<=data.size())next=detect<true>(p+i+64);
        uint64_t todo=(one|two)&(~uint64_t(0)<<skip);
        unsigned end=0;
        auto slot=[&]<bool required>(unsigned index){
            auto bit=todo&-todo;
            auto last=bit+(bit&two);
            unsigned arg=unsigned(std::countr_zero(last))+1;
            bool real=required || todo!=0;
            todo&=-(last<<5);
            end=real?arg+4:end;
            uint32_t value;
            auto q=p+i+arg;
            if constexpr(!required && scratch)q=real?q:dummy+index*4;
            std::memcpy(&value,q,4);
            uint32_t off=uint32_t(origin+i+arg+4);
            if constexpr(!required && !scratch && !sentinel)off=real?off:0;
            auto y=uint32_t(int32_t((value+off)<<7)>>7);
            if(value+(1u<<24)>=(2u<<24) || (sentinel && !real))y=value;
            std::memcpy(q,&y,4);
        };
        #pragma unroll
        for(unsigned k=0;k<count;++k)slot.template operator()<false>(k);
        while(todo)slot.template operator()<true>(0);
        skip=end>64?end-64:0;
    }
    i+=skip;
    scan<false,2,0,false,false>(data.subspan(i),origin+i);
}
