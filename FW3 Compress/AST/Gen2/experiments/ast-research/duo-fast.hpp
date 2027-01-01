// Same bytes as the scalar writer. An entry selects either one
// direct symbol, one pair, or a symbol plus an escape byte.
struct Tokenizer {
    std::vector<U16> map=std::vector<U16>(65536);
    Tokenizer(unsigned k,const std::array<unsigned,256>& order,const Buf& active,const Buf& token){
        U16 singles[256];
        for(unsigned j=0;j<256;++j)singles[j]=U16(j);
        if(k)for(unsigned j=0;j<=k;++j)singles[order[j]]=U16(512+order[k]);
        for(unsigned w=0;w<65536;++w)map[w]=active[w]?U16(256+token[w]):singles[w&255];
        for(unsigned j=0;j<256;++j)tail[j]=singles[j];
    }
    U16 tail[256];
    void run(const Buf& v,Buf& tokens,Buf& side)const{
        tokens.resize(v.size());side.resize(v.size());
        size_t s=0,t=0,i=0;
        while(i+1<v.size()){
            auto x=v[i];auto item=map[x+256*v[i+1]];
            tokens[t++]=Byte(item);side[s]=x;
            s+=item>>9;i+=1+((item>>8)&1);
        }
        if(i<v.size()){
            auto item=tail[v[i]];tokens[t++]=Byte(item);
            if(item>>9)side[s++]=v[i];
        }
        tokens.resize(t);side.resize(s);
    }
};
static void expand(const unsigned* atom,const Buf& tokens,Buf& escapes,Buf& out){
    const size_t n=tokens.size(),m=escapes.size();
    // One sentinel covers unconditional reads on ordinary tokens. Extra
    // padding keeps the whole last group bounded even on an invalid count.
    escapes.resize(m+8);out.resize(2*n+1);
    size_t i=0,s=0,o=0;
    for(;i+8<=n;i+=8){
        // Sum flags in two independent byte fields. No carry from
        // either field and no dependency on previously written bytes.
        U32 a[8],offset[8];
        for(unsigned j=0;j<8;++j)a[j]=atom[tokens[i+j]];
        U32 counts=0;
        for(unsigned j=0;j<8;++j){
            offset[j]=counts;
            counts+=((a[j]>>16)&1)+((a[j]>>17)<<8);
        }
        for(unsigned j=0;j<8;++j){
            auto src=escapes[s+(offset[j]>>8)];
            auto x=U16(a[j]==0x20000?src:a[j]);
            std::memcpy(out.data()+o+j+Byte(offset[j]),&x,2);
        }
        o+=8+Byte(counts);s+=counts>>8;
        check(s<=m);
    }
    for(;i<n;++i){
        auto a=atom[tokens[i]];U16 word=U16(a==0x20000?escapes[s]:a);
        std::memcpy(out.data()+o,&word,2);
        o+=1+((a>>16)&1);s+=a>>17;
    }
    check(s==m && o<=131072);out.resize(o);escapes.resize(m);
}
