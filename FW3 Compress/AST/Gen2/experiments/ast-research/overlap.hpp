#pragma once
#include <cstdio>
#include <bit>
// Offline oracle. Only score substitutions whose effects on the next
// command are observable. Never modify the history used by the encoder.
namespace overlap {
struct Row {
    unsigned long long direct=0,bytes=0,offset=0,hit=0,longer=0,reach=0;
    unsigned long long clear=0,merges=0,partial=0,bits=0,offsetWins=0;
};
struct Probe {unsigned start=0,stop=0,cost=0;};
struct State {
    Row rows[4][3][7]{};
    Row* active=nullptr;
    Probe choice[7]{};
    unsigned stop=0,price=0;
    void close(unsigned next,unsigned tail,unsigned charge){
        if(!active)return;
        for(int i=0;i<7;++i){
            auto &r=active[i];
            const auto b=choice[i];
            if(!b.stop)continue;
            ++r.hit;
            r.longer+=b.stop>stop;
            r.reach+=b.stop>stop?b.stop-stop:0;
            // If it ends inside the next match we cannot price a
            // substitution without reparsing. Keep this case separate.
            if(b.stop>next && b.stop<tail){++r.partial;continue;}
            const bool merge=tail>next && b.stop>=tail;
            // Price through the end of the next match at most. Further
            // commands and future repcode state are deliberately excluded.
            const auto saved=merge?next: b.stop;
            const int gain=6*(int(saved)-int(stop)-int(b.start))+
                int(price)-int(b.cost)+(merge?int(charge)+9:0);
            if(gain<=0)continue;
            r.bits+=gain;
            ++r.clear;
            r.offsetWins+=b.stop<=stop;
            r.merges+=merge;
        }
        active=nullptr;
    }
    void begin(unsigned run,unsigned size,unsigned offset,unsigned end){
        active=rows[run][offset<=4096?0:offset<=65536?1:2];
        price=std::bit_width(offset+3)-1;
        stop=end;
        for(int i=0;i<7;++i){
            choice[i]={};
            ++active[i].direct;
            active[i].bytes+=size;
            active[i].offset+=price;
        }
    }
    void offer(unsigned lane,unsigned start,unsigned end,unsigned offset){
        const unsigned cost=std::bit_width(offset+3)-1;
        choice[lane]={start,end,cost};
        auto best=choice[0];
        if(!best.stop || (end-start)*6+best.cost>(best.stop-best.start)*6+cost)
            choice[0]=choice[lane];
    }
};
static thread_local State data;
extern "C" void resetOverlap(){data=State{};}
extern "C" void dumpOverlap(const char* set,unsigned block,unsigned route,size_t bytes){
    for(unsigned j=0;j<4;++j)for(unsigned k=0;k<3;++k)for(unsigned i=0;i<7;++i){
        const auto& r=data.rows[j][k][i];
        std::printf("%s,%u,%u,%zu,%u,%u,%u,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n",
            set,block,route,bytes,j,k,i,r.direct,r.bytes,r.offset,r.hit,r.longer,r.reach,
            r.clear,r.merges,r.partial,r.bits,r.offsetWins);
    }
}
}
