#include "cmd-core.hpp"
using namespace streamlab;
struct Hist {
    U bins[32][64]{};
    void add(U x,U y){++bins[x][y];}
    static double price(U n){return n?n*std::log2(double(n)):0;}
    double cost()const{
        double sum=0;
        for(auto& row:bins){
            U n=0;
            for(U v:row){n+=v;sum-=price(v);}
            sum+=price(n);
        }
        return sum;
    }
};
int wmain(int argc,wchar_t** argv)try{
    puts("set,frame,raw,packed,parts,seq,count,extras,rankbits,lowbits,ll,ml,off,rank,llPrev,mlPrev,dPrev,llM,offM,offL,offLM,offShape,low,lowD,lowM,lowPrev,llD,mlD,mlL");
    each(argc,argv,[](U s,U id,size_t n,size_t bytes,auto& all){
        size_t seq=0,count=0,extras=0,rankbits=0,lowbits=0;
        double costs[19]{};
        for(auto& part:all){
            Hist h[19]{};History reg;U pl=0,pm=0,pd=0,pv=0;
            seq+=part.src.size();count+=part.cmd.size();
            for(auto& c:part.cmd){
                auto l=ZSTD_LLcode(c.literal),m=ZSTD_MLcode(c.match-3);
                U r=reg.rank(c.distance),d=std::bit_width(r)-1;
                reg.insert(c.distance);
                U lc=std::min(3u,l),mc=(m>=2)+(m>=4)+(m>=8),dc=(d>=2)+(d>=8)+(d>=14);
                check(LL_bits[l]==c.extra[0] && ML_bits[m]==c.extra[2]);
                extras+=LL_bits[l]+ML_bits[m];rankbits+=d;
                h[0].add(0,l);h[1].add(0,m);h[2].add(0,c.extra[1]);h[3].add(0,d);
                h[4].add(pl,l);h[5].add(pm,m);h[6].add(pd,d);
                h[7].add(mc,l);h[8].add(mc,d);h[9].add(lc,d);
                h[10].add(mc*4+lc,d);h[11].add((l>0)+2*(m>=4),d);
                if(d>=4){
                    U v=c.distance&15;
                    lowbits+=4;h[12].add(0,v);h[13].add(dc,v);h[14].add(mc,v);h[15].add(pv,v);pv=v;
                }
                h[16].add(dc,l);h[17].add(dc,m);h[18].add(lc,m);
                pl=lc;pm=mc;pd=dc;
            }
            for(U j=0;j<19;++j)costs[j]+=h[j].cost();
        }
        printf("%u,%u,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu",s,id,n,bytes,all.size(),seq,count,extras,rankbits,lowbits);
        for(auto x:costs)printf(",%.3f",x);
        puts("");
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
