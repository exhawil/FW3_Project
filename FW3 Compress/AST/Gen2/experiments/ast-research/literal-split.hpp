#pragma once
// Separate research syntax. One mode byte for every private literal
// section. Keep the already transmitted dictionary and canonical tree.
namespace split {
using Vec=std::vector<Byte>;
struct Symbol{uint16_t code;Byte width,size;};
struct Span{U start,stop;};
struct Plan{
    std::vector<Symbol> list;
    U head=0;
    void parse(Input p){
        using namespace wide;
        if(load24(p.data())&WIDE_RAW)return;
        U count=load24(p.data()+3),selector=count>>22;count&=0x3fffff;
        head=header;
        B lengths[alpha/2];
        const B* tree=p.data()+6;
        if(selector){
            auto len=widths::unpack(lengths,tree,p.size()-6,selector);
            check(len>0);head=14+len;tree=lengths;
        }
        check(head<=p.size() && dec.build<5>(tree));
        Lane lane[4];U off=head;
        for(U a=0;a<4;++a){
            auto z=p.data()+head-8+2*a;U size=z[0]+256*z[1];
            check(size && off+size<=p.size() && p[off+size-1]);
            lane[a]={p.data()+off,U(8*(size-1)+std::bit_width(U(p[off+size-1]))-1)};
            off+=size;
        }
        check(off==p.size());list.reserve(count);
        for(U j=0;j<count;++j){
            auto& l=lane[j&3];W word=l.load();U x=dec.table[word>>(64-width)],b=x>>28;
            check(b && b<=l.bits);l.bits-=b;
            list.push_back({uint16_t(word>>(64-b)),Byte(b),Byte((x>>24)&3)});
        }
        for(auto l:lane)check(!l.bits);
    }
    // Two-state minimum cost path. Score a 64-token group either
    // with its real code lengths or as original bytes. Charge 6 bytes
    // on entry into a raw span. Last partial group remains coded.
    std::vector<Span> choose(U bonus)const{
        U groups=U(list.size()/64);
        std::vector<Byte> path(groups);
        int code=0,raw=100000000;
        for(U i=0;i<groups;++i){
            int bits=0,n=0;
            for(U j=i*64;j<(i+1)*64;++j){bits+=list[j].width;n+=list[j].size;}
            int nextC=std::min(code,raw)+bits*4;
            int nextR=std::min(code+6*8*4,raw)+n*(32-int(bonus));
            path[i]=(raw<code)|((raw<=code+6*8*4)<<1);
            code=nextC;raw=nextR;
        }
        unsigned state=raw<code;
        std::vector<Span> runs;
        while(groups){
            U i=--groups;
            if(state){
                if(!runs.empty() && runs.back().start==(i+1)*64)runs.back().start=i*64;
                else runs.push_back({i*64,(i+1)*64});
            }
            state=(path[i]>>state)&1;
        }
        std::reverse(runs.begin(),runs.end());return runs;
    }
};
struct Packet{
    Vec data;
    U bypass=0,spans=0;
};
static void append(Vec& v,U n){auto off=v.size();v.resize(off+3);wide::store24(v.data()+off,n);}
static Packet build(const Part& p,const Plan& plan,U mode){
    auto src=p.stored;U bytes=U(p.raw.size());
    Packet old{{0}};old.data.insert(old.data.end(),src.begin(),src.end());
    if(plan.list.empty())return old;
    Packet best;
    if(mode>=2 && (bytes+3-src.size())*32<=bytes){
        best.data.push_back(1);append(best.data,bytes);
        best.data.insert(best.data.end(),p.raw.begin(),p.raw.end());
        best.bypass=bytes;
    }
    if(mode==2)return best.bypass?best:old;
    auto runs=plan.choose(mode==3);
    if(runs.empty())return best.bypass?best:old;
    Packet out;auto& w=out.data;w.push_back(2);
    append(w,bytes);append(w,U(runs.size()));
    std::vector<Symbol> kept;kept.reserve(plan.list.size());
    U pos=0,j=0;
    for(auto r:runs){
        for(;j<r.start;++j){pos+=plan.list[j].size;kept.push_back(plan.list[j]);}
        U at=pos;
        for(;j<r.stop;++j)pos+=plan.list[j].size;
        append(w,at);append(w,pos-at);
        w.insert(w.end(),p.raw.begin()+at,p.raw.begin()+pos);
        out.bypass+=pos-at;++out.spans;
    }
    kept.insert(kept.end(),plan.list.begin()+j,plan.list.end());
    if(kept.empty())return best.bypass?best:old;
    size_t head=w.size();
    w.insert(w.end(),src.begin(),src.begin()+plan.head);
    wide::writeSize(w.data()+head,bytes-out.bypass,false);
    wide::store24(w.data()+head+3,(wide::load24(src.data()+3)&0xc00000)|U(kept.size()));
    for(U a=0;a<4;++a){
        auto start=w.size();U bits=0,avail=0;
        for(int k=int((kept.size()+3-a)/4)-1;k>=0;--k){
            auto s=kept[4*k+a];bits|=U(s.code)<<avail;avail+=s.width;
            while(avail>=8){w.push_back(Byte(bits));bits>>=8;avail-=8;}
        }
        w.push_back(Byte(bits|(1u<<avail)));
        size_t z=w.size()-start;check(z<65536);
        w[head+plan.head-8+2*a]=Byte(z);w[head+plan.head-7+2*a]=Byte(z>>8);
    }
    auto price=[&](const Packet& x){return 32*x.data.size()-(mode==3?x.bypass:0);};
    if(best.bypass)return price(out)<price(best)?out:best;
    return price(out)<price(old)?out:old;
}
static Byte residue[wide::phraseSpace];
#ifdef LITERAL_MARK
static bool mixed(Input p){
    return p.size()>=6 && !(wide::load24(p.data())&WIDE_RAW) &&
           (wide::load24(p.data()+3)&(1u<<21));
}
#endif
static size_t restore(Input p,Byte* target=expanded){
#ifdef LITERAL_MARK
    check(p.size()>=3);U m=mixed(p)?2:0;
#else
    check(!p.empty());auto m=take(p,1)[0];
#endif
    auto read=[&](Byte* out){
        size_t n=0;auto used=dec.read<4,5>(out,n,p.data(),p.size());
        check(used==p.size());return n;
    };
    if(!m)return read(target);
    auto next=[&](){return wide::load24(take(p,3).data());};
#ifdef LITERAL_MARK
    U h=next();check((h&WIDE_MARK)==WIDE_MARK);
    U n=(h&WIDE_LEN)>>4,runs=next()^(1u<<21),cursor=0,o=0;
    check(n<=wide::limit && runs && runs<=n/64);
#else
    U n=next();check(n<=wide::limit);
    if(m==1){check(n==p.size());memcpy(target,p.data(),n);return n;}
    check(m==2);U runs=next(),cursor=0,o=0;
#endif
    auto spans=p;
    for(U i=0;i<runs;++i){
        U pos=next(),len=next();
        check((!i || pos>cursor) && pos<=n && len>=64 && len<=n-pos);take(p,len);cursor=pos+len;
    }
    check(p.size()>=6 && !(wide::load24(p.data())&WIDE_RAW));
    auto available=read(residue);
    U consumed=0;
    for(U i=0;i<runs;++i){
        U pos=wide::load24(take(spans,3).data()),len=wide::load24(take(spans,3).data());
        U count=pos-o;check(count<=available-consumed);
        memcpy(target+o,residue+consumed,count);consumed+=count;
        memcpy(target+pos,take(spans,len).data(),len);
        o=pos+len;
    }
    check(available-consumed==n-o);
    memcpy(target+o,residue+consumed,n-o);
    return n;
}
}
