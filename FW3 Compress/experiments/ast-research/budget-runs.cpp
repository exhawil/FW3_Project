// Standalone research transcoder. Only consume self-generated frames.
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
using Buffer=std::vector<Byte>;
using namespace wire;
static unsigned lane(unsigned mode,size_t n,size_t distance,size_t match){
    switch(mode){
    case 0:return 0;
    case 1:return n<=1;
    case 2:return n<=4;
    case 3:return n<=16;
    case 4:return n<=64;
    case 5:return match>=8;
    case 6:return distance<=4096;
    default:throw std::runtime_error("lane");
    }
}
// Return the number of bytes in lane one and the side of the run it owns.
struct Slice{size_t size;bool suffix;};
static Slice slice(unsigned mode,const BudgetCommand& c){
    size_t n=c.literal;
    if(mode<=6)return {lane(mode,n,c.distance,c.match)?n:0,false};
    if(mode<=10)return {std::min<size_t>(n,mode<=8?1:4),!(mode&1)};
    if(mode<=12)return {n<=4?n:1,mode==12};
    if(mode<=14)return {n<=(mode==13?2:8)?n:0,false};
    throw std::runtime_error("unknown mode");
}
static void put(Buffer& dst,size_t x){
    check(x<(1<<24));
    for(unsigned j=0;j<3;++j)dst.push_back(Byte(x>>(8*j)));
}
static void append(Buffer& dst,Input src){dst.insert(dst.end(),src.begin(),src.end());}
static size_t get(Input& s){return peek(take(s,3),3);}
static size_t outer(Input x,size_t n){
    check(x[0]==151 || x[0]==243);
    return 10+(x[0]==243?(n+131071)/131072:0);
}
static auto context(Input s,size_t& h){
    size_t crc=0;
    std::unique_ptr<void,decltype(&endBudget)> ptr(beginBudget(s.data(),s.size(),&h,&crc),endBudget);
    check(ptr!=nullptr && !crc);
    return ptr;
}
static Buffer encode(Input src,Input normalized,unsigned mode){
    Input data=src;Buffer dst;
    append(dst,take(data,outer(data,normalized.size())));
    check(dst.back()==175);dst.back()=Byte(180+mode);
    size_t h=0;auto ctx=context(data,h);
    append(dst,take(data,h));
    Buffer a[2],tmp(140000);
    parse(src,normalized.size(),[&](const Row& r,auto cmds){
        auto marker=get(data);
        auto body=take(data,r.kind==1?1:marker>>3);
        if(r.kind<2){put(dst,marker);append(dst,body);return;}
        auto bytes=r.literalHead+r.tree+r.jumps+r.literalPayload;
        take(body,bytes);
        a[0].clear();a[1].clear();
        auto v=normalized.subspan(r.from,r.raw);
        for(auto& c:cmds){
            auto [k,end]=slice(mode,c);
            if(!end)append(a[1],take(v,k));
            append(a[0],take(v,c.literal-k));
            if(end)append(a[1],take(v,k));
            take(v,c.match);
        }
        append(a[0],v);
        check(a[0].size()+a[1].size()==r.lit);
        size_t start=dst.size();put(dst,0);
        for(auto& b:a){
            auto m=budgetCode(tmp.data(),tmp.size(),b.data(),b.size());
            check(m<=b.size());put(dst,b.size());put(dst,m);append(dst,Input(tmp).first(m));
        }
        append(dst,body);
        auto size=dst.size()-start-3;
        check(size<(1<<21));
        auto code=(size<<3)|(marker&7);
        for(int j=0;j<3;++j)dst[start+j]=Byte(code>>(j*8));
    });
    check(data.empty());
    return dst;
}
static void decode(Input src,Output output){
    auto head=take(src,outer(src,output.size()));
    unsigned mode=head.back()-180;check(mode<=14);
    size_t h=0;auto reader=context(src,h);take(src,h);
    Buffer lit[2];std::vector<BudgetCommand> cmds(131072/3+1);
    size_t pos=0;
    auto copy=[&](Input v){
        check(v.size()<=output.size()-pos);
        if(!v.empty())std::memcpy(output.data()+pos,v.data(),v.size());
        pos+=v.size();
    };
    bool last=false;
    while(!last){
        auto marker=get(src);last=marker&1;
        auto type=marker>>1&3,n=marker>>3;
        if(type==0){copy(take(src,n));continue;}
        if(type==1){check(n<=output.size()-pos);std::memset(output.data()+pos,take(src,1)[0],n);pos+=n;continue;}
        check(type==2);
        Input body=take(src,n),streams[2];
        for(int j=0;j<2;++j){
            size_t len=get(body),packed=get(body);check(packed<=len && len<=131072);
            auto s=take(body,packed);lit[j].resize(len);
            check(budgetOpen(lit[j].data(),len,s.data(),packed)==len);
            streams[j]=lit[j];
        }
        BudgetBlock info{};
        check(readBudget(reader.get(),body.data(),body.size(),&info,cmds.data(),cmds.size())==0);
        for(unsigned i=0;i<info.count;++i){
            auto& c=cmds[i];
            auto [k,end]=slice(mode,c);
            if(!end)copy(take(streams[1],k));
            copy(take(streams[0],c.literal-k));
            if(end)copy(take(streams[1],k));
            check(c.distance && c.distance<=pos && c.match<=output.size()-pos);
            for(size_t j=0;j<c.match;++j){output[pos]=output[pos-c.distance];++pos;}
        }
        check(streams[1].empty());copy(streams[0]);
    }
    check(pos==output.size() && src.empty());
    if(head[0]==243)targets::apply<true>(466,head.subspan(9,head.size()-10),output);
    auto hash=XXH3_64bits(output.data(),output.size());
    for(int j=0;j<8;++j)check(Byte(hash>>(8*j))==head[1+j]);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==3 || argc==4);Adapter a(argv[2]);Context base(a);
    bool extended=argc==4 && std::wstring_view(argv[3])==L"--edges";
    Bytes packed(capacity),out(block);Buffer raw(block);
    puts("set,frame,tag,raw,packed,mode,bytes");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        if(name[1]!='2')return;
        size_t len=base.pack(p,n,packed.data());
        base.restore(packed.data(),len,p,out.data(),n);
        Input x{reinterpret_cast<Byte*>(packed.data()),len};
        auto z=x.subspan(outer(x,n));
        check(budgetRaw(raw.data(),n,z.data(),z.size())==n);
        for(unsigned mode=0;mode<=(extended?14:6);++mode){
            if(extended && mode<7 && mode!=2)continue;
            auto enc=encode(x,Input(raw).first(n),mode);
            std::fill_n(out.data(),n,char(0xcd));
            decode(enc,Output(reinterpret_cast<Byte*>(out.data()),n));
            check(!std::memcmp(p,out.data(),n));
            printf("%s,%u,%u,%zu,%zu,%u,%zu\n",name,frame,unsigned(x[0]),n,len,mode,enc.size());
        }
        std::fflush(stdout);
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
