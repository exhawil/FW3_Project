// The block owns this storage until the command write. The private
// literal stage copies to the output and never borrows command scratch.
struct TapePack{
    linked::Tape tape;
    Engine model;
#if LINK_SLOT!=2
    Entry entries[maxCmd];
#endif
};
static_assert(sizeof(TapePack)<=sizeof(scratch) && alignof(TapePack)<=64);
static thread_local const SeqStore_t* tapeSource;
static thread_local TapePack* currentTape;
extern "C" void resetTape(){tapeSource=nullptr;}
extern "C" linked::Tape* beginTape(const SeqStore_t* src){
    tapeSource=src;
    currentTape=::new(static_cast<void*>(scratch)) TapePack;
    currentTape->tape.size=0;
#if LINK_SLOT==2
    auto& t=currentTape->tape;
    t.a=1;t.b=4;t.c=8;t.extra=0;
    std::memset(t.freq,0,sizeof(t.freq));
#endif
    return &currentTape->tape;
}
extern "C" size_t tapeCount(const SeqStore_t* src){
    return tapeSource==src?currentTape->tape.size:size_t(src->sequences-src->sequencesStart);
}
struct TapeInput{
#if LINK_SLOT==2
    linked::Tape& t;
    void prepare(Engine& m){
#ifdef CMD_CHANNEL
        std::copy_n(t.freq,33,m.ll.count);
        for(U j=0;j<4;++j){
            std::copy_n(t.freq+64+j*64,42,m.ml[j].count);
            std::copy_n(t.freq+320+j*32,27,m.off[j].count);
        }
#elif defined(CMD_JOINT)
        std::copy_n(t.freq,jointgap::size,m.ll.count);
        for(U j=0;j<3;++j)std::copy_n(t.freq+64+j*64,42,m.ml[j].count);
        for(U j=0;j<4;++j)std::copy_n(t.freq+256+j*32,27,m.off[j].count);
#else
        std::copy_n(t.freq,36,m.ll.count);
        for(U j=0;j<2;++j)std::copy_n(t.freq+64+j*64,53,m.ml[j].count);
        constexpr U symbols=folded::Code<folded::selected>::symbols;
        for(U j=0;j<4;++j)std::copy_n(t.freq+192+j*32,symbols,m.off[j].count);
#endif
    }
    auto token(U j)const{return t.tokens[j];}
    U upper(){return t.high[--t.extra];}
#else
    const linked::Record* source;
    Cmd operator[](U j)const{
        auto [word,gap,base]=source[j];
        return {gap|((word>>14)&65536u),3u+(base|((word>>15)&65536u)),word&0x3fffffffu};
    }
    Cmd low(U j)const{return {source[j].gap,3u+source[j].base,0};}
#endif
};
static size_t finishTape(B* dst,size_t cap){
    auto& w=*currentTape;
    U n=w.tape.size;
    if(cap<2 || n>maxCmd)return size_t(-1);
    size_t bound=12*size_t(n)+2048;
    std::unique_ptr<B[]> fallback;
    if(cap<bound){
        fallback.reset(new(std::nothrow) B[bound]);
        if(!fallback)return size_t(-1);
    }
    B* out=fallback?fallback.get():dst;
#if LINK_SLOT==2
    U z=w.model.write<0,CMD_STAGE>(out,nullptr,TapeInput{w.tape},n);
    if(w.tape.extra)return size_t(-1);
#else
    U z=w.model.write<0,CMD_STAGE>(out,w.entries,TapeInput{w.tape.data},n);
#endif
    if(z>cap)return size_t(-1);
    if(fallback)std::memcpy(dst,out,z);
    return z;
}
