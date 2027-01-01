#include "cmd-parts.hpp"
#include "link-slot.hpp"
#include "ticket.hpp"
using namespace streamlab;
using Tape=linked::Tape;
static Tape reference,trial;
static void reset(Tape& t){
    t.a=1;t.b=4;t.c=8;t.extra=0;t.size=0;
    std::memset(t.freq,0,sizeof(t.freq));
}
template<U mode>__declspec(noinline) static void run(Tape& t,const Cmd* cmd,U n){
    for(U j=0;j<n;++j){
        auto x=cmd[j];
        if constexpr(mode==65535)linked::put(&t,x.literal,x.distance,x.match);
        else ticket::put<mode>(&t,x.literal,x.distance,x.match);
    }
}
template<U cut>static void verify(Tape& t,const Cmd* cmd,U n){
    reset(reference);
    for(U j=0;j<n;++j){
        auto x=cmd[j];
        U l=ZSTD_LLcode(x.literal),m=ZSTD_MLcode(x.match-3);
        U L=LL_bits[l],P=ML_bits[m];
        U dist=x.distance,r=dist==reference.a?1:dist==reference.b?2:dist==reference.c?3:dist+3;
        if(r>2)reference.c=reference.b;
        if(r>1)reference.b=reference.a;
        reference.a=dist;
        U more=std::bit_width(r)-1;
        U d=more<cut?r-1:more+(1u<<cut)-1-cut;
        if(more<cut)more=0;
        ++reference.freq[l];++reference.freq[64+64*(l!=0)+m];
        ++reference.freq[192+32*std::min(l,3u)+d];
        W bits=(x.literal% (1u<<L))|(W((x.match-3)%(1u<<P))<<L)|(W(r%(1u<<more))<<(L+P));
        reference.tokens[j]={U(bits),B(l),B(m),B(d),B(L+P+more)};
        if(L+P+more>32)reference.high[reference.extra++]=U(bits>>32);
    }
    check(t.size==n && t.extra==reference.extra && t.a==reference.a && t.b==reference.b && t.c==reference.c);
    check(!std::memcmp(reference.tokens,t.tokens,n*sizeof(Tape::Symbol)));
    check(!std::memcmp(reference.freq,t.freq,sizeof(t.freq)));
    check(!std::memcmp(reference.high,t.high,t.extra*sizeof(U)));
}
static constexpr U modes[]={65535,32768,0,1,2,3,4,5,6,7,8,12,16,20,21,22,23,28,48,52,53,80,84,116,144,148};
static constexpr U count=std::size(modes);
static constexpr auto methods=[]<size_t...I>(std::index_sequence<I...>){
    return std::array{run<modes[I]>...};
}(std::make_index_sequence<count>{});
int wmain(int argc,wchar_t** argv)try{
    for(U j=0;j<131072;++j){
        U l=ZSTD_LLcode(j),m=ZSTD_MLcode(j);
        check(ticket::length<false>(j)==l+256u*LL_bits[l] && ticket::length<true>(j)==m+256u*ML_bits[m]);
    }
    Cmd edges[35];
    for(U j=0;j<std::size(edges);++j)
        edges[j]={U(131071-j),U(131074-j),j<23?1u<<j:(j%6)+1};
    for(U j=0;j<count;++j){
        reset(trial);methods[j](trial,edges,35);
        if(modes[j]==32768)verify<1>(trial,edges,35);else verify<3>(trial,edges,35);
    }
    puts("set,frame,mode,parts,count,high,ns");
    each(argc,argv,[](U s,U i,size_t,size_t,const auto& all){
        W times[count]{};U k=i,num=0,upper=0;
        for(auto& p:all){
            auto cmd=p.cmd.data();U n=U(p.cmd.size());num+=n;
            check(n<=linked::limit);
            for(U j=0;j<count;++j){
                U index=(k+j)%count;
                reset(trial);
                auto start=Clock::now();
                methods[index](trial,cmd,n);
                auto stop=Clock::now();
                times[index]+=std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count();
                if(modes[index]==32768)verify<1>(trial,cmd,n);
                else {
                    if(j==0 || modes[(index+count-1)%count]==32768)verify<3>(trial,cmd,n);
                    else{
                        check(trial.size==n && trial.extra==reference.extra);
                        check(trial.a==reference.a && trial.b==reference.b && trial.c==reference.c);
                        check(!std::memcmp(reference.tokens,trial.tokens,n*sizeof(Tape::Symbol)));
                        check(!std::memcmp(reference.freq,trial.freq,sizeof(trial.freq)));
                        check(!std::memcmp(reference.high,trial.high,trial.extra*sizeof(U)));
                    }
                }
                if(index==0)upper+=trial.extra;
            }
            ++k;
        }
        for(U j=0;j<count;++j)
            printf("%u,%u,%u,%zu,%u,%u,%llu\n",s,i,modes[j],all.size(),num,upper,times[j]);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
