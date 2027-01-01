// Private little-endian experiments, one active context on the calling thread.
#define RANK_STREAM
#define RANK_CHECK
#include "rank-trial.cpp"
#include <immintrin.h>
namespace {
using Lane=Byte*(*)(const Byte*,size_t,const Byte*,size_t);
using Install=void(*)(Lane);
constexpr size_t maxLit=128u<<10;
alignas(64) static Byte laneA[maxLit+64],laneB[maxLit+64];
alignas(64) static Byte mapA[65536+4],mapB[65536+4];
static unsigned kind;
static unsigned heads(unsigned m){return 1u<<(m-2);}
static unsigned classBits(unsigned m){return 2*(m-7);}
static size_t overhead(unsigned m){
    if(m==0 || m==7)return 0;
    return m<8?prefix(tests[3]):1+(256u<<classBits(m));
}
// Transform odd bytes using the verbatim even byte. Key is a single
// little-endian word. Independent loads allow 16 bytes per gather.
template<bool simd> static void pairs(Byte* out,const Byte* p,size_t n,const Byte* table){
    size_t i=0;
    if constexpr(simd){
        const auto keep=_mm_set1_epi16(255);
        for(;i+16<=n;i+=16){
            auto src=_mm_loadu_si128((const __m128i*)(p+i));
            auto key=_mm256_cvtepu16_epi32(src);
            auto value=_mm256_i32gather_epi32((const int*)table,key,1);
            value=_mm256_and_si256(value,_mm256_set1_epi32(255));
            auto v=_mm_packus_epi32(_mm256_castsi256_si128(value),_mm256_extracti128_si256(value,1));
            auto result=_mm_or_si128(_mm_and_si128(src,keep),_mm_slli_epi16(v,8));
            _mm_storeu_si128((__m128i*)(out+i),result);
        }
    }
    for(;i+1<n;i+=2){
        unsigned key=p[i]+256u*p[i+1];
        out[i]=Byte(key);out[i+1]=table[key];
    }
    if(i<n)out[i]=p[i];
}
// The high bits survive the permutation. The lookup of the next symbol
// can use the encoded predecessor, before its own inverse is known.
static void classes(Byte* out,const Byte* p,size_t n,const Byte* table,unsigned bits){
    unsigned prev=0;
    for(size_t i=0;i<n;++i){
        const unsigned b=p[i];
        out[i]=table[((prev>>(8-bits))<<8)+b];
        prev=b;
    }
}
static void encode(void* store,const unsigned*,const unsigned*,const void* raw,size_t n)noexcept try{
    auto& s=*static_cast<SeqStore_t*>(store);
    auto lit=s.litStart;
    auto size=size_t(s.lit-lit);
    if(kind==5)pairs<false>(lit,lit,size,mapA);
    else if(kind==6)pairs<true>(lit,lit,size,mapA);
    else if(kind>=8)classes(lit,lit,size,mapA,classBits(kind));
    else{
        auto data=static_cast<const Byte*>(raw);
        size_t pos=0,at=0;
        for(auto q=s.sequencesStart;q<s.sequences;++q){
            auto len=ZSTD_getSequenceLength(&s,q);
            check(pos+len.litLength+len.matchLength<=n && at+len.litLength<=size);
            const auto count=std::min(heads(kind),len.litLength);
            for(unsigned j=0;j<count;++j){
                auto prev=pos+j?data[pos+j-1]:0;
                lit[at+j]=mapA[256u*prev+data[pos+j]];
            }
            at+=len.litLength;
            pos+=len.litLength+len.matchLength;
        }
    }
}catch(...){failed=true;}
static unsigned splitBlocks;
static Byte* inverse(const Byte* a,size_t n,const Byte* b,size_t k)noexcept{
    if(n>maxLit || k>maxLit-n)return nullptr;
    if(k){
        ++splitBlocks;
        std::memcpy(laneA,a,n);std::memcpy(laneA+n,b,k);
        a=laneA;n+=k;
    }
    if(kind==5)pairs<false>(laneB,a,n,mapB);
    else if(kind==6)pairs<true>(laneB,a,n,mapB);
    else if(kind==7)std::memcpy(laneB,a,n);
    else classes(laneB,a,n,mapB,classBits(kind));
    std::memset(laneB+n,0,64);
    return laneB;
}
template<bool inverse> static void setup(const Byte* h,unsigned m){
    auto table=inverse?mapB:mapA;
    if(m<7){
        std::array<Byte,4353> model;
        check(model.size()==prefix(tests[3]));
        std::memcpy(model.data(),h,model.size());
        model[0]=3;
        if(m==1){readModel<inverse>(model.data(),model.size());return;}
        // Couple the rank distribution to the unchanged literal alphabet.
        readModel<true>(model.data(),model.size());
        for(unsigned c=0;c<256;++c)for(unsigned j=0;j<256;++j){
            const auto x=dec[c*256+j],y=h[1+j];
            auto key=inverse?y:x,value=inverse?x:y;
            table[m<=4?c*256+key:c+256*key]=value;
        }
    }else if(m>=8){
        unsigned bits=classBits(m);
        for(unsigned c=0;c<(1u<<bits);++c){
            bool seen[256]{};
            for(unsigned j=0;j<256;++j){
                const Byte x=h[1+256*c+j];
                check(!seen[x] && (unsigned(x^j)>>(8-bits))==0);
                seen[x]=true;
                if constexpr(inverse)table[256*c+j]=x;
                else table[256*c+x]=Byte(j);
            }
        }
    }
}
static void prepareModel(Byte* h,unsigned m,const Byte* src,size_t n){
    if(!overhead(m))return;
    sample(h,3,src,n);
    if(m>=8){
        unsigned bits=classBits(m),width=256>>bits;
        for(unsigned c=0;c<(1u<<bits);++c){
            Count sum{};
            for(unsigned j=c*width;j<(c+1)*width;++j)
                for(unsigned k=0;k<256;++k)sum[k]+=histogram[j][k];
            auto p=h+1+256*c;
            std::iota(p,p+256,Byte(0));
            for(unsigned start=0;start<256;start+=width)
                std::sort(p+start,p+start+width,[&](Byte a,Byte b){
                    return sum[a]!=sum[b]?sum[a]>sum[b]:a<b;
                });
        }
    }
    h[0]=Byte(m);
    setup<false>(h,m);
}
static void verify(){
    // Exercise odd lengths, all indices including 65535 and split boundaries.
    for(unsigned j=0;j<65536;++j)mapB[j]=Byte((j*73)^(j>>8));
    Bytes src(maxLit,0),a(maxLit,0),b(maxLit,0);
    auto p=reinterpret_cast<Byte*>(src.data());
    for(unsigned i=0;i<65536;++i){p[2*i]=Byte(i);p[2*i+1]=Byte(i>>8);}
    pairs<false>((Byte*)a.data(),p,maxLit,mapB);
    pairs<true>((Byte*)b.data(),p,maxLit,mapB);
    check(a==b);
    kind=6;
    for(size_t n=0;n<=257;++n)for(size_t k=0;k<=n;++k){
        pairs<false>((Byte*)a.data(),p,n,mapB);
        check(!std::memcmp(a.data(),inverse(p,k,p+k,n-k),n));
    }
    check(!inverse(p,maxLit,p,1));
    splitBlocks=0;
}
}
#ifndef LANE_LIBRARY
int wmain(int argc,wchar_t**argv)try{
    check(argc==6 && SetProcessAffinityMask(GetCurrentProcess(),1));verify();
    Adapter a(argv[2]),r(argv[3]),l(argv[4]),b(argv[5]);
    Context original(a),rank(r),lane(l),head(b);
    auto setLane=reinterpret_cast<Install>(GetProcAddress(l.lib,"setLaneHook"));
    check(setLane!=nullptr);
    Bytes raw(block),dst(block),control(capacity),coded(capacity+65537),other(capacity+65537);
    puts("set,frame,route,trial,mode,packed,prefix,splits,train_us,encode_us,setup_us,decode_us");
    for(auto group:{"01-easy","02-medium","03-hard"})for(unsigned i=0;i<16;++i){
        char name[32];std::snprintf(name,sizeof(name),"%04u.bin",i%4);
        std::ifstream f(fs::path(argv[1])/group/name,std::ios::binary|std::ios::ate);
        check(bool(f) && size_t(f.tellg())>=block);
        f.seekg((size_t(f.tellg())-block)*(i/4)/3);
        check(bool(f.read(raw.data(),block)));
        auto src=raw.data();
        auto base=original.pack(src,block,control.data());
        unsigned route=Byte(control[0])==243?243:selectProfile({(Byte*)src,block});
        if(route==42)continue;
        size_t saved=0;
        for(int t=-1;t<3;++t)for(unsigned j=0;j<11;++j){
            kind=(i+3*(t+1)+j)%11;
            auto& ctx=kind==0?original:kind==1?rank:kind<5?head:lane;
            auto hook=reinterpret_cast<Setter>(GetProcAddress(ctx.a.lib,"setSequenceHook"));
            auto set=reinterpret_cast<SetterRank>(GetProcAddress(ctx.a.lib,"setRankTable"));
            check((!kind || hook) && (!kind || kind>=5 || set));
            auto pre=overhead(kind);
            auto h=reinterpret_cast<Byte*>(coded.data());
            auto begin=Clock::now();
            prepareModel(h,kind,(const Byte*)src,block);
            auto mark=Clock::now();
            if(pre)hook(kind==1?visit<false>:encode);
            auto n=ctx.pack(src,block,coded.data()+pre);
            if(pre)hook(nullptr);
            auto end=Clock::now();
            check(!failed);
            if(!pre)check(base==n && !std::memcmp(control.data(),coded.data(),n));
            if(kind==5 || kind==6){
                if(!saved){saved=n;std::memcpy(other.data(),coded.data()+pre,n);}
                else check(saved==n && !std::memcmp(other.data(),coded.data()+pre,n));
            }
            std::fill(dst.begin(),dst.end(),char(0xcd));
            splitBlocks=0;
            auto u=Clock::now();
            if(pre){
                check(h[0]==kind);
                setup<true>(h,kind);
                if(kind<5)set(kind==1?dec:mapB,kind==1?0:heads(kind));
            }
            if(kind>=5)setLane(inverse);
            auto v=Clock::now();
            auto got=ctx.a.decode(coded.data()+pre,n,dst.data(),block,&ctx.opt);
            if(kind>=5)setLane(nullptr);
            else if(kind)set(nullptr,0);
            auto w=Clock::now();
            if(got!=block || raw!=dst){
                std::fprintf(stderr,"%s frame %u trial %d mode %u route %u got %zu\n",group,i,t,kind,route,got);
                check(false);
            }
            printf("%s,%u,%u,%d,%u,%zu,%zu,%u,%.3f,%.3f,%.3f,%.3f\n",group,i,route,t,kind,n+pre,pre,
                   splitBlocks,us(mark-begin),us(end-mark),us(v-u),us(w-v));
        }
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
#endif
