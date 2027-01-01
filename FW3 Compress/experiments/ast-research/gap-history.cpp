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
#include <immintrin.h>
using Byte=unsigned char;
#include <span>
#define XXH_INLINE_ALL
#include "../../build/_deps/engine_xxhash-src/xxhash.h"
using Input=std::span<const Byte>;
using Output=std::span<Byte>;
constexpr size_t limit=block;
static void expect(bool value){check(value);}
#include "islands.hpp"
// Decode a literal gap followed immediately by a reference into that gap.
// Exercise both guard edges, the threshold, final checksum stripe and overlap.
int wmain(int argc,wchar_t** argv)try{
    check(argc==3);
    Adapter a(argv[1]),b(argv[2]);Context old(a),test(b);
    Region packed(65536),output(65536);
    std::vector<Byte> raw(65536),buf(65536);
    unsigned total=0,rejected=0;
    for(unsigned gap:{2047,2048,2049,2111,3071,3072,4095,4096,4097,8192,16384,32768}){
        for(unsigned i=0;i<gap;++i)raw[i]=Byte((i*12582917u)>>(i%19));
        for(unsigned dist:{1u,4u,63u,127u,1024u,gap/2,gap-64,gap}){
            constexpr unsigned len=317;
            for(unsigned i=0;i<len;++i)raw[gap+i]=raw[gap+i-dist];
            for(unsigned tail=0;tail<64;++tail){
                size_t n=gap+len+tail;
                for(unsigned i=0;i<tail;++i)raw[gap+len+i]=Byte(i*77);
                buf[0]=151;buf[9]=244;islands::put(buf.data()+10,1);
                auto digest=XXH3_64bits(raw.data(),n);
                std::memcpy(buf.data()+1,&digest,8);
                auto at=13+islands::mini::write<4>(buf.data()+13,gap,len,dist,0);
                std::memcpy(buf.data()+at,raw.data(),gap);
                std::memcpy(buf.data()+at+gap,raw.data()+gap+len,tail);
                size_t z=at+gap+tail;
                for(unsigned side:{0,1}){
                    auto p=side?packed.end(z):packed.p+4096;
                    auto dst=side?output.end(n):output.p+4096;
                    std::memcpy(p,buf.data(),z);
                    for(auto ctx:{&old,&test})ctx->restore(p,z,reinterpret_cast<char*>(raw.data()),dst,n);
                    ++total;
                    p[1]^=1;
                    check(!b.decode(p,z,dst,n,&test.opt));++rejected;
                    p[1]^=1;
                    check(!b.decode(p,z-1,dst,n,&test.opt));++rejected;
                }
            }
        }
    }
    puts("cases,malformed");printf("%u,%u\n",total,rejected);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
