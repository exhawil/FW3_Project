#include "cmd-window.hpp"
using namespace streamlab;
static Weave<2,false> writer;
static B buf[maxWire];
static Entry work[maxCmd];
int wmain(int argc,wchar_t** argv)try{
    puts("set,frame,section,count,old,trial,g32,g64,g128,g256,gross");
    each(argc,argv,[](U s,U i,size_t,size_t,auto& parts){
        U j=0;
        for(auto& p:parts){
            U n=U(p.cmd.size());
            U a=writer.write(buf,work,p.cmd.data(),n);
            U b=writer.write<1605>(buf,work,p.cmd.data(),n);
            U g[5]{};
            for(U k=0;k<n;++k)if(work[k].d>=23){
                U gain=std::bit_width(p.cmd[k].distance+3)-6;
                for(U t=0;t<4;++t)if(k<(32u<<t))g[t]+=gain;
                g[4]+=gain;
            }
            printf("%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",s,i,j++,n,a,b,g[0],g[1],g[2],g[3],g[4]);
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
