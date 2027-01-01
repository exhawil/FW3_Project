#include "cmd-parts.hpp"
#include <cmath>
using namespace streamlab;
// Charge each length interval independently. The correction term
// values one more slot at its first-order cost in a fixed 256-slot
// model. It cancels on any normalized histogram.
struct Bill{
    double exact=0,rounded=0,tax=0;
    W head=0,uses=0;
    void add(U n,U total,U width,U start){
        uses+=n;
        U slots=total?(n?std::max(1u,(n*256+total/2)/total):0):(start==0?256:0);
        head+=2*std::bit_width(slots+1)-1;
        if(!n)return;
        exact+=n*(width+std::log2(double(total)/n));
        rounded+=n*(width+8-std::log2(double(slots)));
        tax+=(double(total)*slots/256-n)*1.4426950408889634;
    }
};
struct Cost{
    // Level 8 covers [0,256), then a logarithmic tail.
    Bill tree[512],tail[9];
    U total=0,at[512]{},end[9]{};
    void count(U value){
        if(value<256)++at[256+value];
        else ++end[std::bit_width(value)-9];
        ++total;
    }
    void charge(){
        for(U j=256;--j;)at[j]=at[2*j]+at[2*j+1];
        for(U j=1;j<512;++j){
            U w=9-std::bit_width(j),start=(j<<w)-256;
            tree[j].add(at[j],total,w,start);
        }
        for(U j=0;j<9;++j)tail[j].add(end[j],total,j+8,256u<<j);
        total=0;std::memset(at,0,sizeof(at));std::memset(end,0,sizeof(end));
    }
};
static Cost bills[2][2][3];
int wmain(int argc,wchar_t** argv)try{
    each(argc,argv,[](U s,U i,size_t,size_t,const auto& all){
        if(s>2)return;
        auto& t=bills[s-1][i&1];
        for(auto& p:all){
            if(p.cmd.empty())continue;
            for(auto& x:p.cmd){
                check(x.literal<131072 && x.match>=3 && x.match-3<131072);
                t[0].count(x.literal);t[1+(x.literal!=0)].count(x.match-3);
            }
            for(auto& model:t)model.charge();
        }
    });
    puts("set,half,model,start,width,uses,exact,rounded,tax,head");
    for(U s=0;s<2;++s)for(U h=0;h<2;++h)for(U m=0;m<3;++m){
        auto emit=[&](U start,U w,Bill t){
            printf("%u,%u,%u,%u,%u,%llu,%.6f,%.6f,%.6f,%llu\n",s+1,h,m,start,w,t.uses,t.exact,t.rounded,t.tax,t.head);
        };
        auto& t=bills[s][h][m];
        for(U j=1;j<512;++j){
            U w=9-std::bit_width(j);emit((j<<w)-256,w,t.tree[j]);
        }
        for(U j=0;j<9;++j)emit(256u<<j,j+8,t.tail[j]);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
