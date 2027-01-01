// 534-compatible scan. Exactly two speculative slots per group.
static void forward98(Output data,size_t origin){
    Byte* p=data.data();
    size_t i=0;
    unsigned end=0;
    uint64_t edge=0;
    Masks next{};
    if(data.size()>=69)next=detect<true>(p);
    for(;i+69<=data.size();i+=64){
        auto [one,two]=next;
        if(i+133<=data.size())next=detect<true>(p+i+64);
        uint64_t todo=one|two;
        // A crossing is possible only at starts 59..63. The next
        // group needs the exact previous end only for starts 0..4.
        const uint64_t raw=todo;
        if(edge & (todo&31))[[unlikely]]todo&=~uint64_t(0)<<(end>64?end-64:0);
        edge=0-uint64_t(raw>>59!=0);
        end=0;
        auto slot=[&]<bool required>(){
            auto bit=todo&-todo;
            auto last=bit+(bit&two);
            // A pair at 63 wraps to zero. The zero count is then 64.
            unsigned arg=unsigned(std::countr_zero(last))+1;
            bool real=required || todo!=0;
            todo&=-(last<<5);
            end=real?arg+4:end;
            uint32_t value;
            auto q=p+i+arg;
            std::memcpy(&value,q,4);
            // An empty slot uses bytes 65..68, with a zero adjustment.
            uint32_t off=real?uint32_t(origin+i+arg+4):0;
            auto y=uint32_t(int32_t((value+off)<<7)>>7);
            if(value+(1u<<24)>=(2u<<24))y=value;
            std::memcpy(q,&y,4);
        };
        slot.template operator()<false>();
        slot.template operator()<false>();
        while(todo)slot.template operator()<true>();
    }
    i+=end>64?end-64:0;
    scan<false,2,0,false,false>(data.subspan(i),origin+i);
}
