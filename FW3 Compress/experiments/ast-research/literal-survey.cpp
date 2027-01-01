// Untimed causal rank transforms. Statistics only. No changes to the stream.
#include "sequence-driver.hpp"
namespace {
using Counts=std::array<unsigned,256>;
using Map=std::array<Byte,256>;
struct Model{
    Counts train[16]{};
    Map rank[16]{};
    void refresh(const Counts& prior){
        std::array<unsigned,256> order;
        for(unsigned i=0;i<16;++i){
            // Back off to the global order on sparse contexts.
            auto& counts=train[i];
            unsigned weight=std::max(1u,std::accumulate(counts.begin(),counts.end(),0u)/4096);
            for(unsigned j=0;j<256;++j){
                unsigned v=std::min(0xffffffu,counts[j]*128/weight+std::min(prior[j],65535u));
                order[j]=(v<<8)|(255-j);
            }
            std::sort(order.begin(),order.end(),std::greater<unsigned>());
            for(unsigned j=0;j<256;++j)rank[i][255-(order[j]&255)]=Byte(j);
        }
    }
};
constexpr unsigned modes=14;
static const char* names[modes]={"plain","gap","column","last_hi","last_lo","ref_hi","ref_lo","ref_class",
                               "literal_hi","literal_lo","literal4_hi","literal8_hi","literal16_hi","head_delta"};
struct Lab{
    static constexpr unsigned cases=1;
    static inline bool failed=false;
    static inline Model models[modes];
    static inline unsigned blocks,total,matched,heads,same,closeBytes,refCount;
    static inline double entropy[modes];
    static inline Counts prior;
    static void begin(unsigned){
        failed=false;
        blocks=total=matched=heads=same=closeBytes=refCount=0;
        prior={};
        for(unsigned m=0;m<modes;++m){
            entropy[m]=0;
            models[m]=Model{};
            for(auto& lut:models[m].rank)std::iota(lut.begin(),lut.end(),Byte(0));
        }
    }
    static void observe(void* store,const unsigned* input,const unsigned* output,const void* raw,size_t size)noexcept try{
        auto& s=*static_cast<SeqStore_t*>(store);
        auto data=static_cast<const Byte*>(raw);
        if(blocks && blocks%4==0)for(unsigned m=1;m<modes-1;++m)models[m].refresh(prior);
        ++blocks;
        Counts counts[modes]{};
        size_t pos=0,lit=0;
        unsigned rep[3]={input[0],input[1],input[2]};
        auto literals=[&](size_t n){
            check(pos+n<=size && lit+n<=size_t(s.lit-s.litStart));
            for(size_t j=0;j<n;++j,++pos,++lit){
                const auto b=data[pos];
                check(b==s.litStart[lit]);
                const auto prev=pos?data[pos-1]:0;
                const auto valid=pos>=rep[0];
                const auto ref=valid?data[pos-rep[0]]:0;
                const auto last=lit?s.litStart[lit-1]:0;
                const unsigned ctx[]={0,unsigned(std::min<size_t>(j,15)),unsigned(pos%16),
                    unsigned(prev>>4),unsigned(prev&15),unsigned(ref>>4),unsigned(ref&15),
                    unsigned((j==0?8:0)+(ref>>5)),unsigned(last>>4),unsigned(last&15),
                    unsigned(lit>=4?s.litStart[lit-4]>>4:0),unsigned(lit>=8?s.litStart[lit-8]>>4:0),
                    unsigned(lit>=16?s.litStart[lit-16]>>4:0)};
                static_assert(std::size(ctx)==modes-1);
                if(valid){++refCount;same+=ref==b;closeBytes+=Byte(b-ref+4)<=8;}
                ++prior[b];++counts[0][b];
                ++counts[modes-1][j==0 && valid?Byte(b-ref):b];
                for(unsigned m=1;m<modes-1;++m){
                    auto& model=models[m];
                    ++counts[m][model.rank[ctx[m]][b]];
                    ++model.train[ctx[m]][b];
                }
            }
            heads+=n!=0;
        };
        for(auto seq=s.sequencesStart;seq!=s.sequences;++seq){
            auto len=ZSTD_getSequenceLength(&s,seq);
            literals(len.litLength);
            ZSTD_updateRep(rep,seq->offBase,len.litLength==0);
            pos+=len.matchLength;
            matched+=len.matchLength;
            check(pos<=size);
        }
        literals(size-pos);
        check(lit==size_t(s.lit-s.litStart));
        if(s.sequences!=s.sequencesStart)check(std::equal(rep,rep+3,output));
        for(unsigned m=0;m<modes;++m)for(unsigned count:counts[m])
            if(count)entropy[m]+=double(count)*std::log2(double(lit)/count)/8;
        total+=unsigned(lit);
    }catch(...){failed=true;}
    static void header(){
        printf("set,frame,route,raw,packed,blocks,literals,matched,runs,valid,equal,closeBytes");
        for(auto name:names)printf(",%s",name);
        puts("");
    }
    static void report(const char* group,unsigned frame,unsigned route,size_t n,size_t bytes){
        printf("%s,%u,%u,%zu,%zu,%u,%u,%u,%u,%u,%u,%u",group,frame,route,n,bytes,blocks,total,matched,heads,refCount,same,closeBytes);
        for(auto v:entropy)printf(",%.3f",v);
        puts("");
    }
};
}
int wmain(int argc,wchar_t** argv){return explore<Lab>(argc,argv);}
