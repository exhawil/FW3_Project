#include "adapter.hpp"
#include <array>
#include <bit>
struct Region {
    char* p;
    size_t bytes;
    explicit Region(size_t size):bytes(size){
        check(size%4096==0);
        p=(char*)VirtualAlloc(nullptr,bytes+8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
        check(p!=nullptr);
        DWORD old;
        check(VirtualProtect(p,4096,PAGE_NOACCESS,&old));
        check(VirtualProtect(p+bytes+4096,4096,PAGE_NOACCESS,&old));
    }
    ~Region(){VirtualFree(p,0,MEM_RELEASE);}
    char* end(size_t len){check(len<=bytes);return p+4096+bytes-len;}
};
static void fill(char* dest,size_t n,unsigned style,unsigned seed,const Bytes& real){
    if(style==0){std::memcpy(dest,real.data(),n);return;}
    static constexpr size_t offsets[]={1,2,3,4,7,8,15,16,17,31,32,257,4095,32768,65535,131073};
    size_t pos=0;
    auto next=[&](){seed=seed*1664525+1013904223;return seed>>8;};
    if(style==5 || style==6){
        while(pos<n){
            auto run=style==5?2048+next()%8192:257+next()%1024;
            while(pos<n && run--)dest[pos++]=char(next());
            if(pos<32768)continue;
            auto length=style==5?513+next()%1024:13+next()%128;
            size_t distance=512+next()%32000;
            while(pos<n && length--){dest[pos]=dest[pos-distance];++pos;}
        }
        return;
    }
    while(pos<n){
        size_t count=1+next()%31;
        if(style==2)count=1+next()%7;
        if(style==3)count=1+next()%1024;
        while(pos<n && count--){
            auto v=next();
            dest[pos++]=style==4?char(32+v%90):char(v&63);
        }
        auto offset=offsets[next()%std::size(offsets)];
        if(pos<offset)continue;
        count=(style==2?4+next()%5:style==3?65536+next()%2:3+next()%80);
        while(pos<n && count--){dest[pos]=dest[pos-offset];++pos;}
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==6);
    Adapter a(argv[2]),b(argv[3]),c(argv[4]),d(argv[5]);
    Context base(a),one(b),many(c),alt(d);
    auto set=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(d.lib,"setDistance"));
    check(set!=nullptr);
    Region input(block),pack(capacity),output(block);
    Bytes tmp(capacity),real(block);
    std::ifstream file(fs::path(argv[1])/"02-medium"/"0000.bin",std::ios::binary);
    do{check(bool(file.read(real.data(),block)));
        base.pack(real.data(),block,tmp.data());
    }while((unsigned char)tmp[0]!=243);
    puts("raw,pattern,mode,tag,packed");
    for(size_t center:{64u,4096u,32768u,65536u,131072u,262144u,1048576u,4194304u})
    for(int delta:{-17,-8,-1,0,1,8,17})for(unsigned style=0;style<7;++style){
        size_t n=center+delta;if(n>block)continue;
        auto src=input.end(n);
        fill(src,n,style,unsigned(n*7+style),real);
#ifdef AST_BAND
        for(unsigned m:{97u,116u}){
#else
        for(unsigned m:{9u,74u}){
#endif
            auto& ctx=(m==9 || m==97)?one:many;
            auto bytes=ctx.pack(src,n,tmp.data());
            auto packed=pack.end(bytes);
            std::memcpy(packed,tmp.data(),bytes);
            auto dst=output.end(n);
            check((unsigned char)packed[0]==m);
            ctx.restore(packed,bytes,src,dst,n);
            set(m);
            auto compare=alt.pack(src,n,tmp.data());
            set(0);
            check(compare==bytes && !std::memcmp(packed,tmp.data(),bytes));
            alt.restore(packed,bytes,src,dst,n);
            packed[0]=char(127);
            check(!ctx.a.decode(packed,bytes,dst,n,&ctx.opt));
            packed[0]=char(m);
            packed[2]^=1;
            check(!ctx.a.decode(packed,bytes,dst,n,&ctx.opt));
            packed[2]^=1;
            check(!ctx.a.decode(packed,bytes,output.end(n-1),n-1,&ctx.opt));
            std::memmove(packed+1,packed,bytes-1);
            check(!ctx.a.decode(packed+1,bytes-1,dst,n,&ctx.opt));
            printf("%zu,%u,%u,%u,%zu\n",n,style,m,unsigned((unsigned char)tmp[1]),bytes);
        }
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
