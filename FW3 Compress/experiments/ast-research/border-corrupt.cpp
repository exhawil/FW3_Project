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
#include "budget-parse.hpp"
static unsigned u24(const char* p){return Byte(p[0])+(Byte(p[1])<<8)+(Byte(p[2])<<16);}
static void set24(char* p,size_t v){for(unsigned i=0;i<3;++i)p[i]=char(v>>(8*i));}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter b(argv[3]);Context lab(b);
    auto select=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(b.lib,"setBorder"));check(select!=nullptr);
    Region packed(capacity),decoded(block);Bytes buf(capacity);
    puts("frame,tag,mode,raw,packed,main,side,rejected");
    std::array<int,2> seen{};
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        if(name[1]!='2' || (seen[0]>=4 && seen[1]>=4))return;
        auto bytes=lab.pack(p,n,buf.data());
        bool map=Byte(buf[0])==243;
        if(seen[map]>=4)return;
        size_t pos=10+(map?(n+131071)/131072:0);
        check(Byte(buf[pos-1])==182);
        size_t h=0,crc=0;
        auto reader=beginBudget(buf.data()+pos,bytes-pos,&h,&crc);
        check(reader && !crc);endBudget(reader);
        pos+=h;
        while(pos+3<bytes && ((u24(buf.data()+pos)>>1)&3)!=2){
            auto code=u24(buf.data()+pos);
            pos+=3+((code&2)?1:(code>>3));
        }
        if(pos+15>=bytes)return;
        auto header=u24(buf.data()+pos);
        auto body=pos+3;
        auto side=body+6+u24(buf.data()+body+3);
        auto size=u24(buf.data()+side),written=u24(buf.data()+side+3);
        check(side+6+written<=body+(header>>3) && body+(header>>3)<=bytes);
        if(size<2 || size>=43690 || (header>>3)+size-written+1>=131072) return;
        ++seen[map];
        Bytes raw(size+1);check(budgetOpen(raw.data(),size,buf.data()+side+6,written)==size);
        auto out=decoded.end(n);
        for(unsigned kernel:{0,1,2,3,4,5,6}){
            select(kernel);
            unsigned rejected=0;
            auto reject=[&](char* data,size_t len){
                check(!b.decode(data,len,out,n,&lab.opt));++rejected;
            };
            for(auto field:{body,body+3,side,side+3}){
                auto data=packed.end(bytes);std::memcpy(data,buf.data(),bytes);
                set24(data+field,0xffffff);reject(data,bytes);
            }
            // Replace just the side HUF stream with valid raw bytes, keeping
            // every command intact. The exact-size rewrite must still pass.
            for(size_t count:{size_t(0),size_t(size-1),size_t(size+1),size_t(size)}){
                size_t len=bytes-written+count;
                auto data=packed.end(len);
                std::memcpy(data,buf.data(),side);
                set24(data+pos,header-8*written+8*count);
                set24(data+side,count);set24(data+side+3,count);
                std::memcpy(data+side+6,raw.data(),count);
                std::memcpy(data+side+6+count,buf.data()+side+6+written,bytes-side-6-written);
                if(count==size)lab.restore(data,len,p,out,n);
                else reject(data,len);
            }
            lab.restore(buf.data(),bytes,p,out,n);
            printf("%u,%u,%u,%zu,%zu,%u,%u,%u\n",frame,Byte(buf[0]),kernel,n,bytes,u24(buf.data()+body),size,rejected);
        }
    });
    check(seen[0]==4 && seen[1]==4);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
