// Gather per-position histograms only from training frames. Check all
// normalized tables against the real bitstream as read backwards.
#include "cmd-pulse.hpp"
using namespace streamlab;
static Weave<2,false> writer;
static Entry tmp[maxCmd];
static B buf[maxWire];
static U hits[2][2][7][53][257];
static constexpr U sizes[]={33,42,42,27,27,27,27};
int wmain(int argc,wchar_t** argv)try{
    puts("set,half,table,symbol,value,hits");
    each(argc,argv,[](U s,U i,size_t,size_t,const auto& all){
        if(s>2)return;
        for(auto& p:all){
            if(p.cmd.empty())continue;
            U z=writer.write<0,516,3,0,10>(buf,tmp,p.cmd.data(),U(p.cmd.size()));
            check(z<=maxWire && z>8 && buf[z-1]);
            Source src{buf+8,U((z-9)*8+std::bit_width(buf[z-1])-1)};
            for(U j=7;j-->0;){
                auto& model=j>=3?writer.off[j-3]:j?writer.ml[j-1]:writer.ll;
                U sum=0;
                for(U a=sizes[j];a-->0;){
                    U v=src.frequency();
                    check(v<=256 && v==model.count[a]);sum+=v;
                    ++hits[s-1][i&1][j][a][v];
                }
                check(sum==256);
            }
        }
    });
    for(U s=0;s<2;++s)for(U h=0;h<2;++h)for(U j=0;j<7;++j)
        for(U a=0;a<sizes[j];++a)for(U v=0;v<=256;++v)if(U n=hits[s][h][j][a][v])
            printf("%u,%u,%u,%u,%u,%u\n",s+1,h,j,a,v,n);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
