// In-memory single-file research runner. One process per file and method.
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#undef far
#undef near
#undef small
#else
#include <sys/resource.h>
#endif
#include <chrono>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include <memory>
#include <cstring>
#include <stdexcept>
#include <algorithm>
#include <span>
#include <random>
using B=unsigned char;
using In=std::span<const B>;
using Out=std::span<B>;
using Tick=std::chrono::steady_clock;
static void check(bool ok){if(!ok)throw std::runtime_error("invalid stream or failed codec");}
static size_t peak(){
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS p{};
    check(GetProcessMemoryInfo(GetCurrentProcess(),&p,sizeof p)!=0);
    return p.PeakWorkingSetSize;
#else
    rusage r{};check(!getrusage(RUSAGE_SELF,&r));
#ifdef __APPLE__
    return r.ru_maxrss;
#else
    return r.ru_maxrss*1024;
#endif
#endif
}
#ifdef ORIGINAL
#include "../../AST/Gen2/src/ast/core.hpp"
static size_t pack(int,In src,Out dst){
    Tree tree;
    tree.entries.push_back({"sample.bin",src.size(),io::Modified{},false});
    io::MemoryOutput out{dst};
    return tree.encode(out,1,[&](size_t){return src;},nullptr);
}
static void unpack(In src,Out dst){
    Tree tree;
    io::MemoryInput in{src};
    tree.read(in,1);
    check(tree.files.size()==1);
    size_t cursor=0;
    io::restore(in,tree.payload,tree.index,limits,1,nullptr,
        []{return std::make_unique<TreeDecoder>();},nullptr,tree.large,nullptr,tree.ends,
        [&](size_t id,U pos,io::View data,bool last){
            check(id==0 && pos==cursor && data.size()<=dst.size()-cursor);
            std::memcpy(dst.data()+cursor,data.data(),data.size());
            cursor+=data.size();
            check(last==(cursor==dst.size()));
        },true);
    check(cursor==dst.size());
}
#else
#define XXH_INLINE_ALL
#include <xxhash.h>
#include <zstd.h>
#include <lz4.h>
#ifndef LAB_ONLY
#include <brotli/encode.h>
#include <brotli/decode.h>
#include <Ppmd8.h>
#include <Lzma2Enc.h>
#include <Lzma2Dec.h>
#include <libzpaq.h>
namespace libzpaq {void error(const char* msg){throw std::runtime_error(msg);}}
struct Reader:libzpaq::Reader {
    In data;
    int get() override {if(data.empty())return -1;int b=data.front();data=data.subspan(1);return b;}
};
struct Writer:libzpaq::Writer {
    Out data;size_t used=0;
    void put(int c) override {check(used<data.size());data[used++]=B(c);}
};
static const ISzAlloc alloc7={[](ISzAllocPtr,size_t n){return std::malloc(n);},[](ISzAllocPtr,void* p){std::free(p);}};
struct PpmOut {
    IByteOut stream{[](const IByteOut* self,Byte b){
        auto& w=*reinterpret_cast<PpmOut*>(const_cast<IByteOut*>(self));
        check(w.used<w.dst.size());w.dst[w.used++]=b;
    }};
    Out dst;size_t used=0;
};
struct PpmIn {
    IByteIn stream{[](const IByteIn* self)->Byte{
        auto& r=*reinterpret_cast<PpmIn*>(const_cast<IByteIn*>(self));
        check(!r.src.empty());Byte b=r.src.front();r.src=r.src.subspan(1);return b;
    }};
    In src;
};
struct Ppm {
    CPpmd8 p{};
    Ppm(){Ppmd8_Construct(&p);check(Ppmd8_Alloc(&p,32u<<20,&alloc7));}
    ~Ppm(){Ppmd8_Free(&p,&alloc7);}
};
#endif
// Fixed 24-byte lab frame. The method ID fixes all model parameters.
static void put64(B* p,uint64_t v){for(int i=0;i<8;i++)p[i]=B(v>>(8*i));}
static uint64_t get64(const B* p){uint64_t v=0;for(int i=7;i>=0;i--)v=v*256+p[i];return v;}
#ifdef LAB_ONLY
#include "models.hpp"
#endif
static size_t encode(int id,In s,Out d){
    size_t n=d.size();
    if(id==1 || id==2){
        n=ZSTD_compress(d.data(),d.size(),s.data(),s.size(),id==1?1:9);check(!ZSTD_isError(n));return n;
    }
    if(id==3){
        int r=LZ4_compress_default((const char*)s.data(),(char*)d.data(),int(s.size()),int(d.size()));
        check(r>0);return r;
    }
#ifdef LAB_ONLY
    return lab::encode(id,s,d);
#else
    if(id==4){check(BrotliEncoderCompress(6,22,BROTLI_MODE_GENERIC,s.size(),s.data(),&n,d.data()));return n;}
    if(id==5){
        auto c=Lzma2Enc_Create(&alloc7,&alloc7);check(c!=nullptr);
        CLzma2EncProps p;Lzma2EncProps_Init(&p);p.lzmaProps.level=5;p.numTotalThreads=1;
        check(!Lzma2Enc_SetProps(c,&p));d[0]=Lzma2Enc_WriteProperties(c);--n;
        auto r=Lzma2Enc_Encode2(c,nullptr,d.data()+1,&n,nullptr,s.data(),s.size(),nullptr);
        Lzma2Enc_Destroy(c);check(!r);return n+1;
    }
    if(id==6){
        Ppm a;PpmOut out;out.dst=d;a.p.Stream.Out=&out.stream;
        Ppmd8_Init_RangeEnc(&a.p);Ppmd8_Init(&a.p,9,0);
        for(B x:s)Ppmd8_EncodeSymbol(&a.p,x);
        Ppmd8_EncodeSymbol(&a.p,-1);Ppmd8_Flush_RangeEnc(&a.p);return out.used;
    }
    check(id==7);Reader r;Writer w;r.data=s;w.data=d;
    libzpaq::compress(&r,&w,"3",nullptr,nullptr,false);return w.used;
#endif
}
static void decode(int id,In s,Out d){
    size_t n=d.size();
    if(id==1||id==2){check(ZSTD_decompress(d.data(),n,s.data(),s.size())==n);return;}
    if(id==3){check(LZ4_decompress_safe((const char*)s.data(),(char*)d.data(),int(s.size()),int(n))==int(n));return;}
#ifdef LAB_ONLY
    lab::decode(id,s,d);
#else
    if(id==4){check(BrotliDecoderDecompress(s.size(),s.data(),&n,d.data())==BROTLI_DECODER_RESULT_SUCCESS && n==d.size());return;}
    if(id==5){
        check(!s.empty());size_t m=s.size()-1;ELzmaStatus st;
        check(!Lzma2Decode(d.data(),&n,s.data()+1,&m,s[0],LZMA_FINISH_END,&st,&alloc7));
        check(n==d.size() && m==s.size()-1 && st==LZMA_STATUS_FINISHED_WITH_MARK);return;
    }
    if(id==6){
        Ppm a;PpmIn in;in.src=s;a.p.Stream.In=&in.stream;check(Ppmd8_Init_RangeDec(&a.p));Ppmd8_Init(&a.p,9,0);
        for(auto& x:d){int v=Ppmd8_DecodeSymbol(&a.p);check(v>=0);x=B(v);}
        check(Ppmd8_DecodeSymbol(&a.p)==-1);return;
    }
    check(id==7);Reader r;Writer w;r.data=s;w.data=d;libzpaq::decompress(&r,&w);check(w.used==n);
#endif
}
static size_t pack(int id,In s,Out d){
    std::memcpy(d.data(),"FWLAB01",7);d[7]=B(id);put64(d.data()+8,s.size());
    put64(d.data()+16,XXH3_64bits(s.data(),s.size()));
    return 24+encode(id,s,d.subspan(24));
}
static void unpack(In s,Out d){
    check(s.size()>=24 && !std::memcmp(s.data(),"FWLAB01",7) && get64(s.data()+8)==d.size());
    decode(s[7],s.subspan(24),d);
    check(XXH3_64bits(d.data(),d.size())==get64(s.data()+16));
}
#endif
#ifdef LZBENCH_DLL
// Bind only to the frozen local lzbench adapter ABI.
#define FWEXPORT __declspec(dllexport)
#include "codecs.h"
FWEXPORT char* ai(size_t,size_t,size_t){return new char[1];}
FWEXPORT void af(char* p){delete[] p;}
FWEXPORT int64_t ac(char* in,size_t n,char* out,size_t cap,codec_options_t*) try {
    check(cap>=n+25);return pack(21,{(B*)in,n},{(B*)out,cap});
}catch(...){return 0;}
FWEXPORT int64_t ad(char* in,size_t n,char* out,size_t cap,codec_options_t*) try {
    unpack({(B*)in,n},{(B*)out,cap});return cap;
}catch(...){return 0;}
#else
#ifdef LAB_ONLY
static int selftest(){
    std::mt19937 gen(1075);
    unsigned tests=0;
    for(size_t n:{1,4,5,7,127,128,129,255,256,257,131071,131072,131073,262144,524289,1048577}){
        std::vector<B> src(n),dst(n),packed(n+n/4+(1<<20));
        for(int kind=0;kind<4;kind++){
            for(size_t i=0;i<n;++i){
                src[i]=kind==0?B(gen()):kind==1?B(0xe8+(i&1)):kind==2?B(i/128):
                    i<131072?B(gen()):src[i%131072];
            }
            if(n>=5 && kind==3){
                // A raw page can start with the Zstd dictionary magic.
                src[0]=0x37;src[1]=0xa4;src[2]=0x30;src[3]=0xec;
            }
            for(int id=8;id<=21;++id){
                size_t m=pack(id,src,packed);
                std::fill(dst.begin(),dst.end(),0xcd);
                unpack(In(packed).first(m),dst);check(src==dst);
                bool rejected=false;
                try{unpack(In(packed).first(m-1),dst);}catch(const std::runtime_error&){rejected=true;}
                check(rejected);packed[16]^=1;rejected=false;
                try{unpack(In(packed).first(m),dst);}catch(const std::runtime_error&){rejected=true;}
                check(rejected);++tests;
            }
        }
    }
    std::cout<<tests<<" roundtrips plus truncation and checksum checks passed\n";
    return 0;
}
#endif
int main(int argc,char** argv) try {
#ifdef LAB_ONLY
    if(argc==2 && std::string(argv[1])=="--test")return selftest();
#endif
    check(argc==3);
    int id=std::stoi(argv[1]);
#ifdef ORIGINAL
    check(id==0);
#elif defined(LAB_ONLY)
    check(id>=8 && id<=21);
#else
    check(id>=1 && id<=7);
#endif
    std::ifstream f(argv[2],std::ios::binary|std::ios::ate);
    check(f && f.tellg()>0 && f.tellg()<=1024*1024*1024);
    size_t n=size_t(f.tellg());f.seekg(0);
    std::vector<B> src(n),dst(n),packed(n+n/4+(1<<20));
    check(bool(f.read((char*)src.data(),n)));
    auto before=peak();auto start=Tick::now();
    auto m=pack(id,src,packed);auto mid=Tick::now();check(m>0 && m<=packed.size());
    auto encPeak=peak();auto dec=Tick::now();unpack(In(packed).first(m),dst);auto stop=Tick::now();
    auto total=peak();check(src==dst);
    auto ms=[](auto dt){return std::chrono::duration<double,std::milli>(dt).count();};
    std::cout<<argv[2]<<','<<id<<','<<n<<','<<m<<','<<ms(mid-start)<<','<<ms(stop-dec)<<','<<before<<','<<encPeak<<','<<total<<"\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
#endif


