// Private research IDs 224..249. The outer checksum covers the unfiltered bytes.
// Every recognized opcode consumes its argument, including an out-of-range
// argument. Thus overlapping opcode-like bytes are ignored in both directions.
namespace triples {
using U=uint32_t;
static thread_local bool active;
static thread_local bool changed;
inline U load(const Byte* p){U a;std::memcpy(&a,p,4);return a;}
inline void put(Byte* p,U a){std::memcpy(p,&a,4);}
inline bool hit(const Byte* p){
    U a=load(p),b=load(p+4);
    return b-a-1<65535 && load(p+12)-b<65536;
}
inline U phase(const Byte* p,U tail){
    for(U j=0;j<12;j+=4){
        auto q=p+j;
        if(hit(q) && hit(q+12) && hit(q+24) &&
           hit(q+tail) && hit(q+tail+12) && hit(q+tail+24))return j+48;
    }
    return 0;
}
inline __m128i transpose(__m128i v){
    return _mm_shuffle_epi8(v,_mm_setr_epi8(0,4,8,12,1,5,9,13,2,6,10,14,3,7,11,15));
}
inline __m128i prefix(__m128i v){
    v=_mm_add_epi32(v,_mm_slli_si128(v,4));
    return _mm_add_epi32(v,_mm_slli_si128(v,8));
}
template<bool inverse> inline void run(Byte* p){
    // 48 head bytes and 80 tail bytes. Even the last possible start
    // ends before the first tail probe. No predictor state crosses tiles.
    constexpr U rows=160;
    auto first=phase(p,60+12*rows);
    if(!first)return;
    p+=first;
    alignas(32) Byte tmp[12*rows];
    auto end=_mm_setzero_si128(),last=end;
    for(U i=0;i<rows;i+=4){
        if constexpr(!inverse){
            auto q=p+12*i;
            auto gather=[&](U k){
                auto r=q+k;
                return _mm_setr_epi32(load(r),load(r+12),load(r+24),load(r+36));
            };
            auto write=[&](U col,__m128i v){
                v=transpose(v);
                auto r=tmp+i+col*4*rows;
                put(r,_mm_cvtsi128_si32(v));put(r+rows,_mm_extract_epi32(v,1));
                put(r+2*rows,_mm_extract_epi32(v,2));put(r+3*rows,_mm_extract_epi32(v,3));
            };
            auto a=gather(0),b=gather(4),c=gather(8);
            write(0,_mm_sub_epi32(a,_mm_alignr_epi8(b,end,12)));
            write(1,_mm_sub_epi32(b,a));
            auto d=_mm_sub_epi32(c,_mm_alignr_epi8(c,last,12));
            write(2,_mm_xor_si128(_mm_slli_epi32(d,1),_mm_srai_epi32(d,31)));
            end=b;last=c;
        }else{
            auto read=[&](U col){
                auto q=p+i+col*4*rows;
                return transpose(_mm_setr_epi32(load(q),load(q+rows),load(q+2*rows),load(q+3*rows)));
            };
            auto d=read(0),l=read(1),v=read(2);
            auto b=_mm_add_epi32(_mm_shuffle_epi32(end,255),prefix(_mm_add_epi32(d,l)));
            auto a=_mm_sub_epi32(b,l);
            auto dc=_mm_xor_si128(_mm_srli_epi32(v,1),_mm_sub_epi32(_mm_setzero_si128(),_mm_and_si128(v,_mm_set1_epi32(1))));
            auto c=_mm_add_epi32(_mm_shuffle_epi32(last,255),prefix(dc));
            auto x=_mm_unpacklo_epi64(_mm_unpacklo_epi32(a,b),_mm_unpacklo_epi32(c,_mm_srli_si128(a,4)));
            auto y=_mm_alignr_epi8(_mm_unpackhi_epi32(a,b),_mm_unpacklo_epi32(b,c),8);
            auto z=_mm_unpacklo_epi64(_mm_unpackhi_epi32(c,_mm_shuffle_epi32(a,255)),_mm_srli_si128(_mm_unpackhi_epi32(b,c),8));
            auto q=(__m128i*)(tmp+12*i);
            _mm_store_si128(q,x);_mm_store_si128(q+1,y);_mm_store_si128(q+2,z);
            end=b;last=c;
        }
    }
    if constexpr(!inverse)changed=true;
    std::memcpy(p,tmp,12*rows);
}
template<bool inverse> inline void process(Output data){
    if constexpr(inverse)if(!active)return;
    for(size_t i=0;i+2048<=data.size();i+=2048)run<inverse>(data.data()+i);
}
}

namespace targets {
template<bool inverse,unsigned hole,bool reverse>
static inline void shift(Byte* p,size_t offset){
    static_assert(std::endian::native==std::endian::little);
    static_assert(!hole || !reverse);
    uint32_t x;
    std::memcpy(&x,p,4);
    const uint32_t base=uint32_t(offset+4);
    auto flip=[](uint32_t w){return (w&0xff00ff00u)|((w&255)<<16)|((w>>16)&255);};
    uint32_t y=x;
    if constexpr(hole){
        // Rank [-2^24,-hole) and [hole,2^24) consecutively.
        // A rotation on that domain cannot accidentally encode a local
        // jump, so no side bitmap is needed when decoding.
        constexpr uint32_t N=1u<<24,M=2*(N-hole);
        if(x+N>=2*N || x+hole<2*hole)return;
        uint32_t rank=x+N-(int32_t(x)>=0?2*hole:0);
        rank+=inverse?M-base:base;
        if(rank>=M)rank-=M;
        y=rank-N+(rank>=N-hole?2*hole:0);
    }else{
        if constexpr(reverse && inverse)y=flip(y);
        y=inverse?y-base:y+base;
        y=uint32_t(int32_t(y<<7)>>7);
        if constexpr(reverse && !inverse)y=flip(y);
        if(x+(1u<<24)>=(2u<<24))y=x;
    }
    std::memcpy(p,&y,4);
}
template<bool inverse,unsigned kind,unsigned hole,bool reverse,bool simd=true>
static void scan(Output data,size_t origin=0){
    auto p=data.data();
    size_t i=0;
#if defined(__AVX2__) || defined(_M_AVX2)
    // Commit a full 64-byte mask before the next load. A boundary
    // crossing operand advances the next base beyond its last byte.
    if constexpr(simd)while(i+69<=data.size()){
        const auto base=i;
        auto masks=[&](size_t at){
            auto op=_mm256_loadu_si256((const __m256i*)(p+at));
            auto eq=[](__m256i x,int k){return _mm256_cmpeq_epi8(x,_mm256_set1_epi8(char(k)));};
            auto mask=[](__m256i x,int k){return _mm256_and_si256(x,_mm256_set1_epi8(char(k)));};
            unsigned single=_mm256_movemask_epi8(eq(kind==0?op:mask(op,254),232));
            unsigned pair=0;
            if constexpr(kind>=2){
                auto m=_mm256_loadu_si256((const __m256i*)(p+at+1));
                auto ops=_mm256_or_si256(eq(mask(op,0xfd),0x89),_mm256_or_si256(eq(op,0x8d),eq(op,0xff)));
                auto both=_mm256_and_si256(ops,eq(mask(m,0xc7),5));
                if constexpr(kind==3)both=_mm256_or_si256(both,_mm256_and_si256(eq(op,15),eq(mask(m,0xf0),128)));
                pair=unsigned(_mm256_movemask_epi8(both));
            }
            return std::pair{single,pair};
        };
        auto a=masks(base),b=masks(base+32);
        const uint64_t two=a.second|(uint64_t(b.second)<<32);
        uint64_t hits=two|a.first|(uint64_t(b.first)<<32);
        i+=64;
        while(hits){
            auto k=std::countr_zero(hits);
            const size_t arg=base+k+1+((two>>k)&1);
            shift<inverse,hole,reverse>(p+arg,origin+arg);
            if(arg+4>=i){i=arg+4;break;}
            hits&=~uint64_t(0)<<(arg+4-base);
        }
    }
#endif
    while(i+5<=data.size()){
        const auto op=p[i++];
        if(op!=232 && !(kind>=1 && op==233)){
            if(kind<2 || data.size()-i<5)continue;
            const auto m=p[i];
            if(!((kind==3 && op==15 && (m&240)==128) ||
                ((op==0x8d || op==0x8b || op==0x89 || op==0xff) && (m&199)==5)))continue;
            ++i;
        }
        shift<inverse,hole,reverse>(p+i,origin+i);
        i+=4;
    }
}
#include "operand.hpp"
template<bool inverse,bool simd=true>
static void filter(unsigned mode,Input src,Output dst){
    expect(src.size()==dst.size() && src.size()<=limit);
    if(mode==447)return vectorAddresses<inverse>(src,dst);
    if constexpr(!inverse)std::memcpy(dst.data(),src.data(),src.size());
    switch(mode){
#define TARGET(id,k,h,b) case id:return scan<inverse,k,h,b,simd>(dst)
        TARGET(448,0,0,false);TARGET(449,1,0,false);TARGET(450,2,0,false);TARGET(451,3,0,false);
        TARGET(452,0,0,true);TARGET(453,1,0,true);TARGET(454,2,0,true);TARGET(455,3,0,true);
        TARGET(456,1,256,false);TARGET(457,2,256,false);TARGET(458,3,256,false);
        TARGET(459,2,4096,false);TARGET(460,3,4096,false);
#undef TARGET
        default:expect(false);
    }
}
// Probe disjoint windows. Sign-extended displacements occur frequently
// in code but rarely after arbitrary bytes that look like opcodes.
static unsigned density(Input tile){
    if(tile.size()<512)return 0;
    unsigned total=0;
    for(unsigned j=0;j<4;++j){
        const Byte* p=tile.data()+j*(tile.size()/4);
        for(unsigned k=0;k<96;k+=32){
#if defined(__AVX2__) || defined(_M_AVX2)
            auto read=[&](int n){return _mm256_loadu_si256((const __m256i*)(p+k+n));};
            auto eq=[](__m256i x,int k){return _mm256_cmpeq_epi8(x,_mm256_set1_epi8(char(k)));};
            auto mask=[](__m256i x,int k){return _mm256_and_si256(x,_mm256_set1_epi8(char(k)));};
            auto sign=[&](__m256i x){return eq(mask(_mm256_add_epi8(x,_mm256_set1_epi8(1)),254),0);};
            auto op=read(0);
            auto one=_mm256_and_si256(eq(mask(op,254),232),sign(read(4)));
            auto rip=_mm256_or_si256(eq(mask(op,0xfd),0x89),_mm256_or_si256(eq(op,0x8d),eq(op,0xff)));
            auto two=_mm256_and_si256(rip,_mm256_and_si256(eq(mask(read(1),0xc7),5),sign(read(5))));
            total+=std::popcount(unsigned(_mm256_movemask_epi8(_mm256_or_si256(one,two))));
#else
            for(auto q=p+k;q<p+k+32;++q){
                bool rip=(*q==0x89 || *q==0x8b || *q==0x8d || *q==0xff) && (q[1]&199)==5;
                total+=((*q&254)==232 && Byte(q[4]+1)<=1) || (rip && Byte(q[5]+1)<=1);
            }
#endif
        }
    }
    return total;
}
static size_t tileSize(unsigned mode){return size_t(4096)<<(2*((mode-461)/4));}
static size_t mapBytes(unsigned mode,size_t n){return (n+8*tileSize(mode)-1)/(8*tileSize(mode));}
static bool choose(unsigned mode,Input src,Output map,unsigned minCoverage=0,unsigned* sampledHits=nullptr){
    constexpr unsigned thresholds[]={1,3,6,12};
    const auto step=tileSize(mode);
    std::fill(map.begin(),map.end(),Byte(0));
    unsigned active=0,total=0;
    for(size_t at=0,i=0;at<src.size();at+=step,++i){
        auto hits=density(src.subspan(at,std::min(step,src.size()-at)));
        if(hits>=thresholds[(mode-461)%4]){
            total+=hits;
            ++active;
            map[i/8]|=Byte(1u<<(i%8));
        }
    }
    if(sampledHits)*sampledHits=total;
    return active!=0 && active*step*100>=minCoverage*src.size();
}
// The selector already reads four 96-byte spans per 16 KiB. Estimate
// the strength of the address signal over the entire frame. Inactive
// tiles contribute zero. No additional reads or format fields.
static unsigned selectSearch(unsigned variant,unsigned hits,size_t n){
    const auto tiles=(n+16383)/16384;
    const unsigned low=variant==549?4:6;
    const unsigned high=variant<=549?6:8;
    if(hits<low*tiles)return 0;
    if(variant>=552 && variant<=603)return variant;
    if(hits<high*tiles)return variant==551?473:481;
    return 483;
}
template<bool inverse>
static void apply(unsigned mode,Input map,Output data){
    const auto step=tileSize(mode);
    for(size_t at=0,i=0;at<data.size();at+=step,++i)
        if(map[i/8]&(1u<<(i%8)))scan<inverse,2,0,false>(data.subspan(at,std::min(step,data.size()-at)),at);
}
// Only ID 466 uses this path. Decode never alters bytes that the
// entropy decoder may still reference. Each stripe ends on a tile edge.
template<bool inverse>
static uint64_t striped(Input src,Output dst,Input map,unsigned tune){
    constexpr size_t step=16384;
    const auto stripe=tune==488 || tune>=491?step:8*step;
    XXH3_state_t state;
    XXH3_INITSTATE(&state);
    XXH3_64bits_reset(&state);
    auto part=[&](size_t start,size_t stop){
        const auto len=stop-start;
        if constexpr(!inverse)XXH3_64bits_update(&state,src.data()+start,len);
        if(src.data()!=dst.data())std::memcpy(dst.data()+start,src.data()+start,len);
#ifdef LITERAL_TIMING
        auto beginTile=meter::now();
#endif
        for(size_t off=start;off<stop;off+=step){
            const auto i=off/step;
            bool flagged=(map[i/8]&(1u<<(i%8)))!=0;
            auto stripeData=dst.subspan(off,std::min(step,stop-off));
            if constexpr(!inverse)triples::process<false>(stripeData);
            if(flagged){
                auto tile=dst.subspan(off,std::min(step,stop-off));
                if(tune>=491)operand::process<inverse>(tune,tile,off);
                else scan<inverse,2,0,false>(tile,off);
            }
            if constexpr(inverse)triples::process<true>(stripeData);
        }
#ifdef LITERAL_TIMING
        if constexpr(inverse)meter::stats[2]+=meter::now()-beginTile;
        meter::Scope hashTimer{1};
#endif
        if constexpr(inverse)XXH3_64bits_update(&state,dst.data()+start,len);
    };
    for(size_t off=0;off<dst.size();off+=stripe)part(off,std::min(off+stripe,dst.size()));
    return XXH3_64bits_digest(&state);
}
static void check(){
    std::array<Byte,320> src{},a{},b{};
    unsigned seed=3;
    constexpr Byte alphabet[]={0,255,232,233,139,137,141,5,15,129,0,0,0,255,255,255};
    for(size_t n=0;n<=src.size();++n){
        for(auto& v:src){seed=seed*1664525+1013904223;v=alphabet[seed>>28];}
        for(unsigned m=448;m<=460;++m){
            auto s=Input(src).first(n);auto x=Output(a).first(n),y=Output(b).first(n);
            filter<false>(m,s,x);filter<false,false>(m,s,y);expect(a==b);
            filter<true>(m,x,x);filter<true,false>(m,y,y);
            expect(a==b && std::equal(s.begin(),s.end(),x.begin()));
        }
    }
}
}
