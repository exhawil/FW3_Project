extern "C" __declspec(thread) unsigned borderMode;
static thread_local unsigned chosenBorder;
extern "C" FWEXPORT void setBorder(unsigned mode){chosenBorder=mode;}
struct BorderScope{
    explicit BorderScope(unsigned mode){borderMode=mode;}
    ~BorderScope(){borderMode=0;}
};
FWEXPORT int64_t ac(char* in,size_t n,char* out,size_t cap,codec_options_t* opt){
    // Tiny frames use the stock parser, outside the 175 family.
    if(n<4096)return baseCompress(in,n,out,cap,opt);
#ifdef BORDER_DIRECT
    constexpr unsigned encoding=2;
#else
    unsigned encoding=chosenBorder;
#endif
    if(encoding>2 || n>limit)return 0;
    BorderScope scope(encoding);
    auto bytes=baseCompress(in,n,out,cap,opt);
    if(encoding && bytes>=10){
        auto p=reinterpret_cast<Byte*>(out);
        auto at=p[0]==243?9+targets::mapBytes(466,n):9;
        if(at>=size_t(bytes))return 0;
        if(p[at]==175)p[at]=Byte(180+encoding);
        else if(p[at]!=139)return 0;
    }
    return bytes;
}
FWEXPORT int64_t ad(char* in,size_t n,char* out,size_t cap,codec_options_t* opt){
    if(n<=10 || cap>limit || !opt || !opt->work_mem)return 0;
    Input s{reinterpret_cast<Byte*>(in),n};
    auto mapped=(s[0]==243 || s[0]==130);
    auto at=mapped?9+targets::mapBytes(466,cap):9;
    if(at>=n)return 0;
    if(s[at]!=181 && s[at]!=182)return baseRestore(in,n,out,cap,opt);
    if(!mapped && s[0]!=151)return 0;
#ifdef BORDER_DIRECT
    BorderScope scope(s[at]==182 && chosenBorder<=6?2+chosenBorder:s[at]-180);
#else
    BorderScope scope(s[at]-180);
#endif
    auto* c=reinterpret_cast<Context*>(opt->work_mem);
    Output dst{reinterpret_cast<Byte*>(out),cap};
    auto data=s.subspan(at+1);
    try{
        uint64_t digest;
        if(mapped){
            expect(checked(ZSTD_decompressDCtx(c->dec,out,cap,data.data(),data.size()))==cap);
            digest=targets::striped<true>(dst,dst,s.subspan(9,at-9),534);
        }else digest=mix::restoreFrame<131072>(c->dec,data,dst);
        for(unsigned i=0;i<8;++i)expect(Byte(digest>>(8*i))==s[i+1]);
        return cap;
    }catch(...){return 0;}
}
