// Inside namespace targets. Experimental scanners keep 466's eligibility,
// position, tile boundary and left-to-right order even on ambiguous bytes.
namespace operand {
#if defined(__AVX2__) || defined(_M_AVX2)
struct Masks{ uint64_t one,two; };
template<bool shuffle=false,bool byEnd=false>
static inline Masks detect(const Byte* p){
    auto half=[](const Byte* q){
        auto x=_mm256_loadu_si256((const __m256i*)q);
        auto y=_mm256_loadu_si256((const __m256i*)(q+1));
        auto mask=[](__m256i v,int c){return _mm256_and_si256(v,_mm256_set1_epi8(char(c)));};
        auto eq=[](__m256i v,int c){return _mm256_cmpeq_epi8(v,_mm256_set1_epi8(char(c)));};
        auto valid=eq(mask(y,199),5);
        __m256i rip;
        if constexpr(shuffle){
            // Compare to the only possible opcode at each low nibble.
            auto lookup=_mm256_setr_epi8(0,0,0,0,0,0,0,0,0,-119,0,-117,0,-115,0,-1,
                                         0,0,0,0,0,0,0,0,0,-119,0,-117,0,-115,0,-1);
            auto key=mask(x,15);
            // Only negative matching bytes contribute a sign bit.
            auto table=_mm256_shuffle_epi8(lookup,key);
            rip=_mm256_and_si256(x,_mm256_cmpeq_epi8(x,table));
        }else rip=_mm256_or_si256(eq(mask(x,253),137),_mm256_or_si256(eq(x,141),eq(x,255)));
        return Masks{unsigned(_mm256_movemask_epi8(eq(mask(byEnd?y:x,254),232))),
                     unsigned(_mm256_movemask_epi8(_mm256_and_si256(rip,valid)))};
    };
    auto a=half(p),b=half(p+32);
    return {a.one|(b.one<<32),a.two|(b.two<<32)};
}
// No shift by 64. Every consumed candidate invalidates itself and
// the next four or five start positions, including across a word.
// End on the last safe 69-byte window. Only one final short opcode
// can still fit beyond its 64-bit mask. The main loop leaves at most 68 bytes.
static void tail99(Output data,size_t origin,size_t i){
    size_t n=data.size();
    if(n<69){scan<false,2,0,false,false>(data,origin);return;}
    const size_t b=n-69;
    auto p=data.data()+b;
    if(i-b<64){
        auto [one,two]=detect<true>(p);
        auto todo=(one|two)&(~uint64_t(0)<<(i-b));
        while(todo){
            auto bit=todo&-todo;
            auto last=bit+(bit&two);
            unsigned arg=unsigned(std::countr_zero(last))+1;
            todo&=-(last<<5);
            i=b+arg+4;
            shift<false,0,false>(p+arg,origin+b+arg);
        }
    }
    if(i<=b+64 && (p[64]&254)==232)shift<false,0,false>(p+65,origin+b+65);
}

// 534-compatible scan. Exactly two speculative slots per group.
static void forward99(Output data,size_t origin){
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
        if(edge & todo)[[unlikely]]todo&=~uint64_t(0)<<(end>64?end-64:0);
        // A raw start at position k can exclude at most k+6-64
        // leading starts next time. Count at most five leading zeros.
        edge=31u>>std::countl_zero(raw|(uint64_t(1)<<58));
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
    tail99(data,origin,i);
}

template<bool inverse,unsigned policy>
static void run(Output data,size_t origin){
    size_t i=0;
    Byte* p=data.data();
    constexpr bool aligned=policy==493 || policy==494;
    constexpr bool unroll=policy>=495 && policy<=500;
    constexpr unsigned width=unroll?1+(policy-495)%3:0;
    constexpr bool limited=policy>=501 && policy<=504;
    constexpr unsigned budget=limited?2+(policy-501):0;
    unsigned skip=0;
    while(i+70<=data.size()){
        auto [one,two]=detect<policy==492 || policy==494 || (policy>=498 && policy<=500)>(p+i);
        uint64_t hits=(one|two)&(~uint64_t(0)<<skip);
        unsigned end=0;
        auto patch=[&](){
            auto k=unsigned(std::countr_zero(hits));
            auto pair=unsigned((two>>k)&1);
            auto arg=k+1+pair;
            shift<inverse,0,false>(p+i+arg,origin+i+arg);
            hits&=(~uint64_t(31)<<k)<<pair;
            end=arg+4;
        };
        if constexpr(unroll || limited){
            // Zero tzcnt returns 64. For an exhausted word select an
            // unchanged store wholly within the readable suffix.
            constexpr unsigned steps=unroll?width:budget;
            for(unsigned j=0;j<steps;++j){
                unsigned k=unsigned(std::countr_zero(hits));
                unsigned pair=unsigned((two>>(k&63))&1);
                unsigned arg=k+1+pair;
                uint32_t x;
                std::memcpy(&x,p+i+arg,4);
                uint32_t off=uint32_t(origin+i+arg+4);
                uint32_t y=inverse?x-off:x+off;
                y=uint32_t(int32_t(y<<7)>>7);
                if((x+(1u<<24)>=(2u<<24)) | (hits==0))y=x;
                std::memcpy(p+i+arg,&y,4);
                end=hits?arg+4:end;
                hits&=(~uint64_t(31)<<(k&63))<<pair;
            }
        }
        if constexpr(!limited)while(hits)patch();
        if constexpr(aligned){
            i+=64;
            skip=end>64?end-64:0;
        }else if constexpr(limited)i+=hits?end:std::max(64u,end);
        else i+=std::max(64u,end);
    }
    i+=skip;
    scan<inverse,2,0,false,false>(data.subspan(i),origin+i);
}
// Work in the last opcode byte's coordinates. One and pair ends
// cannot coincide, because E8/E9 never match the ModRM condition.
template<bool inverse,unsigned policy>
static void ends(Output data,size_t origin){
    constexpr bool greedy=policy<=508;
    constexpr bool staged=policy==507 || policy==508 || policy==511 || policy==512;
    constexpr bool delayed=policy>=513;
    constexpr bool shuf=policy%2==0;
    constexpr unsigned span=63;
    auto p=data.data();
    unsigned skip=0;
    size_t i=0;
    constexpr size_t capacity=16384/5+1;
    uint16_t sites[delayed?capacity:1];
    size_t count=0;
    Masks next{};
    if constexpr(staged)if(data.size()>=68)next=detect<shuf>(p);
    for(;i+68<=data.size();i+=span){
        auto [one,two]=staged?next:detect<shuf>(p+i);
        if constexpr(staged)if(i+68+span<=data.size())next=detect<shuf>(p+i+span);
        const uint64_t valid=(~uint64_t(0)<<skip)&(~uint64_t(0)>>1);
        const uint64_t pairs=(two&valid)<<1;
        uint64_t hits=(one&valid)|pairs;
        auto spread=[pairs](uint64_t v){
            auto four=(v<<1)|(v<<2);
            return four|(four<<2)|((v<<5)&pairs);
        };
        unsigned end=0;
        auto emit=[&](unsigned k){
            if constexpr(delayed)sites[count++]=uint16_t(i+k+1);
            else shift<inverse,0,false>(p+i+k+1,origin+i+k+1);
            end=k+5;
        };
        if constexpr(!greedy && policy!=513 && policy!=514){
            // Remove immediately blocked candidates in parallel. Chains
            // could block a legal third start, so keep the ordered fallback.
            auto blocked=spread(hits)&hits;
            if(!(spread(blocked)&hits)){
                hits^=blocked;
                while(hits){
                    emit(unsigned(std::countr_zero(hits)));
                    hits&=hits-1;
                }
            }
        }
        while(hits){
            const unsigned k=unsigned(std::countr_zero(hits));
            emit(k);
            auto boundary=(hits&-hits)<<5;
            hits&=(-boundary)&~(boundary&pairs);
        }
        skip=end>span?end-span:0;
    }
    if constexpr(delayed){
        for(size_t j=0;j<count;++j)
            shift<inverse,0,false>(p+sites[j],origin+sites[j]);
    }
    i+=skip;
    scan<inverse,2,0,false,false>(data.subspan(i),origin+i);
}
// Compute multiple windows before the first store. As in the previous
// staged scanner, masked prefixes account for overlapping operands.
template<bool inverse,unsigned policy>
static void batch(Output data,size_t origin){
    constexpr unsigned sizes[]={2,3,4,6,8,16,32,64,128,256,2,4,8,16,32,64};
    constexpr unsigned B=sizes[policy-517];
    constexpr bool dense=policy>=527;
    constexpr unsigned span=dense?64:63;
    auto p=data.data();
    unsigned skip=0;
    size_t at=0;
    constexpr size_t width=span*B;
    Masks masks[B];
    auto commit=[&](Masks m){
        auto allow=~uint64_t(0)<<skip;
        const uint64_t valid=dense?allow:allow&(~uint64_t(0)>>1);
        const uint64_t pairs=(m.two&valid)<<1;
        uint64_t hits=(m.one&valid)|pairs;
        unsigned end=0;
        while(hits){
            unsigned k=unsigned(std::countr_zero(hits));
            shift<inverse,0,false>(p+at+k+1,origin+at+k+1);
            end=k+5;
            auto boundary=(hits&-hits)<<5;
            hits&=(-boundary)&~(boundary&pairs);
        }
        if constexpr(dense){
            // A two-byte opcode in the final lane has its end in
            // the next word. Commit only if the previous hit allows.
            if((m.two>>63) && end<=63){
                shift<inverse,0,false>(p+at+65,origin+at+65);
                end=69;
            }
        }
        at+=span;
        skip=end>span?end-span:0;
    };
    while(at+width+5<=data.size()){
        for(unsigned j=0;j<B;++j)masks[j]=detect(p+at+j*span);
        for(auto m:masks)commit(m);
    }
    at+=skip;
    ends<inverse,507>(data.subspan(at),origin+at);
}
// A full 64-bit end mask without losing an operand at the last
// position. Inspect single-byte starts at i+1..i+64 and pair starts
// at i..i+63. One carry describes the forbidden prefix of both.
template<bool inverse,unsigned policy>
static void pipeline(Output data,size_t origin){
    constexpr bool byEnd=policy>=535;
    constexpr bool shuffle=policy%2==0;
    constexpr bool twoAhead=policy==537 || policy==538 || policy==543 || policy==544;
    constexpr bool eliminate=policy==539 || policy==540;
    constexpr bool maskOnly=policy>=541;
    auto p=data.data();
    size_t i=0;
    unsigned skip=0;
    if constexpr(byEnd)if(data.size()>=69 && (p[0]&254)==232){
        shift<inverse,0,false>(p+1,origin+1);
        skip=5;
    }
    auto load=[](const Byte* q){return detect<shuffle,byEnd>(q);};
    Masks next{},ahead{};
    if(data.size()>=69)next=load(p);
    if constexpr(twoAhead)if(data.size()>=133)ahead=load(p+64);
    for(;i+69<=data.size();i+=64){
        auto [one,two]=next;
        if constexpr(twoAhead){
            next=ahead;
            if(i+197<=data.size())ahead=load(p+i+128);
        }else if(i+133<=data.size())next=load(p+i+64);
        auto valid=~uint64_t(0)<<skip;
        unsigned end=0;
        auto hits=byEnd?(one&((valid>>1)|(uint64_t(1)<<63)))|(two&valid):(one|two)&valid;
        if constexpr(eliminate){
            auto spread=[two](uint64_t v){
                auto t=(v<<1)|(v<<2);
                return t|(t<<2)|((v<<5)&two);
            };
            auto blocked=spread(hits)&hits;
            if(!(spread(blocked)&hits)){
                hits^=blocked;
                while(hits){
                    auto k=unsigned(std::countr_zero(hits));
                    end=k+6;
                    shift<inverse,0,false>(p+i+k+2,origin+i+k+2);
                    hits&=hits-1;
                }
            }
        }
        while(hits){
            unsigned k=unsigned(std::countr_zero(hits));
            unsigned arg=k+1+(byEnd?1:unsigned((two>>k)&1));
            shift<inverse,0,false>(p+i+arg,origin+i+arg);
            end=arg+4;
            if constexpr(!byEnd)hits&=(~uint64_t(31)<<k)<<unsigned((two>>k)&1);
            else if constexpr(maskOnly)hits&=(~uint64_t(31)<<k)&~((uint64_t(32)<<k)&two);
            else{
                auto boundary=(hits&-hits)<<5;
                hits&=(-boundary)&~(boundary&two);
            }
        }
        skip=end>64?end-64:0;
    }
    i+=skip;
    scan<inverse,2,0,false,false>(data.subspan(i),origin+i);
}
#endif
template<bool inverse>
static void process(unsigned policy,Output data,size_t origin){
    expect(data.size()<=16384);
#if defined(__AVX2__) || defined(_M_AVX2)
    if constexpr(!inverse)if(policy==534)return forward99(data,origin);
#define OP(i) case i:return run<inverse,i>(data,origin)
    switch(policy){
        OP(491);OP(492);OP(493);OP(494);OP(495);OP(496);OP(497);
        OP(498);OP(499);OP(500);OP(501);OP(502);OP(503);OP(504);
    }
#undef OP
#define END_TEST(i) case i:return ends<inverse,i>(data,origin)
    switch(policy){
        END_TEST(505);END_TEST(506);END_TEST(507);END_TEST(508);
        END_TEST(509);END_TEST(510);END_TEST(511);END_TEST(512);
        END_TEST(513);END_TEST(514);END_TEST(515);END_TEST(516);
    }
#undef END_TEST
#define BATCH(i) case i:return batch<inverse,i>(data,origin)
    switch(policy){
        BATCH(517);BATCH(518);BATCH(519);BATCH(520);BATCH(521);BATCH(522);BATCH(523);BATCH(524);
        BATCH(525);BATCH(526);BATCH(527);BATCH(528);BATCH(529);BATCH(530);BATCH(531);BATCH(532);
    }
#undef BATCH
#define PIPE(i) case i:return pipeline<inverse,i>(data,origin)
    switch(policy){
        PIPE(533);PIPE(534);PIPE(535);PIPE(536);PIPE(537);PIPE(538);
        PIPE(539);PIPE(540);PIPE(541);PIPE(542);PIPE(543);PIPE(544);
    }
#undef PIPE
#endif
    scan<inverse,2,0,false>(data,origin);
}
}
