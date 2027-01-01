// Fixed original and accelerated writers. Compare every compressed byte.
#include "adapter.hpp"
#ifdef JOIN_PANEL
#include <span>
using Byte=unsigned char;
using Input=std::span<const Byte>;
#include "profile.hpp"
#endif
#include <chrono>
#ifdef WIDE_POLICY
#include "wide-policy.hpp"
#endif
using Fn=void(*)(unsigned);
using Clock=std::chrono::steady_clock;
static void setup(Adapter& a){
    auto write=Fn(GetProcAddress(a.lib,"setDuo"));
    auto read=Fn(GetProcAddress(a.lib,"setDuoKernel"));
    check(write && read);write(4);read(4);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc>=5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[1]),b(argv[2]),c(argv[3]);
    setup(b);setup(c);
#ifdef LINK_PANEL
    setup(a);
#endif
    Context ref(a),old(b),fast(c);
    Bytes input(block),gold(capacity),packed(capacity),out(block);
    puts("file,frame,raw,tag,trial,mode,packed,enc,dec"
#ifdef WIDE_POLICY
        ",votes"
#endif
    );
    for(int i=4;i<argc;++i){
        std::ifstream f(argv[i],std::ios::binary);check(bool(f));
        for(unsigned j=0;;++j){
            f.read(input.data(),block);size_t n=size_t(f.gcount());
            if(!n){check(f.eof());break;}
            auto expect=old.pack(input.data(),n,gold.data());
#ifdef JOIN_PANEL
            const bool textFrame=selectProfile({(const Byte*)input.data(),n})==77;
            auto trial=fast.pack(input.data(),n,packed.data());
            if(!textFrame)check(trial==expect && !memcmp(gold.data(),packed.data(),trial));
            old.restore(packed.data(),trial,input.data(),out.data(),n);
            fast.restore(gold.data(),expect,input.data(),out.data(),n);
            Bytes reference(packed.begin(),packed.begin()+trial);
#endif
#ifdef WIDE_POLICY
            auto vote=wide::votes(reinterpret_cast<const uint8_t*>(input.data()),n);
            Bytes control(capacity);
            auto plain=ref.pack(input.data(),n,control.data());
#if defined(LINK_PANEL) && !defined(FOLD_BATCH)
            check(plain==expect && !memcmp(control.data(),gold.data(),plain));
#endif
#endif
#if defined(PHRASE_TWO) && !defined(PHRASE_BATCH)
            for(int t=-1;t<6;++t)for(unsigned m=0;m<2;++m){
                auto mode=2*((m+i+j+t+1)%2);
#else
            for(int t=-1;t<6;++t)for(unsigned m=0;m<3;++m){
                auto mode=(m+i+j+t+1)%3;
#endif
                Context& ctx=mode==0?ref:mode==1?old:fast;
                auto start=Clock::now();
                auto size=ctx.pack(input.data(),n,packed.data());
                auto stop=Clock::now();
#ifdef JOIN_PANEL
                if(mode==2)check(size==trial && !memcmp(reference.data(),packed.data(),size));
#endif
#ifdef WIDE_HYBRID
                if(mode==0 || vote<=8)check(size==plain && !memcmp(control.data(),packed.data(),size));
#ifdef CMD_SAME
                if(mode)check(size==expect && !memcmp(gold.data(),packed.data(),size));
#else
                if(mode==1)check(size==expect && !memcmp(gold.data(),packed.data(),size));
#endif
                if(mode==2){
                    auto at=9+(static_cast<uint8_t>(packed[0])==243?(n+131071)/131072:0);
                    check(size>at);
#ifdef CMD_DIRECT
                    auto code=static_cast<uint8_t>(packed[at]);
#if defined(ROUTE_SAME)
                    check(size==plain && !memcmp(control.data(),packed.data(),size));
#elif defined(PHRASE_TWO) || defined(PHRASE_BATCH)
                    if(code!=238 && code!=239)check(size==plain && !memcmp(control.data(),packed.data(),size));
                    else check(plain>at && uint8_t(control[at])+2==code);
#elif defined(LADDER_BATCH)
                    if(code!=236 && code!=237)check(size==plain && !memcmp(control.data(),packed.data(),size));
                    else check(plain>at && uint8_t(control[at])+2==code);
#elif defined(TIER_BATCH)
                    if(code!=234 && code!=235)check(size==plain && !memcmp(control.data(),packed.data(),size));
                    else check(plain>at && uint8_t(control[at])+2==code);
#elif defined(FOLD_BATCH)
                    if(code!=232 && code!=233)check(size==plain && !memcmp(control.data(),packed.data(),size));
                    else check(uint8_t(control[at])+8==code);
#elif defined(CMD_ECHO_GATE)
                    if(code!=230 && code!=231)check(size==plain && !memcmp(control.data(),packed.data(),size));
#elif defined(CMD_ECHO)
                    if(code!=228 && code!=229)check(size==plain && !memcmp(control.data(),packed.data(),size));
#elif defined(CMD_PEAK)
                    if(code!=226 && code!=227)check(size==plain && !memcmp(control.data(),packed.data(),size));
#else
                    if(code!=224 && code!=225)check(size==plain && !memcmp(control.data(),packed.data(),size));
#endif
#else
                    if(static_cast<uint8_t>(packed[at])!=218)check(size==plain && !memcmp(control.data(),packed.data(),size));
#endif
                }
#elif defined(WIDE_POLICY)
                bool isWide=mode==1 || (mode==2 && vote>8);
                check(size==(isWide?expect:plain) && !memcmp((isWide?gold:control).data(),packed.data(),size));
#else
                if(mode)check(size==expect && !memcmp(gold.data(),packed.data(),size));
#endif
                std::fill_n(out.data(),n,char(0xcd));
                auto d0=Clock::now();
                auto got=ctx.a.decode(packed.data(),size,out.data(),n,&ctx.opt);
                auto d1=Clock::now();
                check(got==n && !memcmp(input.data(),out.data(),n));
                auto us=[](auto d){return std::chrono::duration<double,std::micro>(d).count();};
                printf("%d,%u,%zu,%u,%d,%u,%zu,%.3f,%.3f",i-4,j,n,(unsigned char)packed[0],t,mode,size,us(stop-start),us(d1-d0));
#ifdef WIDE_POLICY
                printf(",%u",vote);
#endif
                puts("");
            }
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
