// Replay the exact sections committed by 1489. Train once per frame,
// re-encode the control byte for byte, and keep every other byte fixed.
#include "budget-parse.hpp"
#include "residual-ans.hpp"
#include "yield-model.hpp"
#include <chrono>
using namespace wire;
using Clock=std::chrono::steady_clock;
using Fn=void(*)(unsigned);
static residual::Model model;
static wide::Encoder enc;
static wide::Decoder dec;
static ans::Encoder ae;
static ans::Decoder reader;
static Byte lookup[65536],pairs[128],plain[262145],coded[131075];
struct Part{std::vector<Byte> bytes;Input wire;};
struct Score{size_t bytes=0,stored=0;double encode=0,decode=0;};
template<unsigned log,unsigned lanes,bool fast=false>
static void run(Score& s,const Part& b){
    auto v=b.bytes.data();unsigned n=unsigned(b.bytes.size());
    size_t z,read,got=0;
    auto start=Clock::now();
    if constexpr(!log)z=enc.write<19,lanes==2>(coded,sizeof coded,v,n,lookup);
    else z=ae.write<log,lanes,false,fast>(coded,sizeof coded,v,n,lookup);
    auto mid=Clock::now();
    check(z<=n+3);
    if constexpr(log)read=reader.read<log,lanes,fast>(plain,got,coded,z,pairs);
    else if constexpr(lanes==2)read=dec.read<4,2,4>(plain,got,coded,z);
    else if constexpr(lanes==1)read=dec.read<5,2>(plain,got,coded,z);
    else read=dec.read<4>(plain,got,coded,z);
    auto end=Clock::now();
    check(read==z && got==n && !memcmp(plain,v,n));
    if constexpr(!log && lanes<2)check(z==b.wire.size() && !memcmp(b.wire.data(),coded,z));
    s.bytes+=z;s.stored+=bool(wide::load24(coded)&WIDE_RAW);
    s.encode+=std::chrono::duration<double,std::micro>(mid-start).count();
    s.decode+=std::chrono::duration<double,std::micro>(end-mid).count();
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==3 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]);Context old(a);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(a.lib,name));check(f!=nullptr);f(4);
    }
    Bytes packet(capacity),out(block);
    puts("set,frame,trial,mode,parts,total,base,packed,sections,stored,encode,decode");
    visitFrames(argv[1],[&](const char* name,unsigned i,char* p,size_t n){
        if(name[1]>'2')return;
        auto bytes=old.pack(p,n,packet.data());old.restore(packet.data(),bytes,p,out.data(),n);
        Input data{(const Byte*)packet.data(),bytes};
        auto head=10+(data[0]==243?(n+131071)/131072:0);
        std::vector<Part> parts;
        size_t total=0,unchanged=bytes;
        if(data[head-1]==218){
            auto orig=data.last(128);dec.open(orig.data());
            data=data.subspan(head,bytes-head-128);
            size_t h=0,crc=0;
            auto dc=beginBudget(data.data(),data.size(),&h,&crc);check(dc && !crc);endBudget(dc);take(data,h);
            model.clear();
            for(bool last=false;!last;){
                auto code=peek(take(data,3),3);last=code&1;
                unsigned k=(code>>1)&3;check(k<3);
                auto body=take(data,k==1?1:code>>3);
                if(k!=2 || body.size()<3 || (wide::load24(body.data())&WIDE_MARK)!=WIDE_MARK)continue;
                size_t len=0;
                auto wire=dec.read<4>(plain,len,body.data(),body.size());
                check(wire<body.size() && len>=2048);
                parts.push_back({{plain,plain+len},body.first(wire)});total+=len;unchanged-=wire;
                unsigned wanted=std::clamp(unsigned(len/16),512u,4096u);
                for(unsigned j=0;j<8;++j)model.append(plain+((2*j+1)*len-wanted)/16,wanted/8);
            }
            check(data.empty() && model.total);
            model.finish<5>(lookup,pairs);check(!memcmp(orig.data(),pairs,128));
        }else check(data[head-1]==175 || data[head-1]==139);
        constexpr auto funcs=std::array{
            run<0,0>,run<0,1>,run<0,2>,run<10,4>,run<11,4>,run<12,4>,run<13,4>,run<11,8>
#ifdef ANS_FAST
            ,run<10,4,true>,run<11,4,true>,run<12,4,true>,run<13,4,true>,run<11,8,true>
#endif
        };
        for(int trial=-1;trial<2;++trial){
            Score sums[funcs.size()]{};
            size_t r=i+3*(trial+1);
            for(auto& b:parts){
                for(unsigned j=0;j<funcs.size();++j){
                    size_t m=(r+j)%funcs.size();funcs[m](sums[m],b);
                }
                ++r;
            }
            for(unsigned m=0;m<funcs.size();++m){
                auto s=sums[m];
                printf("%c,%u,%d,%u,%zu,%zu,%zu,%zu,%zu,%zu,%.3f,%.3f\n",name[1],i,trial,m,parts.size(),total,
                       size_t(bytes),unchanged+s.bytes,s.bytes,s.stored,s.encode,s.decode);
            }
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
