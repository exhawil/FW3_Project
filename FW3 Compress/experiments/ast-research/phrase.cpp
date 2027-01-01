// Rebuild the literal sections of 1709 without touching its commands.
#include "budget-parse.hpp"
#include "phrase-scan.hpp"
#include <chrono>
using namespace wire;
using U=unsigned;
using Clock=std::chrono::steady_clock;
static double us(Clock::duration t){return std::chrono::duration<double,std::micro>(t).count();}
static residual::Model model;
static phrase::Follow follow;
static phrase::Book book;
static phrase::Fast fast;
static wide::Encoder enc;
static wide::Decoder dec;
static Byte expanded[wide::limit*3+4],coded[wide::limit+3],dictionary[200];
struct Part{std::vector<Byte> raw;Input stored;};
template<class F>static void sample(const std::vector<Part>& parts,F f){
    for(auto& part:parts){
        auto p=part.raw.data();
        U n=U(part.raw.size()),wanted=std::clamp(n/16,512u,4096u);
        if(wanted>=n)f(p,n);
        else for(U j=0;j<8;++j)f(p+((2*j+1)*n-wanted)/16,wanted/8);
    }
}
static void test(Input data,size_t n,char set,U i){
    auto bytes=data.size();
    auto tag=take(data,10+(data[0]==243?(n+131071)/131072:0)).back();
    if(tag!=236){check(tag==237);return;}
    auto original=data.last(128);
    dec.open(original.data());data=data.first(data.size()-128);
    size_t h=0,crc=0;
    auto state=beginBudget(data.data(),data.size(),&h,&crc);check(state && !crc);endBudget(state);take(data,h);
    size_t total=0,source=128;
    std::vector<Part> parts;
    for(bool last=false;!last;){
        auto code=peek(take(data,3),3);last=code&1;
        U kind=(code>>1)&3;check(kind<3);
        auto body=take(data,kind==1?1:code>>3);
        if(kind==2 && body.size()>=3 && (wide::load24(body.data())&WIDE_MARK)==WIDE_MARK){
            size_t len=0;
            auto z=dec.read<4>(expanded,len,body.data(),body.size());check(z<body.size());
            parts.push_back({{expanded,expanded+len},body.first(z)});
            source+=z;total+=len;
        }
    }
    check(data.empty() && !parts.empty());
    for(U j=0;j<4;++j){
        U mode=(i+j)%4;
        auto start=Clock::now();
        model.clear();
        sample(parts,[](auto p,U n){model.append(p,n);});
        model.finish<5>(book.index,book.prefix);
        check(!memcmp(book.prefix,original.data(),128));
        book.mask=0;
        if(mode){
            follow.clear();
            sample(parts,[](auto p,U n){follow.append<true>(p,n,book.index);});
            follow.finish(model,book,100);
            fast.set(book,true);
        }
        U dict=mode?book.save(dictionary):128;
        auto train=us(Clock::now()-start);
        auto before=Clock::now();
        if(mode)check(phrase::Book::open(dec,dictionary,dict));
        else dec.open(original.data());
        double encode=0,decode=us(Clock::now()-before);
        size_t wire=dict;
        for(auto& part:parts){
            auto p=part.raw.data();
            size_t len=part.raw.size();
            auto a=Clock::now();
            auto scan=[](auto... args){return fast.scanWords(args...);};
            auto z=mode==3?enc.write<3,false,3>(coded,sizeof coded,p,len,nullptr,scan):
                   mode==2?enc.write<3,false,5>(coded,sizeof coded,p,len,nullptr,scan):
                   mode?enc.write<3>(coded,sizeof coded,p,len,nullptr,scan):
                        enc.write<19>(coded,sizeof coded,p,len,book.index);
            auto b=Clock::now();size_t got=0;
            check(z<=len+3);
            auto used=mode?dec.read<4,5>(expanded,got,coded,z):dec.read<4>(expanded,got,coded,z);
            auto c=Clock::now();
            check(used==z && got==len && !memcmp(p,expanded,len));
            if(!mode)check(z==part.stored.size() && !memcmp(coded,part.stored.data(),z));
            encode+=us(b-a);decode+=us(c-b);wire+=z;
        }
        if(mode)fast.set(book,false);
        check(mode || wire==source);
        printf("%c,%u,%u,%zu,%zu,%zu,%zu,%zu,%u,%.3f,%.3f,%.3f\n",
            set,i,mode,parts.size(),total,bytes,source,wire,dict,train,encode,decode);
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==3 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter lib(argv[2]);Context ctx(lib);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(lib.lib,name));check(f);f(4);
    }
    Bytes packet(capacity),out(block);
    puts("set,frame,mode,parts,raw,packed,source,wire,dict,train,encode,decode");
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        if(name[1]>'2')return;
        auto size=ctx.pack(p,n,packet.data());ctx.restore(packet.data(),size,p,out.data(),n);
        test({(const Byte*)packet.data(),size},n,name[1],i);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
