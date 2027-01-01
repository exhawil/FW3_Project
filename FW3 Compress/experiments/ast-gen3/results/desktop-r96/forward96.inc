// One bit per start. Move a two-byte opcode's bit to its final
// byte before deriving both the argument and the next legal start.
static void forward96(Output data,size_t origin){
    Byte* p=data.data();
    size_t i=0;
    unsigned skip=0;
    Masks next{};
    if(data.size()>=69)next=detect<true>(p);
    for(;i+69<=data.size();i+=64){
        auto [one,two]=next;
        if(i+133<=data.size())next=detect<true>(p+i+64);
        uint64_t todo=(one|two)&(~uint64_t(0)<<skip);
        unsigned end=0;
        while(todo){
            auto bit=todo&-todo;
            auto last=bit+(bit&two);
            // A pair at 63 wraps to zero, whose zero count is 64.
            unsigned arg=unsigned(std::countr_zero(last))+1;
            todo&=-(last<<5);
            end=arg+4;
            shift<false,0,false>(p+i+arg,origin+i+arg);
        }
        skip=end>64?end-64:0;
    }
    i+=skip;
    scan<false,2,0,false,false>(data.subspan(i),origin+i);
}
