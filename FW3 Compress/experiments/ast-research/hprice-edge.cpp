#include "sequence-driver.hpp"
#include <chrono>
#include "common/huf.h"
extern "C" size_t priceCount(unsigned,unsigned*,unsigned*,const void*,size_t);
extern "C" size_t priceWrite(unsigned,void*,size_t,const void*,size_t,const HUF_CElt*,int);
using Capture=void(*)(unsigned,const void*,size_t,const void*,int);
using Time=std::chrono::steady_clock;
using Us=std::chrono::duration<double,std::micro>;
struct InputBlock {
    std::vector<Byte> data;
    int flags;
    HUF_CElt t[HUF_CTABLE_SIZE_ST(255)];
};
static std::vector<InputBlock> groups[2];
static void keep(unsigned op,const void* p,size_t n,const void* table,int flags){
    auto& x=groups[op].emplace_back();
    x.flags=flags;
    x.data.assign(static_cast<const Byte*>(p),static_cast<const Byte*>(p)+n);
    if(op)std::memcpy(x.t,table,sizeof x.t);
}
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
    Context old(a),lab(b),fast(c),ref(d);
    auto set=reinterpret_cast<void(*)(Capture)>(GetProcAddress(b.lib,"setObserver"));
    auto write=reinterpret_cast<size_t(*)(void*,size_t,const void*,size_t,const void*,int)>(GetProcAddress(b.lib,"standardWrite"));
    check(set && write);
    Region input(block),output(block),buffer(capacity);
    Bytes gold(capacity),real(block),temp(capacity);
    std::ifstream f(fs::path(argv[1])/"02-medium"/"0000.bin",std::ios::binary);
    check(bool(f.read(real.data(),block)));
    set(keep);lab.pack(real.data(),block,temp.data());set(nullptr);
    check(groups[1].size()>=3);
    puts("op,id,n,tests");
    for(unsigned kind=0;kind<4;++kind){
        for(unsigned n=1;n<=131072;n=n<64?n+1:n==131072?131073:n<65533?std::min(65533u,n+n/3):n<65539?n+1:n==65539?131056:n+1){
            unsigned expected[256]{},actual[256],last=0,peak=0;
            auto p=input.end(n);
            for(unsigned i=0;i<n;++i){
                unsigned x=kind==0?0:kind==1?255:kind==2?i%256:Byte(real[i]);
                p[i]=char(x);
                last=std::max(x,last);peak=std::max(peak,++expected[x]);
            }
            for(unsigned mode=1;mode<=6;++mode){
                unsigned high=255;
                auto got=priceCount(mode,actual,&high,p,n);
                check(got==peak && high==last && !std::memcmp(actual,expected,sizeof actual));
            }
            printf("0,%u,%u,6\n",kind,n);
        }
    }
    unsigned id=0;
    for(auto& x:groups[1]){
        unsigned log=unsigned(x.t[0])&255;
        for(unsigned n=12;n<=131072;n=n<80?n+1:n<1008?1008:n<1040?n+1:n<131056?131056:n+1){
            auto p=input.end(n);
            for(unsigned i=0;i<n;++i)p[i]=char(x.data[i%x.data.size()]);
            auto size=write(gold.data(),gold.size(),p,n,x.t,x.flags);
            check(size && size<=gold.size());
            auto cap=(n*log+7)/8+18;
            auto dst=output.end(cap);
            for(unsigned mode=1;mode<=6;++mode){
                check(!priceWrite(mode,dst,cap-1,p,n,x.t,x.flags));
                auto got=priceWrite(mode,dst,cap,p,n,x.t,x.flags);
                check(size==got && !std::memcmp(dst,gold.data(),size));
            }
            printf("1,%u,%u,6\n",id,n);
        }
        ++id;
    }
    for(size_t center:{64u,1024u,4096u,32768u,65536u,131072u,262144u,1048576u,4194304u})
    for(int delta:{-17,-8,-1,0,1,8,17})for(unsigned kind=0;kind<9;++kind){
        size_t n=center+delta;if(n>block)continue;
        auto p=input.end(n);auto dst=output.end(n);
        if(kind<7)fill(p,n,kind,unsigned(n*7+kind),real);
        else std::memset(p,kind==7?0:255,n);
        auto oldSize=old.pack(p,n,temp.data());
        fast.restore(temp.data(),oldSize,p,dst,n);
        auto size=fast.pack(p,n,temp.data());
        check(size==ref.pack(p,n,gold.data()) && !std::memcmp(temp.data(),gold.data(),size));
        auto buf=buffer.end(size);std::memcpy(buf,temp.data(),size);
        old.restore(buf,size,p,dst,n);fast.restore(buf,size,p,dst,n);
        buf[1]^=1;check(!c.decode(buf,size,dst,n,&fast.opt));buf[1]^=1;
        check(!c.decode(buf,size,output.end(n-1),n-1,&fast.opt));
        std::memmove(buf+1,buf,size-1);
        check(!c.decode(buf+1,size-1,dst,n,&fast.opt));
        printf("2,%u,%zu,1\n",kind,n);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
