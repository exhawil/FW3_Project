// Trusted-input, single-worker study of the actual post-parse literal stream.
#define LANE_LIBRARY
#include "lane-trial.cpp"
namespace {
using Word=uint16_t;
using Freq=std::array<unsigned,65536>;
alignas(64) static Freq counts;
alignas(64) static Word perm[65538];
static unsigned litBytes;
static void clearCounts(){
    counts.fill(0);global={};litBytes=0;
}
static void observe(void* store,const unsigned*,const unsigned*,const void*,size_t)noexcept{
    auto& s=*static_cast<SeqStore_t*>(store);
    auto p=s.litStart;
    auto n=size_t(s.lit-p);
    litBytes+=unsigned(n);
    for(size_t i=0;i+1<n;i+=2){
        ++counts[p[i]+256u*p[i+1]];
        ++global[p[i]];++global[p[i+1]];
    }
    if(n&1)++global[p[n-1]];
}
static void words(Byte* out,const Byte* p,size_t n){
    size_t i=0;
    const auto mask=_mm256_set1_epi32(65535);
    for(;i+16<=n;i+=16){
        auto x=_mm_loadu_si128((const __m128i*)(p+i));
        auto y=_mm256_i32gather_epi32((const int*)perm,_mm256_cvtepu16_epi32(x),2);
        y=_mm256_and_si256(y,mask);
        _mm_storeu_si128((__m128i*)(out+i),_mm_packus_epi32(_mm256_castsi256_si128(y),_mm256_extracti128_si256(y,1)));
    }
    for(;i+1<n;i+=2){
        auto v=perm[p[i]+256u*p[i+1]];
        out[i]=Byte(v);out[i+1]=Byte(v>>8);
    }
    if(i<n)out[i]=p[i];
}
static void forward(void* store,const unsigned*,const unsigned*,const void*,size_t)noexcept{
    auto& s=*static_cast<SeqStore_t*>(store);
    auto p=s.litStart;
    if(kind==6)pairs<true>(p,p,s.lit-p,mapA);
    else words(p,p,s.lit-p);
}
static Byte* backward(const Byte* a,size_t n,const Byte* b,size_t k)noexcept{
    if(kind==6)return inverse(a,n,b,k);
    if(n>maxLit || k>maxLit-n)return nullptr;
    if(k){
        ++splitBlocks;
        std::memcpy(laneA,a,n);std::memcpy(laneA+n,b,k);
        a=laneA;n+=k;
    }
    words(laneB,a,n);
    std::memset(laneB+n,0,64);
    return laneB;
}
static void put16(Byte* p,Word w){std::memcpy(p,&w,2);}
static Word get16(const Byte* p){Word w;std::memcpy(&w,p,2);return w;}
static void resetWords(){std::iota(perm,perm+65536,Word(0));}
static void loadWords(const Byte* h,size_t n){
    check(n>=3 && h[0]==2 && n==3u+4u*get16(h+1));
    resetWords();
    for(size_t i=3;i<n;i+=4){
        auto x=get16(h+i),y=get16(h+i+2);
        check(x!=y && perm[x]==x && perm[y]==y);
        perm[x]=y;perm[y]=x;
    }
}
static size_t trainRank(Byte* h){
    for(unsigned w=0;w<65536;++w)histogram[w&255][w>>8]=counts[w];
    writeModel(h,3);h[0]=1;
    setup<false>(h,6);
    return 4353;
}
// A frequent but expensive word trades places with a cheaper, rarer word.
// Disjoint swaps are their own inverse. Count both word IDs on the wire.
static size_t trainWords(Byte* h,unsigned limit){
    static std::array<Word,65536> freq,cheap;
    static std::array<double,65536> score;
    std::array<double,256> weight;
    for(unsigned x=0;x<256;++x)weight[x]=std::log2(global[x]+1.);
    unsigned used=0;
    for(unsigned w=0;w<65536;++w){
        if(counts[w]>1)freq[used++]=Word(w);
        cheap[w]=Word(w);
        score[w]=weight[w&255]+weight[w>>8];
    }
    auto byFreq=[](Word a,Word b){
        if(counts[a]!=counts[b])return counts[a]>counts[b];
        return score[a]!=score[b]?score[a]<score[b]:a<b;
    };
    auto byScore=[](Word a,Word b){
        if(score[a]!=score[b])return score[a]>score[b];
        return counts[a]!=counts[b]?counts[a]<counts[b]:a<b;
    };
    auto top=std::min(used,limit);
    std::partial_sort(freq.begin(),freq.begin()+top,freq.begin()+used,byFreq);
    std::partial_sort(cheap.begin(),cheap.begin()+top,cheap.end(),byScore);
    resetWords();
    Word changes=0;
    for(unsigned i=0;i<top;++i){
        Word x=freq[i],y=cheap[i];
        if(perm[x]!=x || perm[y]!=y || counts[x]<=counts[y])continue;
        const double gain=(counts[x]-counts[y])*(score[y]-score[x]);
        if(gain<=32.)continue;
        put16(h+3+4*changes,x);put16(h+5+4*changes,y);
        perm[x]=y;perm[y]=x;++changes;
    }
    h[0]=2;put16(h+1,changes);
    return 3+4*changes;
}
static void exercise(){
    for(unsigned i=0;i<65536;++i)perm[i]=Word(i*31u+17u);
    for(unsigned i=0;i<65536;++i)put16(laneA+i*2,Word(i));
    words(laneB,laneA,maxLit);
    for(unsigned i=0;i<65536;++i)check(get16(laneB+i*2)==perm[i]);
    for(unsigned n=0;n<=257;++n)for(unsigned k=0;k<=n;++k){
        auto p=backward(laneA,k,laneA+k,n-k);
        for(unsigned i=0;i+1<n;i+=2)check(get16(p+i)==perm[i/2]);
        if(n&1)check(p[n-1]==laneA[n-1]);
    }
    check(!backward(laneA,1,laneA,maxLit));
}
}
#ifndef PAIR_LIBRARY
int wmain(int argc,wchar_t**argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    exercise();
    Adapter a(argv[2]),l(argv[3]);Context orig(a),active(l);
    auto hook=reinterpret_cast<Setter>(GetProcAddress(l.lib,"setSequenceHook"));
    auto lane=reinterpret_cast<Install>(GetProcAddress(l.lib,"setLaneHook"));
    check(hook && lane);
    Bytes raw(block),base(capacity),packed(capacity+65537);
    puts("set,frame,route,raw,mode,literals,packed,prefix,splits,train_us,encode_us,decode_us");
    visitFrames(argv[1],[&](const char* group,unsigned id,char* src,size_t n){
        const auto start=Clock::now();
        auto control=orig.pack(src,n,base.data());
        const auto mark=Clock::now();
        auto route=Byte(base[0])==243?243:selectProfile({(Byte*)src,n});
        std::fill_n(raw.data(),n,char(0xcd));
        const auto d=Clock::now();
        auto got=a.decode(base.data(),control,raw.data(),n,&orig.opt);
        const auto end=Clock::now();
        check(got==int64_t(n) && !std::memcmp(src,raw.data(),n));
        const auto before=Clock::now();
        clearCounts();hook(observe);
        auto verifySize=active.pack(src,n,packed.data());
        hook(nullptr);
        const auto train=us(Clock::now()-before);
        check(verifySize==control && !std::memcmp(base.data(),packed.data(),control));
        printf("%s,%u,%u,%zu,0,%u,%zu,0,0,0,%.2f,%.2f\n",group,id,route,n,litBytes,control,us(mark-start),us(end-d));
        if(!litBytes)return;
        for(unsigned j=0;j<3;++j){
            unsigned m=1+(id+j)%3;
            Byte* h=(Byte*)packed.data();
            auto t=Clock::now();
            kind=m==1?6:11;
            auto pre=m==1?trainRank(h):trainWords(h,m==2?512:4096);
            hook(forward);
            auto size=active.pack(src,n,packed.data()+pre);
            hook(nullptr);
            auto encTime=us(Clock::now()-t);
            std::fill_n(raw.data(),n,char(0xcd));splitBlocks=0;
            t=Clock::now();
            check(h[0]==1 || h[0]==2);
            kind=h[0]==1?6:11;
            if(kind==6)setup<true>(h,6);
            else loadWords(h,pre);
            lane(backward);
            auto bytes=l.decode(packed.data()+pre,size,raw.data(),n,&active.opt);
            lane(nullptr);
            auto decTime=us(Clock::now()-t);
            check(bytes==int64_t(n) && !std::memcmp(src,raw.data(),n));
            printf("%s,%u,%u,%zu,%u,%u,%zu,%zu,%u,%.2f,%.2f,%.2f\n",group,id,route,n,m,litBytes,size+pre,pre,splitBlocks,train,encTime,decTime);
        }
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
#endif
