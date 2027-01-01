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
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);Context old(a),lab(b);
    auto select=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(b.lib,"setBorder"));check(select!=nullptr);
    Region input(block),pack(capacity),output(block);
    Bytes tmp(capacity),real(block),control(capacity);
    std::ifstream file(fs::path(argv[1])/"02-medium"/"0000.bin",std::ios::binary);
    do{check(bool(file.read(real.data(),block)));old.pack(real.data(),block,tmp.data());}while((unsigned char)tmp[0]!=243);
    puts("raw,pattern,tag,method,packed,rejected");
    for(size_t center:{64u,4096u,65536u,131072u,262144u,1048576u,4194304u})
    for(int delta:{-17,-1,0,1,17})for(unsigned pattern=0;pattern<8;++pattern)try{
        size_t n=center+delta;if(n>block)continue;
        auto src=input.end(n);
        if(pattern==7){
            for(size_t i=0;i<n;++i)src[i]=i%127==0?char(i):'q';
        }else fill(src,n,pattern,unsigned(n*7+pattern),real);
        auto bytes=lab.pack(src,n,tmp.data());
        auto packed=pack.end(bytes);
        std::memcpy(packed,tmp.data(),bytes);auto dst=output.end(n);
        auto at=9+((unsigned char)tmp[0]==243?(n+131071)/131072:0);
        check(bytes>at);
        if(n<4096 || (unsigned char)tmp[at]==139){
            check(old.pack(src,n,control.data())==bytes && !std::memcmp(control.data(),packed,bytes));
        }else check((unsigned char)tmp[at]==182);
        unsigned rejected=0;
        for(unsigned kernel:{1,4,5,6}){
            select(kernel);
            lab.restore(packed,bytes,src,dst,n);
            auto reject=[&](size_t count,size_t len){
                check(!b.decode(pack.end(count),count,output.end(len),len,&lab.opt));++rejected;
            };
            packed[1]^=1;reject(bytes,n);packed[1]^=1;
            reject(bytes,n-1);
            std::memmove(packed+1,packed,bytes-1);reject(bytes-1,n);
            std::memcpy(packed,tmp.data(),bytes);
        }
        printf("%zu,%u,%u,%u,%zu,%u\n",n,pattern,(unsigned char)tmp[0],(unsigned char)tmp[at],bytes,rejected);
    }catch(...){std::fprintf(stderr,"center %zu delta %d pattern %u\n",center,delta,pattern);throw;}
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
