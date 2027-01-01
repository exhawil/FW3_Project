namespace triples {
using U=uint32_t;
static unsigned trial;
static thread_local unsigned active;
static thread_local bool changed;
inline U load(const Byte* p){U a;std::memcpy(&a,p,4);return a;}
inline void put(Byte* p,U a){std::memcpy(p,&a,4);}
constexpr U rows=656;
constexpr U bytes=rows*12;
inline U hit(const Byte* p){
    U a=load(p),b=load(p+4);
    return b-a-1<65535 && load(p+12)-b<65536;
}
// Probe only the immutable leading and trailing records. The decoder
// sees exactly the same samples after undoing the operand transform.
inline U phase(const Byte* p){
    for(U j=0;j<12;j+=4){
        auto q=p+j;
        if(!hit(q) || !hit(q+48) || !hit(q+8040))continue;
        U score=0;
        for(U k=0;k<9;k++)score+=hit(q+12*k)+hit(q+8040+12*k);
        if(score>=16)return j+120;
    }
    return 0;
}
template<bool inverse> inline void run(Byte* p,unsigned mode){
    auto off=phase(p);if(!off)return;
    p+=off;
    alignas(32) Byte tmp[bytes];
    U end=0,last=0;
    if constexpr(!inverse){
        auto write=[&](U row,U col,U v){
            auto dst=tmp+row+col*4*rows;
            dst[0]=Byte(v);dst[rows]=Byte(v>>8);dst[2*rows]=Byte(v>>16);dst[3*rows]=Byte(v>>24);
        };
        for(U i=0;i<rows;++i){
            auto q=p+12*i;
            U a=load(q),b=load(q+4),c=load(q+8);
            write(i,0,a-end);write(i,1,b-a);
            U d=c-last;
            write(i,2,mode==1?c:mode==2?c^last:(d<<1)^U(0-(d>>31)));
            end=b;last=c;
        }
        changed=true;
    }else{
        auto read=[&](U row,U col){
            auto src=p+row+col*4*rows;
            return U(src[0])|(U(src[rows])<<8)|(U(src[2*rows])<<16)|(U(src[3*rows])<<24);
        };
        for(U i=0;i<rows;++i){
            auto q=tmp+12*i;
            U a=end+read(i,0),b=a+read(i,1),c=read(i,2);
            c=mode==1?c:mode==2?c^last:last+((c>>1)^U(0-(c&1)));
            put(q,a);put(q+4,b);put(q+8,c);end=b;last=c;
        }
    }
    std::memcpy(p,tmp,bytes);
}
template<bool inverse> inline void process(Output data,bool mapped){
    auto m=active;
    if(!m || (mapped && m<=3))return;
    for(size_t i=0;i+8192<=data.size();i+=8192)run<inverse>(data.data()+i,m<=3?m:m-3);
}
}
