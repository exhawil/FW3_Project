// Only built for isolated sparse experiments. The decoder and record layout
// are identical across all nonzero candidates. Include hash and full framing.
#include "sequence-driver.hpp"
#include <chrono>
#include <immintrin.h>
#undef XXH_NO_XXH3
#undef XXH_VERSION_RELEASE
#undef XXH_NOESCAPE
#define XXH_INLINE_ALL
#include "../../build/_deps/engine_xxhash-src/xxhash.h"
using Output=std::span<Byte>;
constexpr size_t limit=block;
static void expect(bool value){check(value);}
#include "islands.hpp"
#include "flat.hpp"
using Fn=void(*)(unsigned);
using Clock=std::chrono::steady_clock;
using Slots=std::vector<uint32_t>;
// Candidate bit j names the *start* of an eight-byte key. All loads are
// inside the same 39 bytes used by the original 32-position ballot.
template<unsigned mode>
static inline unsigned marks(const Byte* p){
    auto load=[&](unsigned i){return _mm256_loadu_si256((const __m256i*)(p+i));};
    auto x=load(mode==1?0:3);
    auto zero=_mm256_cmpeq_epi8(x,_mm256_setzero_si256());
    auto eq=[&](unsigned i){return _mm256_cmpeq_epi8(x,load(3+i));};
    auto hits=zero;
    if constexpr(mode>=10){
        auto a=load(0);
        unsigned z=unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,_mm256_setzero_si256())));
        if constexpr(mode>=18){
            unsigned repeat=unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,load(4))));
            unsigned mask=z|repeat;
            if constexpr(mode==18)return std::popcount(mask)>=3?mask:0;
            auto equal=[&](unsigned i){return unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,load(i))));};
            mask|=equal(1);
            if constexpr(mode==19)return std::popcount(mask)>=4?mask:0;
            if constexpr(mode==20)return std::popcount(mask)>=3?mask:0;
            if constexpr(mode==21)return std::popcount(mask)>=3?mask:((z&(z-1))?z:0);
            if constexpr(mode==22){
                // Expand only inside a non-random window.
                if(std::popcount(mask)<3)return 0;
                return mask|islands::landmarks<15>(p);
            }
            if constexpr(mode==23)mask|=equal(2);
            if constexpr(mode==24)mask|=unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,_mm256_set1_epi8(32))));
            return std::popcount(mask)>=3?mask:0;
        }
        // A lone zero is common in noise. Dense equalities in a vector
        // justify indexing more positions. The encoder alone sees this gate.
        unsigned b=unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,load(4))));
        if constexpr(mode!=10)b|=unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,load(1))));
        unsigned mask=b|z;
        if constexpr(mode==10 || mode==11)return mask&(mask-1)?mask:z;
        if constexpr(mode==12)return mask&(mask-1)?mask:0;
        if constexpr(mode==13)return std::popcount(mask)>=3?mask:0;
        if constexpr(mode==14)return std::popcount(mask)>=3?mask:z;
        if constexpr(mode==15)return mask|(std::popcount(unsigned(_mm256_movemask_epi8(a)))<=4?islands::landmarks<7>(p):0);
        if constexpr(mode>=16){
            bool text=std::popcount(unsigned(_mm256_movemask_epi8(a)))<=4;
            auto extra=text?islands::landmarks<7>(p):0;
            if constexpr(mode==16)return extra|(mask&(mask-1)?mask:0);
            if constexpr(mode==17)return extra|(mask&(mask-1)?mask:z);
        }
    }
    if constexpr(mode==3 || mode==6 || mode==8)hits=_mm256_or_si256(hits,eq(1));
    if constexpr(mode==4 || mode==6)hits=_mm256_or_si256(hits,eq(4));
    if constexpr(mode==5 || mode==8)hits=_mm256_or_si256(hits,_mm256_cmpeq_epi8(x,_mm256_set1_epi8(32)));
    if constexpr(mode==7)hits=_mm256_cmpeq_epi8(_mm256_and_si256(x,_mm256_set1_epi8(127)),_mm256_setzero_si256());
    if constexpr(mode==9){
        // Hash a broader set only when all eight key bytes are ASCII.
        auto high=unsigned(_mm256_movemask_epi8(load(0))) | (uint64_t(unsigned(_mm256_movemask_epi8(load(7))))<<7);
        high|=high>>1;high|=high>>2;high|=high>>4;
        return unsigned(_mm256_movemask_epi8(hits))|(~unsigned(high)&islands::landmarks<7>(p+3));
    }
    return unsigned(_mm256_movemask_epi8(hits));
}
template<unsigned mode>
static size_t encode(Input s,Output dst,Slots& slots){
    if constexpr(mode==0)return flat::seal(s,dst,slots,214,false);
    if constexpr(mode==1)return flat::seal<4>(s,dst,slots,214,false);
    // Keep the zero-only fast detector unchanged. The screen examines
    // alternate ballots after a repeated key has already been witnessed.
    std::fill(slots.begin(),slots.end(),0u);
    uint64_t digest=0;
    dst[0]=151;dst[9]=139;
    size_t n=s.size()+13;
    if(flat::dispatch<true>(211,s,dst.data()+13,digest,{slots.data(),s.data()})){
        islands::put(dst.data()+10,0);
    }else{
        flat::GapCopy<false,true> copy{s};
        constexpr unsigned form=mode==20?0:4;
        n=10+islands::encode<255,14,12,true,form,marks<mode>>(s,dst.subspan(10),slots,copy);
        digest=copy.finish();
        if(form && islands::get(dst.data()+10))dst[9]=244;
    }
    for(unsigned j=0;j<8;++j)dst[j+1]=Byte(digest>>(8*j));
    return n;
}
static void restore(Input frame,Output out){
    check(frame.size()>=13 && frame[0]==151);
    if(frame[9]==244)flat::restoreGaps<4>(frame,out);
    else{
        check(frame[9]==139);
        if(islands::get(frame.data()+10))flat::restoreGaps(frame,out);
        else flat::open(frame,out,214);
    }
}
using Path=size_t(*)(Input,Output,Slots&);
#ifdef ISLAND_CLUSTER
constexpr Path paths[]={encode<0>,encode<1>,encode<13>,encode<18>,encode<19>,
                        encode<20>,encode<21>,encode<22>,encode<23>,encode<24>};
#elif defined(ISLAND_DENSITY)
constexpr Path paths[]={encode<0>,encode<1>,encode<10>,encode<11>,encode<12>,
                        encode<13>,encode<14>,encode<15>,encode<16>,encode<17>};
#else
constexpr Path paths[]={encode<0>,encode<1>,encode<2>,encode<3>,encode<4>,
                        encode<5>,encode<6>,encode<7>,encode<8>,encode<9>};
#endif
static void test(Input s,Input ref,unsigned id){
    constexpr unsigned N=std::size(paths);
    Slots slots(flat::entries);
    std::vector<Byte> saved[N],dst(s.size()+13),out(s.size());
    for(int t=-1;t<5;++t)for(unsigned k=0;k<N;++k){
        unsigned m=(t<0?k:(id+3*t+(t%2?N-1-k:k))%N);
        std::memset(out.data(),0xab,out.size());std::memset(dst.data(),0x92,dst.size());
        auto start=Clock::now();
        auto n=paths[m](s,dst,slots);
        auto middle=Clock::now();
        restore({dst.data(),n},out);
        auto end=Clock::now();
        check(n<=dst.size() && !std::memcmp(out.data(),s.data(),s.size()));
        if(t<0){
            if(!m)check(n==ref.size() && !std::memcmp(dst.data(),ref.data(),n));
            saved[m].assign(dst.begin(),dst.begin()+n);
        }else check(n==saved[m].size() && !std::memcmp(dst.data(),saved[m].data(),n));
        auto ns=[](auto x){return std::chrono::duration_cast<std::chrono::nanoseconds>(x).count();};
        printf("%u,%zu,%d,%u,%zu,%zu,%lld,%lld\n",id,s.size(),t,m,n,islands::get(dst.data()+10),ns(middle-start),ns(end-middle));
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==3 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]);Context c(a);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(a.lib,name));check(f);f(4);
    }
    Bytes packed(capacity),out(block);
    puts("frame,raw,trial,mode,packed,count,enc,dec");
    visitFrames(argv[1],[&](const char* name,unsigned id,char* p,size_t n){
        if(name[1]!='3')return;
        auto z=c.pack(p,n,packed.data());
        c.restore(packed.data(),z,p,out.data(),n);
        if(Byte(packed[0])!=151 || Byte(packed[9])!=139)return;
        test({reinterpret_cast<Byte*>(p),n},{reinterpret_cast<Byte*>(packed.data()),z},id);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
