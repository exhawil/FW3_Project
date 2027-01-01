// Single pass. Each pair is independently reversible. First block only.
#define PAIR_LIBRARY
#include "pair-cost.cpp"
namespace {
constexpr size_t scratch=4353;
static Byte* body;
static unsigned policy;
static size_t header;
static bool waiting;
static unsigned seen;
static unsigned rows(unsigned m){return m==1 || m==2?16:256;}
static unsigned context(unsigned m,Byte x){return m==1?x&15:m==2?x>>4:x;}
static unsigned swaps(unsigned m){return m==4?4:1;}
static size_t sizeOf(unsigned m){return m==0?1:m==5?4353:1+rows(m)*swaps(m)*2;}
static void shuffle(Byte* out,const Byte* p,size_t n,const Byte* h){
    const auto x=_mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i*)(h+1)));
    const auto y=_mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i*)(h+17)));
    const auto mask=_mm256_set1_epi16(15);
    size_t i=0;
    for(;i+32<=n;i+=32){
        const auto src=_mm256_loadu_si256((const __m256i*)(p+i));
        auto key=h[0]==1?src:_mm256_srli_epi16(src,4);
        key=_mm256_slli_epi16(_mm256_and_si256(key,mask),8);
        auto a=_mm256_shuffle_epi8(x,key),b=_mm256_shuffle_epi8(y,key);
        auto hit=_mm256_or_si256(_mm256_cmpeq_epi8(a,src),_mm256_cmpeq_epi8(b,src));
        auto delta=_mm256_and_si256(hit,_mm256_xor_si256(a,b));
        auto result=_mm256_xor_si256(src,_mm256_and_si256(delta,_mm256_set1_epi16(-256)));
        _mm256_storeu_si256((__m256i*)(out+i),result);
    }
    for(;i+1<n;i+=2){
        const auto c=context(*h,p[i]);Byte a=h[1+c],b=h[17+c],v=p[i+1];
        out[i]=p[i];out[i+1]=v==a?b:v==b?a:v;
    }
    if(i<n)out[i]=p[i];
}
static void loadSwaps(const Byte* h,Byte* table){
    for(unsigned j=0;j<256;++j)std::memset(table+256*j,j,256);
    for(unsigned i=0;i<swaps(*h);++i)for(unsigned c=0;c<256;++c){
        const Byte x=h[1+i*512+c],y=h[257+i*512+c];
        if(x==y)continue;
        auto& a=table[256*x+c];auto& b=table[256*y+c];
        check(a==x && b==y);
        a=y;b=x;
    }
}
static size_t trainSwaps(const Byte* p,size_t n,unsigned m){
    const unsigned r=rows(m);
    std::fill_n(histogram,r,Count{});global={};
    for(size_t i=0;i+1<n;i+=2){
        ++histogram[context(m,p[i])][p[i+1]];
        ++global[p[i]];++global[p[i+1]];
    }
    const unsigned k=swaps(m);
    const auto targets=sorted(global,k);
    auto pre=sizeOf(m);
    auto h=body-pre;
    std::memset(h,0,pre);*h=Byte(m);
    double benefit=0;
    for(unsigned c=0;c<r;++c){
        auto& row=histogram[c];
        for(unsigned j=0;j<k;++j){
            Byte x=Byte(std::max_element(row.begin(),row.end())-row.begin());
            Byte y=targets[j];
            if(row[x]<5)break;
            // Skip targets already consumed by earlier disjoint swaps.
            bool used=false;
            for(unsigned i=0;i<j;++i)if(h[1+2*r*i+c]!=h[1+2*r*i+r+c] && h[1+2*r*i+c]==y)used=true;
            if(!used && row[x]>row[y]+3 && global[y]>global[x]){
                double gain=(row[x]-row[y])*std::log2((1.+global[y])/(1.+global[x]));
                if(gain>=8.){
                    h[1+2*r*j+c]=x;h[1+2*r*j+r+c]=y;
                    benefit+=gain;row[y]=0;
                }
            }
            row[x]=0;
        }
    }
    if(benefit<pre*.5){body[-1]=0;return 1;}
    if(m>=3)loadSwaps(h,mapA);
    return pre;
}
static void first(void* store,const unsigned* a,const unsigned* b,const void* src,size_t raw)noexcept try{
    auto& s=*static_cast<SeqStore_t*>(store);
    Byte* p=s.litStart;
    auto n=size_t(s.lit-p);
    if(waiting){
        waiting=false;seen=unsigned(n);
        if(n<4096)return;
        if(policy==5){
            clearCounts();observe(store,a,b,src,raw);
            header=trainRank(body-4353);body[-4353]=5;
        }else header=trainSwaps(p,n,policy);
    }
    if(header==1)return;
    if(policy<=2)shuffle(p,p,n,body-header);
    else pairs<true>(p,p,n,mapA);
}catch(...){failed=true;}
static const Byte* wire;
static Byte* unpack(const Byte* a,size_t n,const Byte* b,size_t k)noexcept{
    if(*wire>=3)return inverse(a,n,b,k);
    if(n>maxLit || k>maxLit-n)return nullptr;
    if(k){
        ++splitBlocks;std::memcpy(laneA,a,n);std::memcpy(laneA+n,b,k);a=laneA;n+=k;
    }
    shuffle(laneB,a,n,wire);std::memset(laneB+n,0,64);
    return laneB;
}
static void checkShuffle(){
    Byte h[33]{};
    for(unsigned i=0;i<32;++i)h[1+i]=Byte(i*17);
    for(Byte m:{1,2}){
        *h=m;
        for(unsigned i=0;i<65536;++i)put16(laneA+2*i,Word(i));
        shuffle(laneB,laneA,maxLit,h);
        for(unsigned i=0;i<65536;++i){
            auto c=context(m,Byte(i));
            Byte a=h[1+c],b=h[17+c],v=Byte(i>>8);
            check(laneB[2*i]==Byte(i) && laneB[2*i+1]==(v==a?b:v==b?a:v));
        }
        shuffle(laneB,laneB,maxLit,h);check(!std::memcmp(laneA,laneB,maxLit));
        for(unsigned n=0;n<128;++n){
            shuffle(laneB,laneA+3,n,h);
            shuffle(laneB,laneB,n,h);check(!std::memcmp(laneA+3,laneB,n));
        }
    }
}
struct Runner{
    Adapter a,l;
    Context orig,active;
    Setter hook;
    Install lane;
    Bytes base=Bytes(capacity),packed=Bytes(capacity+scratch),raw=Bytes(block);
    size_t control=0;
    Runner(wchar_t** argv):a(argv[2]),l(argv[3]),orig(a),active(l){
        hook=reinterpret_cast<Setter>(GetProcAddress(l.lib,"setSequenceHook"));
        lane=reinterpret_cast<Install>(GetProcAddress(l.lib,"setLaneHook"));
        check(hook && lane);checkShuffle();
    }
    struct Result{
        size_t size,pre;
        unsigned used,nlit,split;
        double encTime,decTime;
    };
    Result run(char* src,size_t n,unsigned m){
        auto& ctx=m?active:orig;
        auto t=Clock::now();
        policy=m;seen=0;waiting=true;header=1;
        body=(Byte*)packed.data()+scratch;body[-1]=0;
        if(m)hook(first);
        auto bytes=ctx.pack(src,n,m?(char*)body:base.data());
        if(m)hook(nullptr);
        auto encTime=us(Clock::now()-t);
        check(!failed);
        if(!m)control=bytes;
        else if(header==1)check(control==bytes && !std::memcmp(body,base.data(),bytes));
        std::fill_n(raw.data(),n,char(0xcd));splitBlocks=0;
        wire=body-header;
        t=Clock::now();
        if(m){
            check(*wire<=5 && sizeOf(*wire)==header);
            kind=6;
            if(*wire==5)setup<true>(wire,6);
            else if(*wire>=3)loadSwaps(wire,mapB);
            if(*wire)lane(unpack);
        }
        auto got=ctx.a.decode(m?(char*)wire+sizeOf(*wire):base.data(),bytes,raw.data(),n,&ctx.opt);
        if(m && *wire)lane(nullptr);
        auto decTime=us(Clock::now()-t);
        check(got==int64_t(n) && !std::memcmp(raw.data(),src,n));
        return {bytes+(m?header:0),m?header:0,*wire,seen,splitBlocks,encTime,decTime};
    }
};
}
#ifndef STREAM_LIBRARY
int wmain(int argc,wchar_t**argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Runner bench(argv);
    puts("set,frame,raw,mode,used,seen,packed,prefix,splits,encode_us,decode_us");
    visitFrames(argv[1],[&](const char* group,unsigned id,char* src,size_t n){
        for(unsigned j=0;j<=5;++j){
            unsigned m=j?1+(id+j-1)%5:0;
            auto r=bench.run(src,n,m);
            printf("%s,%u,%zu,%u,%u,%u,%zu,%zu,%u,%.2f,%.2f\n",group,id,n,m,r.used,r.nlit,r.size,r.pre,r.split,r.encTime,r.decTime);
        }
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
#endif
