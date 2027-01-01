// Offline decoder instrumentation. Do not link the probe into timing builds.
#define ZSTD_STATIC_LINKING_ONLY
#include <zstd.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <stdexcept>
#include <vector>

using Byte=unsigned char;
using Input=std::span<const Byte>;
using Output=std::span<Byte>;
static void expect(bool ok){if(!ok)throw std::runtime_error("trace mismatch");}
static size_t checked(size_t n){expect(!ZSTD_isError(n));return n;}
#include "routing.hpp"
using N=uint64_t;
constexpr size_t limit=4u<<20;
struct Cell {N count{},covered{},unique{},noOverlap{},gap{};};
constexpr size_t lengths[]={4,5,6,7,8,12,16,24,32,64,128,256,1024,4096,limit};
constexpr size_t distances[]={64,1024,16384,65536,262144,1048576,limit};
static Cell cells[2][std::size(lengths)][std::size(distances)];
static std::vector<Byte> flags(limit);
static size_t cursor,method;
static Byte* start;
static Input original;
static N covered[2];
#ifdef PROBE
#include "probe.hpp"
#endif
extern "C" void traceBegin(void* dst){
    cursor=static_cast<Byte*>(dst)-start;
    expect(cursor<original.size());
}
extern "C" void traceHit(size_t literals,size_t length,size_t distance){
    cursor+=literals;
    expect(distance>0 && distance<=cursor && cursor+length<=original.size());
    expect(!std::memcmp(original.data()+cursor,original.data()+cursor-distance,length));
    size_t a=std::lower_bound(std::begin(lengths),std::end(lengths),length)-lengths;
    size_t b=std::lower_bound(std::begin(distances),std::end(distances),distance)-distances;
    Cell& c=cells[method][a][b];
    ++c.count;c.covered+=length;c.gap+=literals;
    auto p=flags.data()+cursor;
    if(method==0)std::memset(p,1,length);
    else{
        size_t missing=length-std::count(p,p+length,Byte(1));
        c.unique+=missing;c.noOverlap+=missing==length;
#ifdef PROBE
        probe::observe(cursor,length,distance,missing);
#endif
    }
    covered[method]+=length;
    cursor+=length;
}

int main(int argc,char** argv)try{
    expect(argc==2);
    std::unique_ptr<ZSTD_CCtx,decltype(&ZSTD_freeCCtx)> enc{ZSTD_createCCtx(),ZSTD_freeCCtx};
    std::unique_ptr<ZSTD_DCtx,decltype(&ZSTD_freeDCtx)> dec{ZSTD_createDCtx(),ZSTD_freeDCtx};
    std::vector<Byte> raw(610000000),out(limit),packed(limit+limit/8);
    start=out.data();
#ifdef PROBE
    puts("set,profile,len,whole,start,best,matches,missing,both,source,target,any_both,any_source,any_target");
#else
    puts("set,mode,length_max,distance_max,sequences,covered,missing,whole_missing,preceding_literals");
#endif
    for(auto name:{"02-medium","03-hard","01-easy"}){
        size_t offset=0;
        for(unsigned i=0;i<1000;++i){
            char file[32];std::snprintf(file,sizeof(file),"%04u.bin",i);
            std::ifstream f(std::filesystem::path(argv[1])/name/file,std::ios::binary|std::ios::ate);
            expect(bool(f));
            size_t n=size_t(f.tellg());expect(n<=raw.size()-offset);
            f.seekg(0);expect(bool(f.read((char*)raw.data()+offset,n)));offset+=n;
        }
        expect(offset==raw.size());
        for(auto& m:cells)for(auto& l:m)for(auto& cell:l)cell={};
        for(size_t pos=0;pos<raw.size();pos+=limit){
            original=Input(raw).subspan(pos,std::min(limit,raw.size()-pos));
#ifdef PROBE
            probe::reset();
#endif
            std::fill(flags.begin(),flags.end(),0);
            for(method=0;method<2;++method){
                auto n=method?checked(ZSTD_compressCCtx(enc.get(),packed.data(),packed.size(),
                    original.data(),original.size(),4)):packProfile(enc.get(),original,packed);
                const auto tag=method?0:1;
                std::fill(out.begin(),out.end(),Byte(0xcd));
                expect(checked(ZSTD_decompressDCtx(dec.get(),out.data(),original.size(),
                    packed.data()+tag,n-tag))==original.size());
                expect(!std::memcmp(out.data(),original.data(),original.size()));
            }
        }
#ifdef PROBE
        probe::report(name);
#else
        for(unsigned m=0;m<2;++m)for(unsigned i=0;i<std::size(lengths);++i)
            for(unsigned j=0;j<std::size(distances);++j){
                auto& c=cells[m][i][j];
                printf("%s,%u,%zu,%zu,%llu,%llu,%llu,%llu,%llu\n",name,m?4:79,lengths[i],
                    distances[j],c.count,c.covered,c.unique,c.noOverlap,c.gap);
            }
#endif
        fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
