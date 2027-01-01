// Private literal experiments on trusted, self-generated frames only.
// Keep the command stream intact. Charge the complete model and escapes.
#include "budget-parse.hpp"
#include <immintrin.h>
#undef XXH_NO_XXH3
#undef XXH_VERSION_RELEASE
#define XXH_INLINE_ALL
#include "../../build/_deps/engine_xxhash-src/xxhash.h"
using Output=std::span<Byte>;
constexpr size_t limit=block;
static void expect(bool ok){check(ok);}
#include "relocate.hpp"
#include "targets.hpp"
#include <chrono>
using Clock=std::chrono::steady_clock;
using Buf=std::vector<Byte>;
using namespace wire;
static void put(Buf& dst,size_t x){
    check(x<1<<24);
    for(unsigned j=0;j<3;++j)dst.push_back(Byte(x>>(8*j)));
}
static size_t get(Input& s){return peek(take(s,3),3);}
static void append(Buf& dst,Input v){dst.insert(dst.end(),v.begin(),v.end());}
static size_t outer(Input x,size_t n){
    check(x[0]==151 || x[0]==243);
    return 10+(x[0]==243?(n+131071)/131072:0);
}
static auto context(Input s,size_t& h){
    size_t crc=0;
    std::unique_ptr<void,decltype(&endBudget)> ptr(beginBudget(s.data(),s.size(),&h,&crc),endBudget);
    check(ptr!=nullptr && !crc);return ptr;
}
struct Part{size_t marker;Input body;Buf lit;};
struct Sample{
    Input prefix;
    std::vector<Part> parts;
    unsigned single[256]{};
    std::vector<unsigned> pair=std::vector<unsigned>(65536);
    size_t total=0;
    Sample(Input src,Input norm){
        auto data=src.subspan(outer(src,norm.size()));
        size_t h;auto ctx=context(data,h);take(data,h);
        prefix=src.first(src.size()-data.size());
        parse(src,norm.size(),[&](const Row& row,auto cmds){
            auto mark=get(data);auto body=take(data,row.kind==1?1:mark>>3);
            Buf v;
            if(row.kind==2){
                take(body,row.literalHead+row.tree+row.jumps+row.literalPayload);
                auto t=norm.subspan(row.from,row.raw);
                v.reserve(row.lit);
                for(auto c:cmds){append(v,take(t,c.literal));take(t,c.match);}
                append(v,t);check(v.size()==row.lit);
                for(auto a:v)++single[a];
                for(size_t j=1;j<v.size();++j)++pair[v[j-1]+256*v[j]];
                total+=v.size();
            }
            parts.push_back({mark,body,std::move(v)});
        });
        check(data.empty());
    }
};
struct Stats{size_t used=0,escapes=0,model=0,header=0;};
#ifdef DUO_FAST
#include "duo-fast.hpp"
#endif
static Buf encode(const Sample& f,size_t n,unsigned mode,Stats& counts){
    Buf dst;append(dst,f.prefix);auto offset=outer(dst,n)-1;
    check(dst[offset]==175);dst[offset]=213; // isolated lab layout
    unsigned k=mode?8u<<((mode-1)%5):0;
    std::array<unsigned,256> order{};
    std::iota(order.begin(),order.end(),0u);
    std::sort(order.begin(),order.end(),[&](unsigned a,unsigned b){return f.single[a]!=f.single[b]?f.single[a]<f.single[b]:a<b;});
    std::vector<Byte> token(65536),active(65536);
    bool escape[256]{};
    dst.push_back(Byte(k));
    if(k){
        std::vector<std::pair<double,unsigned>> rank;rank.reserve(65536);
        for(unsigned w=0;w<65536;++w)if(auto count=f.pair[w]){
            double score=count;
            if(mode>5){
                double ratio=double(count)*f.total/(double(f.single[w&255])*f.single[w>>8]);
                score*=std::log2(ratio)-1.442695;
            }
            rank.emplace_back(score,w);
        }
        check(rank.size()>=k);
        std::partial_sort(rank.begin(),rank.begin()+k,rank.end(),std::greater<>{});
        for(unsigned j=0;j<=k;++j)escape[order[j]]=true;
        dst.push_back(Byte(order[k]));
        for(unsigned j=0;j<k;++j){
            unsigned w=rank[j].second;
            active[w]=1;token[w]=Byte(order[j]);
            dst.push_back(token[w]);dst.push_back(Byte(w));dst.push_back(Byte(w>>8));
        }
    }
    counts.model=dst.size()-f.prefix.size();
    Buf tokens,side,tmp(140000);
#ifdef DUO_FAST
    Tokenizer book(k,order,active,token);
#endif
    for(auto& part:f.parts){
        auto marker=part.marker;
        size_t at=dst.size();put(dst,marker);
        if(((marker>>1)&3)<2){append(dst,part.body);continue;}
        tokens.clear();side.clear();
        auto& v=part.lit;
#ifdef DUO_FAST
        book.run(v,tokens,side);
        counts.used+=v.size()-tokens.size();counts.escapes+=side.size();
#else
        for(size_t i=0;i<v.size();){
            Byte x=v[i++];
            if(i<v.size() && active[x+256*v[i]]){
                tokens.push_back(token[x+256*v[i++]]);++counts.used;
            }else if(escape[x]){
                tokens.push_back(Byte(order[k]));side.push_back(x);++counts.escapes;
            }else tokens.push_back(x);
        }
#endif
        for(auto s:{&tokens,&side}){
            size_t m=budgetCode(tmp.data(),tmp.size(),s->data(),s->size());
            check(m<=s->size());put(dst,s->size());put(dst,m);counts.header+=6;
            append(dst,Input(tmp).first(m));
        }
        append(dst,part.body);
        size_t code=((dst.size()-at-3)<<3)|(marker&7);check(code<1<<24);
        for(unsigned j=0;j<3;++j)dst[at+j]=Byte(code>>(8*j));
    }
    return dst;
}
static void decode(Input src,Output out){
    auto head=take(src,outer(src,out.size()));check(head.back()==213);
    size_t h;auto ctx=context(src,h);take(src,h);
    unsigned k=take(src,1)[0];check(k<=128);
    unsigned atom[256];std::iota(atom,atom+256,0u);
    if(k){
        atom[take(src,1)[0]]=0x20000;
        for(unsigned j=0;j<k;++j){
            unsigned x=take(src,1)[0];check(atom[x]==x);
            atom[x]=0x10000+unsigned(peek(take(src,2),2));
        }
    }
    Buf storage[2],lit;
    std::vector<BudgetCommand> cmds(131072/3+1);
    size_t pos=0;
    auto copy=[&](Input v){
        check(v.size()<=out.size()-pos);
        if(v.size())std::memcpy(out.data()+pos,v.data(),v.size());
        pos+=v.size();
    };
    bool last=false;
    while(!last){
        auto marker=get(src);last=marker&1;
        auto type=marker>>1&3,n=marker>>3;
        if(type==0){copy(take(src,n));continue;}
        if(type==1){check(n<=out.size()-pos);std::memset(out.data()+pos,take(src,1)[0],n);pos+=n;continue;}
        check(type==2);
        auto body=take(src,n);
        for(auto& b:storage){
            auto len=get(body),packed=get(body);check(packed<=len && len<=131072);
            auto s=take(body,packed);b.resize(len);
            check(budgetOpen(b.data(),len,s.data(),packed)==len);
        }
        lit.clear();
#ifdef DUO_FAST
        expand(atom,storage[0],storage[1],lit);
#else
        size_t j=0;
        for(auto b:storage[0]){
            auto v=atom[b];
            if(v==0x20000){check(j<storage[1].size());lit.push_back(storage[1][j++]);}
            else{lit.push_back(Byte(v));if(v>255)lit.push_back(Byte(v>>8));}
        }
        check(j==storage[1].size() && lit.size()<=131072);
#endif
        BudgetBlock info{};
        check(readBudget(ctx.get(),body.data(),body.size(),&info,cmds.data(),cmds.size())==0);
        Input stream=lit;
        for(unsigned i=0;i<info.count;++i){
            auto c=cmds[i];copy(take(stream,c.literal));
            check(c.distance && c.distance<=pos && c.match<=out.size()-pos);
            for(unsigned t=0;t<c.match;++t){out[pos]=out[pos-c.distance];++pos;}
        }
        copy(stream);
    }
    check(pos==out.size() && src.empty());
    if(head[0]==243)targets::apply<true>(466,head.subspan(9,head.size()-10),out);
    auto hash=XXH3_64bits(out.data(),out.size());
    for(int j=0;j<8;++j)check(Byte(hash>>(8*j))==head[1+j]);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==3 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]);Context base(a);
    Bytes packed(capacity),out(block);Buf raw(block);
    puts("frame,tag,raw,packed,mode,bytes,literals,pairs,escapes,model,header,prep_us,enc_us,dec_us");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        if(name[1]!='2')return;
        size_t len=base.pack(p,n,packed.data());
        base.restore(packed.data(),len,p,out.data(),n);
        Input x{reinterpret_cast<Byte*>(packed.data()),len};
        auto z=x.subspan(outer(x,n));
        check(budgetRaw(raw.data(),n,z.data(),z.size())==n);
        auto start=Clock::now();Sample f(x,Input(raw).first(n));auto ready=Clock::now();
        for(unsigned j=0;j<11;++j){
            unsigned mode=(j+frame)%11;
#ifdef DUO_FAST
            if(mode!=0 && mode!=4 && mode!=9 && mode!=10)continue;
#endif
            Stats stats;
            auto t0=Clock::now();auto enc=encode(f,n,mode,stats);auto t1=Clock::now();
            std::fill_n(out.data(),n,char(0xcd));
            auto t2=Clock::now();decode(enc,Output(reinterpret_cast<Byte*>(out.data()),n));auto t3=Clock::now();
            check(!std::memcmp(p,out.data(),n));
            auto us=[](auto d){return std::chrono::duration<double,std::micro>(d).count();};
            printf("%u,%u,%zu,%zu,%u,%zu,%zu,%zu,%zu,%zu,%zu,%.2f,%.2f,%.2f\n",frame,unsigned(x[0]),n,len,mode,
                   enc.size(),f.total,stats.used,stats.escapes,stats.model,stats.header,us(ready-start),us(t1-t0),us(t3-t2));
        }
        std::fflush(stdout);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
