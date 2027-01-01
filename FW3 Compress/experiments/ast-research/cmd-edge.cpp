#include "cmd-window.hpp"
#ifdef CMD_PULSE
#include "cmd-pulse.hpp"
#endif
#include <random>
using namespace streamlab;
struct Guard{
    B* base,*end;
    explicit Guard(size_t cap){
        cap=(cap+4095)&~size_t(4095);
        base=(B*)VirtualAlloc(nullptr,cap+8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
        DWORD old;check(base && VirtualProtect(base,4096,PAGE_NOACCESS,&old));
        end=base+4096+cap;check(VirtualProtect(end,4096,PAGE_NOACCESS,&old));
    }
    ~Guard(){VirtualFree(base,0,MEM_RELEASE);}
};
static Weave<2,false> writer;
static Windows reader2;
#ifdef CMD_PULSE
static Pulse candidate;
#endif
static Cmd input[maxCmd];
struct Triple{U l,m,d;};
static Triple out[maxCmd];
#ifdef CMD_PULSE
static Triple baseline[maxCmd];
#endif
static Entry tmp[maxCmd];
static B saved[maxWire];
int wmain(int argc,wchar_t** argv)try{
    check(argc==2);
    Guard wire(maxWire),data(block),other(block),frame(capacity);
    std::mt19937 rng(1525);
    U tests=0,bad=0,flips=0;
    for(U i=0;i<384;++i){
        U n=i<128?i:i<160?maxCmd-(i-128):rng()%8192;
#ifdef CMD_ECHO_GATE
        if(i>=160 && i<164)n=std::array{127u,128u,21844u,21845u}[i-160];
#endif
        for(U j=0;j<n;++j){
            auto& c=input[j];
            c.literal=i%5==0?131071:i%5==1?0:i%5==2?llBase[j%36]:rng()%8192;
            c.match=i%5==0?131074:i%5==1?3:i%5==2?mlBase[j%53]:3+rng()%8192;
            c.distance=i%5==0?4194304:i%5==1?1:i%5==2?1u<<(j%23):1+rng()%(i%5==3?8:4194304);
#ifdef CMD_ECHO_GATE
            if(i>=160 && (i<164 || i%3==0))c.distance=1024+(j%16);
#endif
        }
#ifdef CMD_ECHO
        constexpr U pred=CMD_ECHO;
#else
        constexpr U pred=0;
#endif
#ifdef CMD_ECHO_GATE
        U z=writer.selected(wire.end-maxWire,tmp,input,n);check(z<=maxWire);
        if(i>=160 && i<164)check(hasEcho(wire.end-maxWire,z)==(i==161 || i==162));
#else
        U z=writer.write<pred>(wire.end-maxWire,tmp,input,n);check(z<=maxWire);
#endif
        std::memcpy(saved,wire.end-maxWire,z);
        for(B* p:{wire.base+4096,wire.end-z}){
            std::memcpy(p,saved,z);
            auto read=[&](U bytes){
                auto store=[](U j,U l,U m,U d){out[j]={l,m,d};};
#ifdef CMD_PULSE
                U a,b;
                try{a=reader2.read<2,false,2>(p,bytes,[](U j,U l,U m,U d){baseline[j]={l,m,d};});}
                catch(const std::runtime_error&){a=~0u;}
                try{b=candidate.read<CMD_PULSE>(p,bytes,store);}
                catch(const std::runtime_error&){b=~0u;}
                check(a==b && (a==~0u || (a<=maxCmd && !memcmp(out,baseline,a*sizeof(Triple)))));
                return b;
#else
#ifdef CMD_ECHO_GATE
                try{return hasEcho(p,bytes)?reader2.read<2,false,2,pred,true>(p,bytes,store):
                                           reader2.read<2,false,2>(p,bytes,store);}
#else
                try{return reader2.read<2,false,2,pred>(p,bytes,store);}
#endif
                catch(const std::runtime_error&){return ~0u;}
#endif
            };
            check(read(z)==n);++tests;
#ifdef CMD_ECHO
            History h;Echo<pred> predictor;
            for(U j=0;j<n;++j){
                auto& x=out[j];
                x.d=predictor.decode(h,x.d,x.l,x.m);
                predictor.advance(x.d,x.l,x.m);
                writer.advance(h,x.d);
            }
#else
            resolveRanks(out,n);
#endif
            for(U j=0;j<n;++j)check(out[j].l==input[j].literal && out[j].m==input[j].match && out[j].d==input[j].distance);
            for(U len:{0u,1u}){check(read(len)==~0u);++bad;}
            if(n){
                check(read(8)==~0u);++bad;
                p[z-1]=0;check(read(z)==~0u);++bad;p[z-1]=saved[z-1];
#ifdef CMD_ECHO_GATE
                p[0]=B(echoMark);p[1]=B(echoMark>>8);
#else
                p[0]=p[1]=255;
#endif
                check(read(z)==~0u);++bad;std::memcpy(p,saved,2);
                for(U t=0;t<8;++t){
                    U q=rng()%z;p[q]^=B(1u<<(rng()%8));read(z);p[q]=saved[q];++flips;
                }
            }
        }
    }
    Adapter a(argv[1]);Context ctx(a);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(a.lib,name));check(f);f(4);
    }
    U frames=0,errors=0,custom=0;
    for(U shape=0;shape<9;++shape){
        for(U j=0;j<block;++j){
            U k=shape<6?shape:(j/131072+shape)%6;
            U v=rng();(data.end-block)[j]=B(k==0?0:k==1?v:k==2?v%6:k==3?j%47:
                k==4?(j%32768<800?v:0):32+v%64);
        }
        for(U n:{4095u,4096u,4097u,8191u,16384u,65535u,65536u,65537u,131071u,131072u,131073u,
                 262143u,262144u,262145u,524288u,1048576u,2097151u,4194303u,4194304u}){
            auto p=(char*)data.end-n;
            auto z=ctx.pack(p,n,(char*)frame.end-capacity);
            auto buf=(char*)frame.end-z;std::memmove(buf,frame.end-capacity,z);
            auto dest=(char*)other.end-n;
            ctx.restore(buf,z,p,dest,n);++frames;
            auto h=9+(B(buf[0])==243?(n+131071)/131072:0);
#ifdef CMD_LADDER
#ifdef WIDE_PHRASE
            constexpr U expected=238;
#else
            constexpr U expected=236;
#endif
static_assert(CMD_LADDER==11 && CMD_TIER==10 && CMD_FOLD==3);
#elif defined(CMD_TIER) && CMD_TIER
            constexpr U expected=234;
static_assert(CMD_TIER==10 && CMD_FOLD==3);
#elif defined(CMD_FOLD) && CMD_FOLD>1
            constexpr U expected=232;
static_assert(CMD_FOLD==3);
#elif defined(CMD_ECHO_GATE)
            constexpr U expected=230;
#elif defined(CMD_ECHO)
            constexpr U expected=228;
#elif defined(CMD_PEAK)
            constexpr U expected=226;
#else
            constexpr U expected=224;
#endif
            if(B(buf[h])==expected || B(buf[h])==expected+1){
                ++custom;
                auto reject=[&](size_t len){check(!a.decode(buf,len,dest,n,&ctx.opt));++errors;};
                buf[1]^=1;reject(z);buf[1]^=1;reject(z-1);
                auto tag=buf[h];buf[h]=char(expected^2);reject(z);buf[h]=tag;
            }
        }
    }
    puts("sections,invalid,flips,frames,custom,rejects");
    printf("%u,%u,%u,%u,%u,%u\n",tests,bad,flips,frames,custom,errors);return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
