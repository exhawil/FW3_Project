// Isolate actual copy coverage in stock-decoded 151 frames.
// Diagnostic callbacks are disabled outside the instrumented builds.
#include "adapter.hpp"
#include <array>
using U=unsigned;
struct Probe {U source=0,write=0,read=0;};
static std::vector<Probe> indexMap(block);
static size_t slots,lookups;
static void observe(U p,U a,U b,U gap,U mode,U log){
    check(p+gap<block && gap<=1);
    ++slots;
    indexMap[p].write=log;
    if(gap){
        slots++;lookups+=2;
        indexMap[p]={a,log,log};
        indexMap[p+gap]={b,log,log};
    }
}
struct Hit {size_t start,n,d,gap,section;};
struct Trace {
    std::vector<Hit> hits;
    Bytes used;
    size_t pos=0,remaining=0,literals=0,litBytes=0,seqBytes=0,copied=0,compressed=0;
    explicit Trace(size_t n):used(n){}
};
static Trace* tr;
static char *dst,*raw;
static void emit(void* at,size_t a,size_t b,size_t c){
    auto& t=*tr;
    if(at){
        size_t start=static_cast<char*>(at)-dst;
        check(start>=t.pos+t.remaining && start<t.used.size());
        t.pos=start;t.remaining=a;t.literals+=a;t.litBytes+=b;t.seqBytes+=c;t.compressed++;
        return;
    }
    check(a<=t.remaining && b>=3);t.remaining-=a;t.pos+=a;
    check(c && c<=t.pos && t.pos+b<=t.used.size() && !memcmp(raw+t.pos,raw+t.pos-c,b));
    t.hits.push_back({t.pos,b,c,a,t.compressed});
    std::fill_n(t.used.begin()+t.pos,b,1);
    t.copied+=b;t.pos+=b;
}
// Availability of an aligned direct six-byte seed inside this exact
// copy. Does not infer alternate offsets, rep matches or parser intent.
static U reason(Hit h){
    U best=0;
    for(size_t i=h.start;i+6<=h.start+h.n;++i){
        auto& t=indexMap[i];if(!t.read)continue;
        auto& s=indexMap[i-h.d];
        if(t.source==i-h.d+1)return 5;
        best=std::max(best,!s.write?2u:s.write!=t.read?3u:4u);
    }
    return h.n<6?0:std::max(best,1u);
}
static void report(size_t frame,U codec,const Trace& t,const Trace& other,size_t packed,U tag){
    std::array<size_t,6> dist{},why{};
    std::array<size_t,4> gap{};
    size_t gain=0;
    for(auto h:t.hits){
        auto n=std::count(other.used.begin()+h.start,other.used.begin()+h.start+h.n,0);
        if(!n)continue;
        gain+=n;
        dist[h.d<=64?0:h.d<=4096?1:h.d<=65536?2:h.d<=262144?3:h.d<=1048576?4:5]+=n;
        gap[h.gap<64?0:h.gap<512?1:h.gap<4096?2:3]+=n;
        if(codec==1417)why[reason(h)]+=n;
    }
    check(t.pos+t.remaining<=t.used.size());
    printf("%zu,%u,%zu,%zu,%u,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu",frame,codec,t.used.size(),packed,tag,
           t.compressed,t.literals,t.litBytes,t.seqBytes,t.hits.size(),t.copied,gain,slots,lookups);
    for(auto n:dist)printf(",%zu",n);
    for(auto n:gap)printf(",%zu",n);
    for(auto n:why)printf(",%zu",n);
    puts("");
}
#ifdef LEAD_RUN
#include "lead-study.hpp"
#endif
int wmain(int argc,wchar_t** argv)try{
    check(argc==7);
    Adapter a(argv[2]),b(argv[3]),c(argv[4]),diag(argv[5]),stock(argv[6]);
    Context ref(a),fast(b),dense(c),audit(diag),test(stock);
    auto set=(void(*)(decltype(&observe)))GetProcAddress(diag.lib,"retainedSet");
    auto watch=(void(*)(decltype(&emit)))GetProcAddress(stock.lib,"traceSet");
    check(set && watch);
    Bytes input(610000000),out(block),buf(capacity),orig(capacity);
    size_t used=0;
    for(unsigned file=0;file<1000;++file){
        char part[32];std::snprintf(part,sizeof(part),"%04u.bin",file);
        std::ifstream f(fs::path(argv[1])/part,std::ios::binary|std::ios::ate);
        check(bool(f));size_t left=size_t(f.tellg());f.seekg(0);
        check(left<=input.size()-used && bool(f.read(input.data()+used,left)));used+=left;
    }
    check(used==input.size());dst=out.data();
#ifdef LEAD_RUN
    auto lead=(void(*)(const U*,U*))GetProcAddress(diag.lib,"leadSet");
    check(lead!=nullptr);
    puts("frame,mode,raw,tag,base,teacher,packed,groups,multi,miss,first,follow,shortOnly,hints,redirects,offers,absent,recovered,lead,tail,other,newCopy,lost,reads,stores,litBytes,seqBytes");
#else
    puts("frame,codec,raw,packed,tag,blocks,literals,litBytes,seqBytes,hits,copied,gain,slots757,reads757,d64,d4k,d64k,d256k,d1m,far,g64,g512,g4096,long,short,notProbed,noSource,width,displaced,present");
#endif
    for(size_t i=0;i*block<used;++i){
        size_t n=std::min(block,used-i*block);raw=input.data()+i*block;
        Trace x(n),y(n),z(n);
        std::fill(indexMap.begin(),indexMap.end(),Probe{});slots=lookups=0;
        auto measure=[&](Context& ctx,Trace& t){
            auto bytes=ctx.pack(raw,n,buf.data());
            ref.restore(buf.data(),bytes,raw,dst,n);
            check((unsigned char)buf[0]==151);
            auto tag=(unsigned char)buf[9];
            if(&ctx==&fast){
                set(observe);auto count=audit.pack(raw,n,orig.data());set(nullptr);
                check(count==bytes && !memcmp(orig.data(),buf.data(),count));
            }
            if(tag!=139){
                tr=&t;watch(emit);test.restore(buf.data(),bytes,raw,dst,n);watch(nullptr);
                check(t.compressed && t.literals+t.copied<=n && t.litBytes+t.seqBytes<bytes);
            }
            return std::pair(bytes,tag);
        };
        auto [l,u]=measure(ref,x);auto [m,v]=measure(fast,y);auto [r,w]=measure(dense,z);
        check((u==139)==(v==139) && (u==139)==(w==139));
#ifdef LEAD_RUN
        study(i,n,v,y,z,m,r,ref,audit,orig,buf,test,lead,set,watch);
#else
        report(i,659,x,x,l,u);report(i,757,y,z,m,v);report(i,1417,z,y,r,w);
#endif
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
