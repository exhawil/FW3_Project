// Enter inside targets::operand, with an active 16 KiB tile.
template<unsigned method>
static void lanes96(Output data,size_t origin){
    Byte* p=data.data();
    size_t i=0;
    uint64_t valid=~uint64_t(0);
    unsigned skip=0;
    auto load=[](const Byte* a){return detect<!(method&8),false>(a);};
    Masks next{};
    if(data.size()>=69)next=load(p);
    constexpr unsigned route=method%8;
    for(;i+69<=data.size();i+=64){
        auto [one,two]=next;
        if(i+133<=data.size())next=load(p+i+64);
        uint64_t todo=(one|two)&valid;
        unsigned end=0;
        while(todo){
            auto bit=todo&-todo;
            unsigned arg;
            if constexpr(route==1 || route==2){
                auto last=bit+(bit&two);
                // A 2-byte opcode at byte 63 produces zero. Its last byte is at 64.
                arg=unsigned(std::countr_zero(last))+1;
                if constexpr(route==1)todo&=-(last<<5);
                else todo&=(~uint64_t(31)<<(arg-1 & 63)) & (uint64_t(0)-uint64_t(last!=0));
            }else if constexpr(route==3 || route==4){
                unsigned pos=unsigned(std::countr_zero(todo));
                arg=pos+1+unsigned((two>>pos)&1);
                auto first=bit<<5;
                todo&=-(first+((bit&two)<<5));
            }else if constexpr(route==5){
                arg=unsigned(std::countr_zero(todo))+1+unsigned((two&bit)!=0);
                todo&=-((bit+(bit&two))<<5);
            }else if constexpr(route==6){
                auto last=bit+(bit&two);
                arg=unsigned(std::countr_zero(last))+1;
                todo&=todo-1;
                todo&=-(last<<5);
            }else{
                unsigned pos=unsigned(std::countr_zero(todo));
                unsigned extra=unsigned((two>>pos)&1);
                arg=pos+1+extra;
                todo&=(~uint64_t(31)<<pos)<<extra;
            }
            end=arg+4;
            if constexpr(route==4 || route==7){
                uint32_t value;
                std::memcpy(&value,p+i+arg,4);
                if(value+(1u<<24)<(2u<<24)){
                    auto sum=value+uint32_t(origin+i+end);
                    value=uint32_t(int32_t(sum<<7)>>7);
                    std::memcpy(p+i+arg,&value,4);
                }
            }else shift<false,0,false>(p+i+arg,origin+i+arg);
        }
        skip=end>64?end-64:0;
        valid=~uint64_t(0)<<skip;
    }
    i+=skip;
    scan<false,2,0,false,false>(data.subspan(i),origin+i);
}
