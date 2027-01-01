#include "cmd-parts.hpp"
#include "link-slot.hpp"
#include "relay.hpp"
#ifdef DUET_SCREEN
#include "duet.hpp"
#endif
using namespace streamlab;
using Tape=linked::Tape;
static Tape ref,trial;
template<U mode>__declspec(noinline) static void run(Tape& t,const Cmd* cmd,U n){
    t.a=1;t.b=4;t.c=8;t.extra=t.size=0;
    std::memset(t.freq,0,sizeof(t.freq));
#ifdef DUET_SCREEN
    for(U i=0;i<n;++i)duet::issue<mode>(&t,cmd[i].literal,cmd[i].distance,cmd[i].match);
#else
    for(U i=0;i<n;++i)relay::send<mode>(&t,cmd[i].literal,cmd[i].distance,cmd[i].match);
    if constexpr(mode&8)relay::count(&t);
#endif
}
static void compare(){
    check(trial.a==ref.a && trial.b==ref.b && trial.c==ref.c && trial.size==ref.size && trial.extra==ref.extra);
    check(!std::memcmp(trial.freq,ref.freq,sizeof(ref.freq)));
    check(!std::memcmp(trial.high,ref.high,ref.extra*sizeof(U)));
    check(!std::memcmp(trial.tokens,ref.tokens,ref.size*sizeof(Tape::Symbol)));
}
#ifdef DUET_SCREEN
constexpr U modes[]={0,1,2,3,4,5,6,8,9,10,11,12,13,14};
#else
constexpr U modes[]={0,1,2,3,4,5,8,9,10,11,12,13};
#endif
constexpr U count=std::size(modes);
static constexpr auto methods=[]<size_t...I>(std::index_sequence<I...>){
    return std::array{run<modes[I]>...};
}(std::make_index_sequence<count>{});
int wmain(int argc,wchar_t** argv)try{
    Cmd test[1024];
#ifdef DUET_SCREEN
    for(U k=0;k<64;++k){
        for(U j=0;j<1024;++j)
            test[j]={k*4+j/256,3+(j%256),j%7?j+1:4194303};
        run<0>(ref,test,1024);
        for(auto f:methods){f(trial,test,1024);compare();}
    }
#endif
    for(U k=0;k<128;++k){
        for(U j=0;j<1024;++j){
            U i=k*1024+j;
            test[j]={i,3+(131071-i),j%5==0?1+(j%4):1u<<(j%23)};
        }
        run<0>(ref,test,1024);
        for(auto f:methods){f(trial,test,1024);compare();}
    }
    puts("set,frame,mode,parts,count,high,small,shortgap,ns");
    each(argc,argv,[](U s,U i,size_t,size_t,const auto& all){
        if(s>2)return;
        W times[count]{};
        U k=i,total=0,high=0,smallPair=0,shortgap=0;
        for(auto& p:all){
            auto cmd=p.cmd.data();U n=U(p.cmd.size());
            run<0>(ref,cmd,n);
            total+=n;high+=ref.extra;
            for(auto c:p.cmd){
                smallPair+=c.literal<256 && c.match-3<256;
                shortgap+=c.literal<=16;
            }
            for(U j=0;j<count;++j){
                U m=(k+j)%count;
                auto start=Clock::now();
                methods[m](trial,cmd,n);
                auto stop=Clock::now();
                times[m]+=std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count();
                compare();
            }
            ++k;
        }
        for(U j=0;j<count;++j)printf("%u,%u,%u,%zu,%u,%u,%u,%u,%llu\n",s,i,modes[j],all.size(),total,high,smallPair,shortgap,times[j]);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
