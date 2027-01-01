// Single-worker diagnostics. The original encoder is isolated in fw.dll.
// Use the same optimized Zstd objects as the frozen lzbench executable.
#include "codecs.h"
#define ZSTD_STATIC_LINKING_ONLY
#include <zstd.h>
#include <lz4.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <vector>
#include <memory>
#include <string>
#include <stdexcept>
#include <span>
#include <bit>
#if defined(__AVX2__) || defined(_M_AVX2)
#include <immintrin.h>
#endif
using Byte=unsigned char;
using Input=std::span<const Byte>;
using Output=std::span<Byte>;
using Clock=std::chrono::steady_clock;
namespace fs=std::filesystem;
constexpr size_t limit=4u<<20;
static void expect(bool ok){if(!ok)throw std::runtime_error("invariant");}
static size_t checked(size_t x){
    if(ZSTD_isError(x))throw std::runtime_error(ZSTD_getErrorName(x));
    return x;
}
#include "relocate.hpp"
static void selfTest(){
    constexpr Byte ops[]={0x0f,0xff,0x8b,0x8d,0x89,0xe9,0xe8};
    uint32_t state=131;
    for(unsigned n=0;n<=128;++n)for(unsigned phase=0;phase<64;++phase){
        std::vector<Byte> src(n),vec(n,0xcd);
        for(auto& b:src){state=state*1664525u+1013904223u;b=Byte(state>>24);}
        for(unsigned i=phase;i<n;i+=7){
            src[i]=ops[(i+n)%7];
            if(i+1<n)src[i+1]=src[i]==15?0x85:0x3d;
            if(i+4<n)src[i+4]=0xe8;
            if(i+5<n)src[i+5]=Byte((n%3==2)?55:(n%3)*255);
        }
        auto ref=src;
        addresses<false>(ref,true);
        vectorAddresses<false>(src,vec);
        expect(ref==vec);
        vectorAddresses<true>(vec,vec);
        expect(vec==src);
    }
}
constexpr unsigned modes=79;
static bool vectorMode(unsigned mode){return (mode>=14 && mode<20) || mode==28 || mode==29;}
#include "routing.hpp"
#include "islands.hpp"
#ifdef LAB_PHASE
using Times=std::array<unsigned long long,9>;
static thread_local Times spans{};
extern "C" unsigned long long labClock(){
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}
extern "C" void labSpan(unsigned i,unsigned long long start){spans[i]+=labClock()-start;}
#define MEASURE_STEP(i,action) do {auto stamp=labClock();action;labSpan(i,stamp);} while(false)
#endif
#include "mix.hpp"
#ifdef LAB_SEGMENTS
#include "targets.hpp"
#include "filtered.hpp"
#endif
struct Codec {
#ifdef LAB_SEGMENTS
    static constexpr unsigned last=603;
#else
    static constexpr unsigned last=326;
#endif
    std::vector<uint32_t> positions;
    std::unique_ptr<ZSTD_CCtx,decltype(&ZSTD_freeCCtx)> enc{ZSTD_createCCtx(),ZSTD_freeCCtx};
    std::unique_ptr<ZSTD_DCtx,decltype(&ZSTD_freeDCtx)> dec{ZSTD_createDCtx(),ZSTD_freeDCtx};
    std::vector<Byte> scratch=std::vector<Byte>(limit);
    codec_options_t opt{0,0,ai(limit,0,0),1};
    ~Codec(){af(opt.work_mem);}
    Codec(){expect(enc && dec && opt.work_mem);}
    size_t pack(unsigned mode,Input s,Output dst,bool parallel=false){
#ifdef LAB_SEGMENTS
        if(mode>=447 && mode<=603){
            return filtered::pack(mode,enc.get(),positions,scratch,s,dst,parallel);
        }
#endif
        if(mode>=234 && mode<=last)return mix::seal(enc.get(),positions,s,dst,mode==234?219:mode,214,parallel);
        if(mode>=231 && mode<=233)mode=214;
        if(mode>=215 && mode<=230)return mix::seal(enc.get(),positions,s,dst,mode,214,parallel);
        if(mode>=206 && mode<=214)return mix::seal(enc.get(),positions,s,dst,195,mode,parallel);
        if(mode==79)return packProfile(enc.get(),s,dst);
        if(mode==151)return mix::seal(enc.get(),positions,s,dst);
        if(mode==178 || mode==179)return mix::seal(enc.get(),positions,s,dst,mode==178?169:175);
        if((mode>=180 && mode<=203) || mode==205)return mix::seal(enc.get(),positions,s,dst,mode);
        if(mode==152)return mix::seal<16384>(enc.get(),positions,s,dst);
        if(mode==153)return mix::seal<131072>(enc.get(),positions,s,dst);
        if(mode==148 || mode==149){
            auto profile=selectProfile(s);
            mode=profile==42?139:profile==74?(mode==148?98:88):profile;
        }
        dst[0]=Byte(mode);
        auto d=dst.subspan(1);
        if(mode>=139 && mode<=147){
            const size_t slots=mode==139?1u<<14:1u<<17;
            if(positions.size()<slots)positions.resize(slots);
            return 1+islands::pack(mode,s,d,positions);
        }
        if(mode==0){
            auto n=ac((char*)s.data(),s.size(),(char*)d.data(),d.size(),&opt);
            expect(n>0 && size_t(n)<=d.size());return 1+n;
        }
        if(mode==5){
            auto n=LZ4_compress_default((const char*)s.data(),(char*)d.data(),int(s.size()),int(d.size()));
            expect(n>0);return size_t(n)+1;
        }
        if(mode==6){std::memcpy(d.data(),s.data(),s.size());return 1+s.size();}
        if(vectorMode(mode)){
            auto bytes=Output(scratch).first(s.size());
            vectorAddresses<false>(s,bytes);s=bytes;
        }else if(mode>=10 && mode<14){
            auto bytes=Output(scratch).first(s.size());
            std::memcpy(bytes.data(),s.data(),s.size());
            addresses<false>(bytes,mode>=12);s=bytes;
        }
        checked(ZSTD_CCtx_reset(enc.get(),ZSTD_reset_session_and_parameters));
        auto set=[&](ZSTD_cParameter key,int val){checked(ZSTD_CCtx_setParameter(enc.get(),key,val));};
        if((mode>=81 && mode<=138) || (mode>=154 && mode<=177)){
            set(ZSTD_c_compressionLevel,1);
            set(ZSTD_c_windowLog,22);
            set(ZSTD_c_literalCompressionMode,ZSTD_lcm_huffman);
            if(mode>=166){
                set(ZSTD_c_hashLog,17);
                set(ZSTD_c_minMatch,4);
                set(ZSTD_c_targetLength,80+mode-166);
            }else if(mode>=154){
                set(ZSTD_c_hashLog,16+(mode-154)/6);
                set(ZSTD_c_minMatch,4);
                set(ZSTD_c_targetLength,74+(mode-154)%6);
            }else if(mode>=111){
                set(ZSTD_c_hashLog,16+(mode-111)/14);
                set(ZSTD_c_minMatch,5);
                set(ZSTD_c_targetLength,60+(mode-111)%14);
            }else if(mode<99){
                set(ZSTD_c_hashLog,16+(mode-81)/9);
                set(ZSTD_c_minMatch,5);
                set(ZSTD_c_targetLength,51+(mode-81)%9);
            }else{
                set(ZSTD_c_hashLog,16+(mode-99)/6);
                set(ZSTD_c_minMatch,5+(mode-99)%3);
                set(ZSTD_c_targetLength,2+((mode-99)/3)%2);
            }
            return 1+checked(ZSTD_compress2(enc.get(),d.data(),d.size(),s.data(),s.size()));
        }
        if(mode>=53 && mode<=75){
            set(ZSTD_c_literalCompressionMode,ZSTD_lcm_huffman);
            mode-=mode<62?9:32;
        }
        if(mode>=76){
            if(mode==76)set(ZSTD_c_literalCompressionMode,ZSTD_lcm_uncompressed);
            set(ZSTD_c_hashLog,mode==76?16:mode==77?15:17);
            mode=20;
        }
        constexpr int levels[]={0,1,2,3,4,0,0,1,1,1,1,4,1,4,1,4,1,1,2,3,
                                1,4,1,1,1,1,1,1,1,1};
        set(ZSTD_c_compressionLevel,mode>=30?1:levels[mode]);
        if(mode>=44){
            set(ZSTD_c_windowLog,22);
            set(ZSTD_c_hashLog,15+(mode-44)%3);
            set(ZSTD_c_minMatch,7);
            set(ZSTD_c_targetLength,47+(mode-44)/3);
        }else if(mode>=30){
            const auto group=mode-30;
            set(ZSTD_c_windowLog,22);
            set(ZSTD_c_hashLog,group<6 || group==12?16:18);
            set(ZSTD_c_minMatch,group%6<3?7:6);
            set(ZSTD_c_targetLength,group<12?41+(group%6):2);
        }else if(mode>=20){
            // Vary window independently of search work. Compare long and short keys.
            set(ZSTD_c_windowLog,mode==21?19:22);
            if(mode>=22){
                constexpr int hashes[]={16,18,14,16,16,14,16,16};
                constexpr int lengths[]={7,7,6,6,5,5,7,6};
                set(ZSTD_c_hashLog,hashes[mode-22]);
                set(ZSTD_c_minMatch,lengths[mode-22]);
            }
        }
        if(mode==16 || mode==17)mode-=9;
        if(mode>=7 && mode<=9){
            set(ZSTD_c_strategy,mode==7?ZSTD_fast:ZSTD_dfast);
            set(ZSTD_c_minMatch,6);set(ZSTD_c_hashLog,mode==9?17:15);
            if(mode!=7)set(ZSTD_c_chainLog,13);
        }
        return 1+checked(ZSTD_compress2(enc.get(),d.data(),d.size(),s.data(),s.size()));
    }
    void unpack(Input s,Output d,unsigned tune=0){
#ifdef LAB_SEGMENTS
        if(s.size()>10 && s[0]>=224 && s[0]<=249){
            return filtered::unpack(tune,dec.get(),scratch,s,d);
        }
#endif
        if(tune>=234 && tune<=last)tune=232;
        if(tune>=215 && tune<=233){
            if(tune>=231 && s.size()>10 && s[0]==151 && s[9]!=139)
                return mix::open(dec.get(),s,d,tune);
            tune=214;
        }
        if(!s.empty() && s[0]==151){
            if(tune>=207 && tune<=214 && s.size()>=13 && s[9]==139){
                if(islands::get(s.data()+10)==0)return flat::open(s,d,tune);
                if(tune>=213)return flat::restoreGaps(s,d);
            }
            if(tune==152)return mix::open<16384>(dec.get(),s,d);
            if(tune==153)return mix::open<131072>(dec.get(),s,d);
            return mix::open(dec.get(),s,d);
        }
        expect(!s.empty());const auto mode=s[0];s=s.subspan(1);
        if(mode>=139 && mode<=147){
            islands::decode(s,d);
        }else if(mode==0){
            expect(ad((char*)s.data(),s.size(),(char*)d.data(),d.size(),&opt)==int64_t(d.size()));
        }else if(mode==5){
            expect(LZ4_decompress_safe((const char*)s.data(),(char*)d.data(),int(s.size()),int(d.size()))==int(d.size()));
        }else if(mode==6){
            expect(d.size()==s.size());std::memcpy(d.data(),s.data(),s.size());
        }else{
            expect(mode<modes || (mode>=81 && mode<=138) || (mode>=154 && mode<=177));
            expect(checked(ZSTD_decompressDCtx(dec.get(),d.data(),d.size(),s.data(),s.size()))==d.size());
            if(vectorMode(mode))vectorAddresses<true>(d,d);
            else if(mode>=10 && mode<14)addresses<true>(d,mode>=12);
        }
    }
};
#include "full.hpp"
#ifdef LAB_SEGMENTS
#include "target-check.hpp"
#include "inverse-profile.hpp"
#include "operand-test.hpp"
#include "target-audit.hpp"
#endif
#include "coverage.hpp"
static void testProfiles(){
#ifdef LAB_SEGMENTS
    {
        Codec test;
        for(size_t n:{4096u,16383u,16384u,16385u,131073u,4194304u}){
            std::vector<Byte> s(n),buf(n+n/8+256),out(n);
            for(size_t i=0;i+8<=n;i+=8){
                s[i]=232;s[i+1]=Byte(i);s[i+2]=Byte(i>>8);
                s[i+3]=Byte(i>>16);s[i+4]=(i&8)?255:0;
            }
            for(unsigned mode:{466,485,486,487,488,489,490,507,534,548,549,550,551,
                552,553,554,555,556,557,558,559,560,561,562,563,564,565,566,567,568,569,570,
                571,572,573,574,575,577,578,579,580,581,582,583,584,585,586,587,588,589,590,
                591,592,593,594,595,596,597,598,599,600,601,602,603}){
                auto len=test.pack(mode,s,buf);
                expect(buf[0]==243);
                auto payload=Input(buf).first(len);
                test.unpack(payload,out,mode);
                expect(s==out);
                auto reject=[&](Input input,Output output){
                    try{test.unpack(input,output,mode);}
                    catch(const std::runtime_error&){return;}
                    expect(false);
                };
                reject(payload.first(len-1),out);
                reject(payload,Output(out).first(n-1));
                buf[9]^=1;reject(payload,out);buf[9]^=1;
                buf[1]^=1;reject(payload,out);buf[1]^=1;
            }
        }
    }
#endif
    Codec codec;
    for(size_t offset=0;offset<64;++offset)for(size_t tail:{0u,1u,6u,7u,31u,63u,64u}){
        const size_t n=4096+tail;
        std::vector<Byte> src(n),dst(n+128);
        for(size_t i=0;i<n;++i)src[i]=Byte(1+(i%255));
        auto digest=XXH3_64bits(src.data(),n);
        for(unsigned mode:{209,210,211}){
            std::fill(dst.begin(),dst.end(),Byte(0));
            uint64_t observed=0;
            expect(flat::dispatch<true>(mode,src,dst.data()+offset+1,observed));
            expect(observed==digest && !std::memcmp(dst.data()+offset+1,src.data(),n));
            expect(!dst[offset] && !dst[offset+1+n]);
        }
    }
    for(size_t len:{1u,32u,39u,240u,241u,256u,1000u,1024u,1025u,1030u,1031u,
                    1056u,2047u,2048u,2049u,131072u,4194304u}){
        std::vector<Byte> src(len),ref(len+13),packed(len+13),restored(len);
        uint32_t state=44117;
        for(auto& b:src){state=1664525u*state+1013904223u;b=Byte(state>>24);}
        for(unsigned pattern=0;pattern<3;++pattern){
            if(pattern==1 && len>=128){
                src[0]=0;
                std::memcpy(src.data()+len-64,src.data(),61);
            }
            if(pattern==2)std::fill(src.begin(),src.end(),0);
            std::vector<uint32_t> slots(flat::entries);
            auto n=islands::pack(139,src,Output(ref).subspan(10),slots)+10;
            ref[0]=151;ref[9]=139;
            auto digest=XXH3_64bits(src.data(),len);
            for(unsigned j=0;j<8;++j)ref[1+j]=Byte(digest>>(8*j));
            for(unsigned m=206;m<=214;++m){
                auto bytes=flat::seal(src,packed,slots,m);
                expect(bytes==n && !std::memcmp(packed.data(),ref.data(),n));
                std::fill(restored.begin(),restored.end(),Byte(0xcd));
                codec.unpack(Input(packed).first(bytes),restored,m);
                expect(restored==src);
                packed[bytes-1]^=1;
                bool rejected=false;
                try{codec.unpack(Input(packed).first(bytes),restored,m);}
                catch(const std::runtime_error&){rejected=true;}
                expect(rejected);
            }
        }
    }
    for(size_t n:{4096u,32768u,131071u,131072u,131073u,262145u,4194304u}){
        std::vector<Byte> src(n),packed(1+ZSTD_compressBound(n)+9),restored(n),exact;
        uint32_t seed=1;
        for(size_t i=0;i<n;++i){
            seed=seed*1664525u+1013904223u;
            src[i]=i>8191 && (i%19<9)?src[i-8191]:Byte(seed>>28);
        }
        expect(selectProfile(src)==74);
        std::vector<Byte> five;
        for(unsigned m=179;m<=Codec::last;++m){
            if(m==280)continue;
            if(m==204 || (m>205 && m<215) || (m>=231 && m<=233))continue;
            auto len=codec.pack(m,src,packed);
            size_t extra=0;
#ifdef LAB_SEGMENTS
            if(packed[0]>=238)extra=targets::mapBytes(447+packed[0]-224,n);
#endif
            expect(packed[9+extra]==175);
            if(m==179)exact.assign(packed.begin(),packed.begin()+len);
            if(m<219)expect(len==exact.size() && !std::memcmp(packed.data(),exact.data(),len));
            if(m==219)five.assign(packed.begin(),packed.begin()+len);
            if(m==223 || m==234)expect(len==five.size() && !std::memcmp(packed.data(),five.data(),len));
            if(m==255)expect(len==five.size() && !std::memcmp(packed.data(),five.data(),len));
            if(m==259)expect(len==exact.size() && !std::memcmp(packed.data(),exact.data(),len));
            std::fill(restored.begin(),restored.end(),Byte(0xcd));
            codec.unpack(Input(packed).first(len),restored);
            expect(restored==src);
        }
        if(n>=262145){
            std::vector<Byte> longRuns(n);
            for(size_t i=0;i<n;++i)longRuns[i]=i<131072?Byte(i%83):src[i];
            expect(selectProfile(longRuns)==74);
            auto len=codec.pack(314,longRuns,packed);
            codec.unpack(Input(packed).first(len),restored,314);
            expect(restored==longRuns);
            for(auto& v:longRuns)v=Byte(65+v%24);
            expect(selectProfile(longRuns)==77);
            auto bytes=codec.pack(232,longRuns,packed);
            std::vector<Byte> ref(packed.begin(),packed.begin()+bytes);
            for(unsigned m:{313,314}){
                auto next=codec.pack(m,longRuns,packed);
                expect(next==bytes && !std::memcmp(ref.data(),packed.data(),bytes));
            }
        }
        for(unsigned m:{315,316,317}){
            auto bytes=codec.pack(285,src,packed);
            std::vector<Byte> ref(packed.begin(),packed.begin()+bytes);
            expect(codec.pack(m,src,packed)==bytes && !std::memcmp(ref.data(),packed.data(),bytes));
            codec.unpack(Input(packed).first(bytes),restored,m);
            expect(restored==src);
        }
        for(unsigned m=277;m<=279;++m){
            auto bytes=codec.pack(267+2*(m-277),src,packed);
            std::vector<Byte> ref(packed.begin(),packed.begin()+bytes);
            expect(codec.pack(m,src,packed)==bytes && !std::memcmp(ref.data(),packed.data(),bytes));
        }
        for(unsigned m:{231,232,233}){
            auto len=codec.pack(m,src,packed);
            expect(len==exact.size() && !std::memcmp(packed.data(),exact.data(),len));
            std::fill(restored.begin(),restored.end(),Byte(0xcd));
            codec.unpack(Input(packed).first(len),restored,m);
            expect(restored==src);
            auto reject=[&](size_t count,size_t capacity){
                bool rejected=false;
                try {codec.unpack(Input(packed).first(count),Output(restored).first(capacity),m);}
                catch(const std::runtime_error&){rejected=true;}
                expect(rejected);
            };
            reject(len-1,n);
            packed.push_back(0);
            reject(len+1,n);
            reject(len,n-1);
            packed[1]^=1;
            reject(len,n);
            packed[1]^=1;
        }
        if(n==131072){
            // Exercise the 10-bit generation rollover on a repeated input.
            codec.pack(261,src,packed);
            for(unsigned j=0;j<1025;++j){
                auto len=codec.pack(205,src,packed);
                expect(len==exact.size() && !std::memcmp(exact.data(),packed.data(),len));
            }
        }
    }
    for(size_t n:{12u,13u,64u,511u,4097u,131071u,131072u,131073u,4194304u}){
        std::vector<Byte> src(n),packed(1+ZSTD_compressBound(n)),restored(n);
        uint32_t rng=734031;
        for(size_t i=0;i<n;++i){
            rng=1664525u*rng+1013904223u;
            src[i]=i>=257 && (i%17)<(i/307%14+3)?src[i-257]:Byte(rng>>24);
        }
        std::vector<Byte> exact;
        for(unsigned mode=154;mode<=187;++mode){
            auto len=codec.pack(mode,src,packed);
            if(mode==179)exact.assign(packed.begin(),packed.begin()+len);
            if(mode>=180)expect(len==exact.size() && !std::memcmp(exact.data(),packed.data(),len));
            std::fill(restored.begin(),restored.end(),Byte(0xcd));
            codec.unpack(Input(packed).first(len),restored);
            expect(src==restored);
        }
    }
    for(size_t n=0;n<2048;++n){
        std::vector<Byte> src(n),packed(n+4),restored(n,0xcd);
        unsigned stride=1+unsigned(n%71);
        for(unsigned i=0;i<n;++i)src[i]=Byte((i%stride)*32);
        if(n>120)src[97]=1;
        for(unsigned method=139;method<=147;++method){
            auto len=codec.pack(method,src,packed);
            std::fill(restored.begin(),restored.end(),Byte(0xcd));
            codec.unpack(Input(packed).first(len),restored);
            expect(src==restored);
        }
    }
    for(size_t len:{1u,31u,4095u,4096u,131071u,131072u,131073u,1825920u,4194304u}){
        std::vector<Byte> src(len),packed(len+1024),dst(len);
        for(size_t i=0;i<len;++i)src[i]=Byte((i/211+i%79)%31);
        for(unsigned mode:{81,84,88,89,93,98,111,138,148,149}){
            auto n=codec.pack(mode,src,packed);
            std::fill(dst.begin(),dst.end(),Byte(0xcd));
            codec.unpack(Input(packed).first(n),dst);
            expect(dst==src);
        }
    }
    {
        std::vector<Byte> src(2048),packed(2052),dst(2048);
        auto n=codec.pack(139,src,packed);
        expect(n>=13 && islands::get(packed.data()+1)>0);
        auto rejects=[&](size_t count){
            try{codec.unpack(Input(packed).first(count),dst);}
            catch(const std::runtime_error&){return true;}
            return false;
        };
        for(size_t i=0;i<n;++i)expect(rejects(i));
        for(size_t field:{1u,4u,7u,10u}){
            auto old=islands::get(packed.data()+field);
            islands::put(packed.data()+field,0xffffff);
            expect(rejects(n));
            islands::put(packed.data()+field,old);
        }
    }
    for(unsigned mode:{1,42,74,77}){
        size_t len=mode==1?4095:limit;
        std::vector<Byte> src(len),autoFrame(len+1024),explicitFrame(len+1024),dst(len);
        uint32_t state=317;
        for(auto& b:src){
            state=state*1664525u+1013904223u;
            b=mode==42?Byte(state>>24):mode==77?Byte('A'+(state>>28)):Byte(state>>28);
        }
        expect(selectProfile(src)==mode);
        if(mode==42){
            std::memcpy(src.data()+300000,src.data(),190000);
            std::memcpy(src.data()+900000,src.data()+2000,60000);
            expect(selectProfile(src)==42);
        }
        auto n=codec.pack(79,src,autoFrame);
        auto m=codec.pack(mode,src,explicitFrame);
        expect(n==m && std::memcmp(autoFrame.data(),explicitFrame.data(),n)==0);
        codec.unpack(Input(autoFrame).first(n),dst);
        expect(src==dst);
        auto ref=codec.pack(149,src,explicitFrame);
        auto wrapped=codec.pack(151,src,autoFrame);
        expect(ref+9==wrapped && !std::memcmp(autoFrame.data()+9,explicitFrame.data(),ref));
        for(unsigned tune:{152,153}){
            auto bytes=codec.pack(tune,src,explicitFrame);
            expect(bytes==wrapped && !std::memcmp(autoFrame.data(),explicitFrame.data(),bytes));
            std::fill(dst.begin(),dst.end(),Byte(0xcd));
            codec.unpack(Input(autoFrame).first(bytes),dst,tune);
            expect(src==dst);
        }
        std::fill(dst.begin(),dst.end(),Byte(0xcd));
        codec.unpack(Input(autoFrame).first(wrapped),dst);
        expect(src==dst);
        for(size_t i:{size_t(1),wrapped-1}){
            autoFrame[i]^=1;
            bool rejected=false;
            try{codec.unpack(Input(autoFrame).first(wrapped),dst);}
            catch(const std::runtime_error&){rejected=true;}
            expect(rejected);autoFrame[i]^=1;
        }
    }
}
#include "replay.hpp"
#ifdef LAB_SEGMENTS
#include "write-audit.hpp"
extern "C" void resetOverlap();
extern "C" void dumpOverlap(const char*,unsigned,unsigned,size_t);
static void historyFrame(const char* label,unsigned block,Codec& codec,Input src,Output packed,Output dst){
    unsigned route=selectProfile(src);
    if(route!=74 && route!=77)return;
    auto bytes=codec.pack(345,src,packed);
    std::vector<Byte> ref(packed.begin(),packed.begin()+bytes);
    expect(codec.pack(347,src,packed)==bytes && !std::memcmp(packed.data(),ref.data(),bytes));
    std::fill(dst.begin(),dst.end(),Byte(0xcd));
    codec.unpack(packed.first(bytes),dst,347);
    expect(!std::memcmp(src.data(),dst.data(),src.size()));
    auto& tr=writeAudit::trace;
    for(unsigned i=0;i<18;++i){
        const auto& c=tr.totals[i];
        printf("%s,%u,%u,%zu,%u,%u,%u,%u,%u,%llu,%llu,%llu,%llu,%llu,%llu\n",
            label,block,route,bytes,tr.pairs,tr.direct,tr.repeat,tr.backfills,i,
            c.writes,c.identicalKey,c.uses,c.matched,c.shortHits,c.substitute);
    }
}
#endif
#ifdef LAB_ABLATE
#include "ablate-run.hpp"
#endif
int main(int argc,char**argv)try{
    selfTest();
#ifdef LAB_SEGMENTS
    targets::check();
    if(argc==1)operandTest::verify();
    if(argc==3 && std::string_view(argv[2])=="--operand")return operandTest::run<491,504>(argv[1]);
    if(argc==3 && std::string_view(argv[2])=="--ends")return operandTest::run<505,516>(argv[1]);
    if(argc==3 && std::string_view(argv[2])=="--batches")return operandTest::run<517,532>(argv[1]);
    if(argc==3 && std::string_view(argv[2])=="--pipeline")return operandTest::run<533,544>(argv[1]);
    if(argc>=3 && std::string_view(argv[1])=="--target-check")return targetCheck(argc,argv);
    if(argc>=3 && std::string_view(argv[1])=="--scan-check")return targetCheck(argc,argv);
    if(argc>=3 && std::string_view(argv[1])=="--density-check")return targetCheck(argc,argv);
    if(argc>=3 && std::string_view(argv[1])=="--extent-check")return targetCheck(argc,argv);
    if(argc>=3 && std::string_view(argv[1])=="--overlap-check")return targetCheck(argc,argv);
    if(argc>=3 && std::string_view(argv[1])=="--scan-audit")return targetAudit(argc,argv);
#ifdef _WIN32
    if(argc==2 && std::string_view(argv[1])=="--scan-guard")return operandTest::guard();
#endif
    if(argc==3 && std::string_view(argv[2])=="--inverse-profile")return inverseProfile::run(argv[1]);
#endif
    if(argc==1){testProfiles();return 0;}
    if(argc==3 && std::string_view(argv[2])=="--inventory")return inventory(argv[1]);
    if(argc==5 && (std::string_view(argv[2])=="--peak" || std::string_view(argv[2])=="--peak-hard" ||
                   std::string_view(argv[2])=="--peak-easy"))
        return fullBenchmark(argv[1],std::stoul(argv[3]),argv[2],std::stoul(argv[4]));
    if(argc==3 && std::string_view(argv[2])=="--coverage")return coverage::run(argv[1]);
    if(argc==4)return fullBenchmark(argv[1],std::stoul(argv[3]),argv[2]);
    const bool sparse=argc==3 && std::string_view(argv[2])=="--sparse";
    const bool project=argc==3 && std::string_view(argv[2])=="--project";
#ifdef LAB_ABLATE
    const bool removing=argc==3 && std::string_view(argv[2])=="--ablate";
#else
    constexpr bool removing=false;
#endif
    const bool overlapTest=argc==3 && std::string_view(argv[2])=="--overlap";
    const bool history=overlapTest || (argc==3 && std::string_view(argv[2])=="--history");
    if(history)expect(Codec::last>=347);
    const bool replay=removing || history || (argc==3 && std::string_view(argv[2])=="--replay");
    const bool bisectTest=argc==3 && std::string_view(argv[2])=="--bisect";
    const bool contTest=argc==3 && std::string_view(argv[2])=="--continuation";
    const bool conflictTest=contTest || (argc==3 && std::string_view(argv[2])=="--conflicts");
    const bool extentTest=conflictTest || (argc==3 && std::string_view(argv[2])=="--extent");
    const bool spacingTest=extentTest || (argc==3 && std::string_view(argv[2])=="--probe-spacing");
    const bool keyTileTest=spacingTest || (argc==3 && std::string_view(argv[2])=="--tile-keys");
    const bool tileTest=keyTileTest || (argc==3 && std::string_view(argv[2])=="--tiles");
    const bool targetsTest=tileTest || (argc==3 && std::string_view(argv[2])=="--targets");
    const bool packedTest=targetsTest || (argc==3 && std::string_view(argv[2])=="--packed");
    const bool textIndexTest=packedTest || (argc==3 && std::string_view(argv[2])=="--text-index");
    const bool chainTest=textIndexTest || (argc==3 && std::string_view(argv[2])=="--chain");
    const bool centerTest=chainTest || (argc==3 && std::string_view(argv[2])=="--center");
    const bool denseTest=centerTest || (argc==3 && std::string_view(argv[2])=="--dense");
    const bool anchorsTest=denseTest || (argc==3 && std::string_view(argv[2])=="--anchors");
    const bool fillTest=anchorsTest || (argc==3 && std::string_view(argv[2])=="--backfill");
    const bool segmentTest=fillTest || bisectTest || (argc==3 && std::string_view(argv[2])=="--segments");
    if(segmentTest)expect(Codec::last>=336);
    const bool splitTest=segmentTest || (argc==3 && std::string_view(argv[2])=="--partition");
    const bool reusewordTest=argc==3 && std::string_view(argv[2])=="--reuseword";
    const bool pairsTest=argc==3 && std::string_view(argv[2])=="--pairs";
    const bool shortTest=replay || (argc==3 && std::string_view(argv[2])=="--short-keys");
    const bool fractionTest=splitTest || reusewordTest || pairsTest || shortTest || (argc==3 && std::string_view(argv[2])=="--fraction");
    const bool widthTest=fractionTest || (argc==3 && std::string_view(argv[2])=="--widths");
    const bool tieTest=widthTest || (argc==3 && std::string_view(argv[2])=="--ties");
    const bool priceTest=tieTest || (argc==3 && std::string_view(argv[2])=="--prices");
    const bool edgeTest=priceTest || (argc==3 && std::string_view(argv[2])=="--edges");
    const bool matchTest=edgeTest || (argc==3 && std::string_view(argv[2])=="--matches");
    const bool exactTest=matchTest || (argc==3 && std::string_view(argv[2])=="--present");
    const bool slotTest=exactTest || (argc==3 && std::string_view(argv[2])=="--slots");
    const bool ahead=slotTest || (argc==3 && std::string_view(argv[2])=="--ahead");
    const bool windows=ahead || (argc==3 && std::string_view(argv[2])=="--windows");
    const bool flanks=windows || (argc==3 && std::string_view(argv[2])=="--flanks");
    const bool weave=flanks || project || (argc==3 && std::string_view(argv[2])=="--weave");
    expect(argc==2 || sparse || weave || (argc==3 && std::string_view(argv[2])=="--all"));
    Codec codec;
    std::vector<Byte> src(limit),dst(limit),packed(limit+limit/8);
    auto us=[](auto duration){return std::chrono::duration<double,std::micro>(duration).count();};
    if(overlapTest)puts("set,block,route,bytes,run,dist,lane,direct,matched,offset,hit,longer,reach,clear,merges,partial,bits,offsetWins");
    else if(history)puts("set,block,route,bytes,pairs,direct,repeat,backfills,group,writes,identical,uses,matched,short,substitute");
    else if(removing)puts("set,block,profile,test,bytes,commands,matched,removed,omitted,changed,raw,discarded,blocks");
    else if(replay)puts("set,block,bits,bytes,pairs,repeats,hits,misses,possible,direct,two_way,larger,lost");
    else puts("set,block,trial,mode,bytes,enc_us,dec_us");
    constexpr unsigned screen[]={0,1,4,22,23,42,45,53,54,55,56,57,58,59,60,61,
                                 62,63,64,65,66,67,68,69,70,71,72,73,74,75,76,77,78};
    constexpr unsigned validation[]={0,1,4,22,54};
    constexpr unsigned islandsModes[]={0,1,4,6,79,139,140,141,142,143,144,145,146,147};
    constexpr unsigned projections[]={0,1,4,79,84,88,89,93,97,98,
            111,112,113,114,115,116,117,118,119,120,121,122,123,124,
            125,126,127,128,129,130,131,132,133,134,135,136,137,138};
    constexpr unsigned weaveModes[]={0,1,4,79,81,82,83,84,85,86,87,88,89,90,91,92,93,94,95,96,97,98,
                                     99,100,101,102,103,104,105,106,107,108,109,110};
    std::array<unsigned,modes> all{};
    std::iota(all.begin(),all.end(),0u);
    std::span<const unsigned> mainModes=screen;
    constexpr unsigned flankModes[]={0,1,4,79,84,88,89,93,97,98,154,155,156,157,158,159,160,161,162,163,164,165};
    constexpr unsigned windowModes[]={0,1,4,79,93,97,98,161,164,166,167,168,169,170,171,172,173,174,175,176,177};
    constexpr unsigned aheadModes[]={179,180,181,182,183,184,185,186,187};
    constexpr unsigned slotModes[]={179,188,189,190,191,192,193,194};
    constexpr unsigned exactModes[]={179,188,189,192,195,196,197,198,199,200,201,202};
    constexpr unsigned matchModes[]={214,215,216,217,218,219,220,221,222};
    constexpr unsigned edgeModes[]={214,219,223,224,225,226,227,228,229,230};
    constexpr unsigned priceModes[]={232,234,235,236,237,238,239,240,241,242};
    constexpr unsigned tieModes[]={232,234,243,244,245,246,247,248,249,250,251,252};
    constexpr unsigned widthModes[]={232,234,253,254,255,256,257,258,259,260,261,262,263,264};
    constexpr unsigned fractionModes[]={232,264,265,266,267,268,269,270,271,272,273,274,275,276};
    constexpr unsigned shortModes[]={232,277,278,279,281,282,283,284,285,286,287,288,289,290};
    constexpr unsigned pairsModes[]={232,278,285,291,292,293,294,295,296,297,298,299,300,301,302};
    constexpr unsigned reusewordModes[]={232,278,285,303,304,305,306,307,308,309,310,311,312};
    constexpr unsigned splitModes[]={316,285,318,319,320,321,322,323,324,325,326};
    constexpr unsigned segmentModes[]={316,318,319,327,328,329,330,331,332,333,334,335,336};
    constexpr unsigned bisectModes[]={316,318,336,337,338,339,340,341,342,343,344,345,346};
    constexpr unsigned fillModes[]={345,348,349,350,351,352,353,354,355,356,357,358,359,360,361};
    constexpr unsigned anchorsModes[]={345,362,363,364,365,366,367,368,369,370,371,372,373,374,375};
    constexpr unsigned denseModes[]={345,376,377,378,379,380,381,382,383,384,385,386,387,388,389};
    constexpr unsigned centerModes[]={345,371,372,384,390,391,392,393,394,395,396,397,398,399,400,401,402,403};
    constexpr unsigned chainModes[]={345,404,405,406,407,408,409,410,411,412,413,414,415,416,417};
    constexpr unsigned textIndexModes[]={345,404,405,406,418,419,420,421,422,423,424,425,426,427,428,429,430,431,432};
    constexpr unsigned packedModes[]={420,433,434,435,436,437,438,439,440,441,442,443,444,445,446};
    constexpr unsigned targetsModes[]={420,447,448,449,450,451,452,453,454,455,456,457,458,459,460};
    constexpr unsigned tileModes[]={420,450,457,461,462,463,464,465,466,467,468,469,470,471,472};
    constexpr unsigned keyTileModes[]={420,466,468,473,474,475,476,477,478,479,480,481,482,483,484};
    constexpr unsigned spacingModes[]={548,552,553,554,555,556,557,558,559,560,561,562,563,564,565};
    constexpr unsigned extentModes[]={548,566,567,568,569,570,571,572,573,574,575};
    constexpr unsigned conflictModes[]={573,577,578,579,580,581,582,583,584,585,586,587,588,589,590};
    constexpr unsigned contModes[]={573,584,591,592,593,594,595,596,597,598,599,600,601,602,603};
    if(contTest)mainModes=contModes;
    else if(conflictTest)mainModes=conflictModes;
    else if(extentTest)mainModes=extentModes;
    else if(spacingTest)mainModes=spacingModes;
    else if(keyTileTest)mainModes=keyTileModes;
    else if(tileTest)mainModes=tileModes;
    else if(targetsTest)mainModes=targetsModes;
    else if(packedTest)mainModes=packedModes;
    else if(textIndexTest)mainModes=textIndexModes;
    else if(chainTest)mainModes=chainModes;
    else if(centerTest)mainModes=centerModes;
    else if(denseTest)mainModes=denseModes;
    else if(anchorsTest)mainModes=anchorsModes;
    else if(fillTest)mainModes=fillModes;
    else if(bisectTest)mainModes=bisectModes;
    else if(segmentTest)mainModes=segmentModes;
    else if(splitTest)mainModes=splitModes;
    else if(reusewordTest)mainModes=reusewordModes;
    else if(pairsTest)mainModes=pairsModes;
    else if(shortTest)mainModes=shortModes;
    else if(fractionTest)mainModes=fractionModes;
    else if(widthTest)mainModes=widthModes;
    else if(tieTest)mainModes=tieModes;
    else if(priceTest)mainModes=priceModes;
    else if(edgeTest)mainModes=edgeModes;
    else if(matchTest)mainModes=matchModes;
    else if(exactTest)mainModes=exactModes;
    else if(slotTest)mainModes=slotModes;
    else if(ahead)mainModes=aheadModes;
    else if(windows)mainModes=windowModes;
    else if(flanks)mainModes=flankModes;
    else if(sparse)mainModes=islandsModes;
    else if(project)mainModes=projections;
    else if(weave)mainModes=weaveModes;
    else if(argc==3)mainModes=all;
    for(unsigned extra:{0u,1u,2u})for(auto name:{"01-easy","02-medium","03-hard","04-random"}){
        if(extra && argc==3)continue;
        if(sparse && std::string_view(name)<"03-hard")continue;
        if(weave && std::string_view(name)=="04-random")continue;
        const auto selected=extra?std::span<const unsigned>(validation):mainModes;
        const auto count=unsigned(selected.size());
        auto samples=!sparse && std::string_view(name)=="04-random"?2u:16u;
        if(extra)samples=extra==2?10u:14u;
        for(unsigned i=0;i<samples;++i){
            const auto index=extra==2?(i<4?i:4+i%2):extra?4+i%7:i%4;
            auto file=fs::path(argv[1])/name/((index<10?"000":"00")+std::to_string(index)+".bin");
            std::ifstream stream(file,std::ios::binary|std::ios::ate);
            expect(bool(stream));
            auto len=size_t(stream.tellg());
            expect(len>=limit);
            auto at=extra?(len-limit)*(i/7):(len-limit)*(i/4)/3;
            if(extra==2)at=(len-limit)*(i<4?2:i/2-1)/4;
            stream.seekg(at);
            expect(bool(stream.read((char*)src.data(),limit)));
#ifdef LAB_ABLATE
            if(removing){ablateFrame(name,i,codec,src,packed,dst);continue;}
#endif
#ifdef LAB_SEGMENTS
            if(overlapTest){
                if(selectProfile(src)!=74)continue;
                auto n=codec.pack(573,src,packed);
                std::vector<Byte> ref(packed.begin(),packed.begin()+n);
                resetOverlap();
                expect(codec.pack(576,src,packed)==n && std::equal(ref.begin(),ref.end(),packed.begin()));
                std::fill(dst.begin(),dst.end(),Byte(0xcd));
                codec.unpack(Input(packed).first(n),dst,573);
                expect(dst==src);
                dumpOverlap(name,i,packed[0],n);
                continue;
            }
            if(history){historyFrame(name,i,codec,src,packed,dst);continue;}
#endif
            if(replay){
                if(selectProfile(src)==74)replayIndex(name,i,codec,src,packed,dst);
                continue;
            }
            auto ref=src;
            addresses<false>(ref,true);
            vectorAddresses<false>(src,dst);
            expect(ref==dst);
            std::vector<Byte> comparison;
            if(ahead){
                auto n=codec.pack(contTest?584:extentTest?548:packedTest?420:textIndexTest?345:chainTest?404:reusewordTest?285:edgeTest?219:179,src,packed);
                comparison.assign(packed.begin(),packed.begin()+n);
            }
            for(unsigned trial=0;trial<3;++trial)for(unsigned j=0;j<count;++j){
                auto slot=(j+trial*(extra?2:pairsTest?7:sparse || widthTest?5:7)+i*3)%count;
                auto k=selected[slot];
                auto a=Clock::now();
                auto n=codec.pack(k,src,packed);
                auto b=Clock::now();
                std::fill(dst.begin(),dst.end(),Byte(0xcd));
                auto c=Clock::now();
                codec.unpack(Input(packed).first(n),dst,matchTest?k:0);
                auto e=Clock::now();
                expect(dst==src);
                if((contTest && k>=591 && k<=602) || (extentTest && !conflictTest) || (targetsTest?selectProfile(src)!=74:packedTest || (textIndexTest?(k==418 || selectProfile(src)!=77):chainTest?k==413:reusewordTest?(k>=303 && k<=308):edgeTest?k==223:(ahead && k<219))))
                    expect(n==comparison.size() && !std::memcmp(packed.data(),comparison.data(),n));
                printf("%s%s,%u,%u,%u,%zu,%.2f,%.2f\n",extra==2?"new-":extra?"hold-":"",name,i,trial,k,n,us(b-a),us(e-c));
            }
        }
        fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
