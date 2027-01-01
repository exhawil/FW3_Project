// Offline dynamic program over all legal Zstd repeat codes. Keep every
// match boundary, distance and both endpoint histories fixed.
#include "sequence-driver.hpp"
using Reps=std::array<unsigned,3>;
static unsigned resolve(Reps r,unsigned c,bool zero){
    if(c>3)return c-3;
    unsigned i=c-1+zero;
    return i==3?r[0]-1:r[i];
}
static Reps advance(Reps r,unsigned c,bool zero){
    ZSTD_updateRep(r.data(),c,zero);return r;
}
struct Step{unsigned distance,code;bool zero;Reps after;};
struct Node{Reps r;unsigned cost,from,code,edits;};
struct Stats{
    unsigned blocks,commands,explicitCount,eligible,changed,converted,forced,peak,originalBits,newBits;
};
static Stats stats;
static std::vector<Step> path;
static std::vector<Node> nodes;
static unsigned price[32];
static unsigned method;
static unsigned bits(unsigned c){return std::bit_width(c)-1;}
static void optimize(SeqDef* seq,unsigned begin,unsigned finish,Reps initial){
    nodes.clear();nodes.push_back({initial,0,0,0,0});
    unsigned start=0;
    for(unsigned i=begin;i<finish;++i){
        const auto& x=path[i];
        unsigned next=unsigned(nodes.size());
        for(unsigned k=start;k<next;++k){
            const auto prev=nodes[k];
            auto add=[&](unsigned code){
                Reps r=advance(prev.r,code,x.zero);
                if(i+1==finish && r!=x.after)return;
                const Node n{r,prev.cost+price[bits(code)],k,code,prev.edits+(code!=x.code)};
                for(unsigned j=next;j<nodes.size();++j)if(nodes[j].r==r){
                    if(n.cost<nodes[j].cost || (n.cost==nodes[j].cost && n.edits<nodes[j].edits))nodes[j]=n;
                    return;
                }
                nodes.push_back(n);
            };
            add(x.distance+3);
            for(unsigned c=1;c<=3;++c)if(resolve(prev.r,c,x.zero)==x.distance)add(c);
        }
        start=next;
        check(nodes.size()>next);
        stats.peak=std::max(stats.peak,unsigned(nodes.size())-next);
    }
    check(nodes.size()==start+1);
    for(unsigned j=finish;j>begin;--j){
        const auto& n=nodes[start];
        seq[j-1].offBase=n.code;
        start=n.from;
    }
    check(!start);
}
struct Trial{
    static constexpr unsigned cases=4;
    static inline bool failed=false;
    static void begin(unsigned mode){method=mode;stats={};failed=false;}
    static void observe(void* store,const unsigned* input,const unsigned* output,const void*,size_t)noexcept try{
        auto& s=*static_cast<SeqStore_t*>(store);
        auto seq=s.sequencesStart;
        const auto n=unsigned(s.sequences-seq);
        if(!n)return;
        ++stats.blocks;stats.commands+=n;
        Reps init={input[0],input[1],input[2]},r=init;
        unsigned freq[32]{};
        path.clear();
        for(unsigned i=0;i<n;++i){
            unsigned c=seq[i].offBase;
            bool zero=ZSTD_getSequenceLength(&s,seq+i).litLength==0;
            unsigned d=resolve(r,c,zero);
            check(c && d && d<=(1u<<22));
            if(c>3){
                ++stats.explicitCount;
                stats.eligible+=d==resolve(r,1,zero) || d==resolve(r,2,zero) || d==resolve(r,3,zero);
            }
            r=advance(r,c,zero);
            path.push_back({d,c,zero,r});
            ++freq[bits(c)];stats.originalBits+=bits(c);
        }
        check(std::equal(r.begin(),r.end(),output));
        for(unsigned j=0;j<32;++j)
            price[j]=method==1?j:unsigned(std::lround(64*(j+std::log2((n+16.0)/(freq[j]+0.5)))));
        if(method==1 || method==2)optimize(seq,0,n,init);
        if(method==3){
            // Sliding local edits. Rejoin the original path after at most
            // three commands, so the next attempt has a known start state.
            for(unsigned i=0;i<n;){
                Reps before=i?path[i-1].after:init;
                auto& x=path[i];
                if(x.code>3 && (x.distance==resolve(before,1,x.zero) ||
                    x.distance==resolve(before,2,x.zero) || x.distance==resolve(before,3,x.zero))){
                    auto end=std::min(n,i+3);
                    optimize(seq,i,end,before);
                    if(seq[i].offBase!=x.code){i=end;continue;}
                    // Even a change later in the window consumes that window.
                    bool edit=false;
                    for(auto j=i+1;j<end;++j)edit|=seq[j].offBase!=path[j].code;
                    if(edit){i=end;continue;}
                }
                ++i;
            }
        }
        r=init;
        for(unsigned i=0;i<n;++i){
            auto& x=path[i];
            unsigned c=seq[i].offBase;
            check(resolve(r,c,x.zero)==x.distance);
            r=advance(r,c,x.zero);
            stats.changed+=c!=x.code;
            stats.converted+=c<=3 && x.code>3;
            stats.forced+=c>3 && x.code<=3;
            stats.newBits+=bits(c);
        }
        check(std::equal(r.begin(),r.end(),output));
    }catch(...){failed=true;}
    static void header(){
        puts("set,frame,route,raw,mode,packed,blocks,commands,explicit,eligible,changed,converted,forced,peak,old_bits,new_bits");
    }
    static void report(const char* name,unsigned id,unsigned route,size_t n,size_t bytes){
        const auto& s=stats;
        printf("%s,%u,%u,%zu,%u,%zu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",name,id,route,n,method,bytes,
            s.blocks,s.commands,s.explicitCount,s.eligible,s.changed,s.converted,s.forced,s.peak,s.originalBits,s.newBits);
    }
};
int wmain(int argc,wchar_t** argv){return explore<Trial>(argc,argv);}
