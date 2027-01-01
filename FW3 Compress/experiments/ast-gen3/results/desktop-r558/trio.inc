namespace lanes {
constexpr size_t tile=8192;
constexpr U rows=680;
inline U hit(const B* p){
    auto a=load(p),b=load(p+4),next=load(p+12);
    return b-a-1<65535 && next-b<65536;
}
inline U pick(const B* p,U arm){
    for(U phase=0;phase<3;++phase){
        auto q=p+4*phase;
        if(!(hit(q+12*160) && hit(q+12*488)))continue;
        U n=0;
        for(U i=0;i<16;++i)n+=hit(q+i*(12*42));
        if(n>=14)return phase+1+3*((arm-1)%4);
    }
    return 0;
}
inline void fold(const B* p,B* out,U code){
    U lead=4*((code-1)%3),mode=(code-1)/3;
    std::memcpy(out,p,lead);
    auto q=p+lead;out+=lead;
    auto write=[&](U row,U col,U v){
        auto dst=out+row+col*4*rows;
        dst[0]=B(v);dst[rows]=B(v>>8);dst[2*rows]=B(v>>16);dst[3*rows]=B(v>>24);
    };
    U end=0,last=0;
    for(U i=0;i<rows;++i,q+=12){
        U a=load(q),b=load(q+4),c=load(q+8);
        write(i,0,a-end);write(i,1,b-a);
        U d=c-last;
        if(mode==0)write(i,2,c);
        if(mode==1)write(i,2,d);
        if(mode==2)write(i,2,(d<<1)^U(0-(d>>31)));
        if(mode==3)write(i,2,c^last);
        end=b;last=c;
    }
    std::memcpy(out+rows*12,q,tile-lead-rows*12);
}
inline void undo(B* dst,U code){
    need(code>=1 && code<=12);
    U lead=4*((code-1)%3),mode=(code-1)/3;
    alignas(32) B tmp[rows*12];
    std::memcpy(tmp,dst+lead,rows*12);dst+=lead;
    auto read=[&](U row,U col){
        auto src=tmp+row+col*4*rows;
        return U(src[0])|(U(src[rows])<<8)|(U(src[2*rows])<<16)|(U(src[3*rows])<<24);
    };
    U end=0,last=0;
    for(U i=0;i<rows;++i,dst+=12){
        U a=end+read(i,0),b=a+read(i,1),c=read(i,2);
        if(mode==1)c+=last;
        if(mode==2)c=last+((c>>1)^U(0-(c&1)));
        if(mode==3)c^=last;
        put(dst,a);put(dst+4,b);put(dst+8,c);end=b;last=c;
    }
}
}
