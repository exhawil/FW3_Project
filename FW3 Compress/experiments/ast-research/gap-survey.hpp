#pragma once
#include <vector>
#include <cstdio>
#include <stdexcept>
#include <source_location>
extern unsigned orbitMode;
namespace gaplab {
static void verify(bool ok,std::source_location loc=std::source_location::current()){
    if(!ok){std::fprintf(stderr,"trace failure %u\n",loc.line());throw std::runtime_error("trace");}
}
struct Span {U32 at,len,d;};
struct Block {
    U32 start,lo;
    std::vector<BYTE> bytes;
    std::vector<Span> hits;
};
struct Probe {U32 x=0,y=0,gap=0,visited=0;};
static std::vector<Block> saved;
static size_t cursor,readBlock;
static U32 consumed;
static const char* label;
static thread_local std::vector<Probe> probes;
static void mark(U32 i,U32 x,U32 y,U32 gap){
    verify(i<probes.size() && !probes[i].visited);
    probes[i]={x,y,gap,1};
}
extern "C" void gapSet(const char* s,bool done){
    label=s;
    if(!done){cursor=readBlock=consumed=0;if(!orbitMode)saved.clear();}
    else if(orbitMode)verify(readBlock==saved.size() && consumed==0);
}
struct Trace {
    SeqStore_t* seq;
    SeqDef* first;
    U32 rep[3];
    const BYTE *base,*src;
    U32 n,lo,origin,prefix,limit;
    bool active;
    Trace(ZSTD_MatchState_t* m,SeqStore_t* out,U32* r,const void* p,size_t bytes)
        :seq(out),first(out->sequences),rep{r[0],r[1],r[2]},base(m->window.base),
         src(static_cast<const BYTE*>(p)),n(U32(bytes)),lo(ZSTD_getLowestPrefixIndex(m,U32(src-base)+n,m->cParams.windowLog)),
         origin(U32(src-base)),prefix(m->window.dictLimit),limit(1u<<m->cParams.windowLog),
         active(n>=16 && lo<=origin && m->cParams.hashLog==17 &&
             m->cParams.minMatch==5 && m->cParams.chainLog==13){
        if(active && orbitMode)probes.assign(n,Probe{});
    }
    void finish(size_t tail){
        if(!active)return;
        std::vector<Span> hits;
        U32 pos=0,total=0;
        for(auto it=first;it!=seq->sequences;++it){
            auto l=ZSTD_getSequenceLength(seq,it);
            pos+=l.litLength;ZSTD_updateRep(rep,it->offBase,!l.litLength);
            if(!(rep[0] && rep[0]<=origin+pos-prefix && rep[0]<=limit && pos+l.matchLength<=n))
                std::fprintf(stderr,"bad match mode=%u block=%zu n=%u origin=%u low=%u pos=%u len=%u ll=%u off=%u base=%u sequence=%zu\n",
                    orbitMode,saved.size(),n,origin,lo,pos,l.matchLength,l.litLength,rep[0],it->offBase,size_t(it-first));
            verify(rep[0] && rep[0]<=origin+pos-prefix && rep[0]<=limit && pos+l.matchLength<=n);
            verify(!std::memcmp(src+pos,src+pos-rep[0],l.matchLength));
            hits.push_back({pos,l.matchLength,rep[0]});
            total+=l.matchLength;pos+=l.matchLength;
        }
        verify(pos+tail==n);
        if(!orbitMode){
            saved.push_back({origin,lo,{src,src+n},std::move(hits)});
            return;
        }
        // Changed entropy decisions can split subsequent parser calls.
        // Join by byte offset, compare every byte and count each reference
        // match start only once even when it straddles a new boundary.
        std::vector<Span> prior;
        U32 starts=0;
        for(U32 i=0;i<n;){
            verify(readBlock<saved.size());
            const auto& old=saved[readBlock];
            U32 take=std::min(n-i,U32(old.bytes.size())-consumed);
            if(!take || std::memcmp(old.bytes.data()+consumed,src+i,take)){
                std::fprintf(stderr,"mismatch %zu %u %zu %u %zu %u %u %u\n",readBlock,consumed,cursor,i,old.bytes.size(),n,old.start,origin);
                verify(false);
            }
            for(auto h:old.hits){
                U32 first=std::max(h.at,consumed),last=std::min(h.at+h.len,consumed+take);
                if(first>=last)continue;
                starts+=first==h.at;
                U32 pos=i+first-consumed;
                verify(origin+pos>=h.d);
                prior.push_back({pos,last-first,h.d});
            }
            i+=take;consumed+=take;
            if(consumed==old.bytes.size()){++readBlock;consumed=0;}
        }
        std::vector<BYTE> covered(n,0);
        for(auto h:hits)std::fill_n(covered.begin()+h.at,h.len,BYTE(1));
        U32 before=0,lost=0,groups[9]{},wideGap=0,longGap=0,near=0,probed=0,edge=0;
        for(auto pr:probes)probed+=pr.visited;
        for(auto h:prior){
            before+=h.len;
            U32 missing=0;
            const U32 end=h.at+h.len;
            for(U32 i=h.at;i<end;++i)missing+=!covered[i];
            if(!missing)continue;
            lost+=missing;
            if(origin+h.at-h.d<lo)edge+=missing;
            bool queried=false,exact=false,newer=false,ext=false,over=false;
            for(U32 i=h.at;i+4<=end;++i){
                auto t=probes[i];
                over|=covered[i]!=0;
                if(!t.visited)continue;
                queried=true;
                U32 want=origin+i-h.d;
                exact|=(want==t.x && i+8<=end)||(want==t.y);
                newer|=(t.x>want && i+8<=end)||(t.y>want);
                ext|=want<origin;
            }
            // A partial loss can be due to an overlapping match with a
            // different alignment. Do not claim to know the cause there.
            unsigned k=missing<h.len?0:h.at+9>n?1:!queried?2:exact?3:
                       ext?(newer?4:5):(newer?6:7);
            if(h.len==4 && k>=4)k=8;
            groups[k]+=missing;
            if(h.d>8192)wideGap+=missing;
            if(h.d>131072)longGap+=missing;
            if(h.d<=64)near+=missing;
        }
        std::fprintf(stderr,"%s,%zu,%u,%u,%u,%zu,%zu,%u,%u,%u,%u,%u",label,cursor,origin,lo,n,size_t(starts),hits.size(),before,total,lost,total+lost-before,probed);
        for(auto x:groups)std::fprintf(stderr,",%u",x);
        std::fprintf(stderr,",%u,%u,%u,%u\n",wideGap,longGap,near,edge);
        ++cursor;
    }
};
}
