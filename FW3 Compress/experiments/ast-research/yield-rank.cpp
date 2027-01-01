// Extract accepted 217 blocks and compare real encodings of the same
// literals and the same 128-byte dictionary budget for all models.
#include "budget-parse.hpp"
#include "duo-wide.hpp"
#include "yield-model.hpp"
#include <chrono>
using namespace wire;
using Clock=std::chrono::steady_clock;
using Fn=void(*)(unsigned);
static residual::Model model;
static wide::Encoder enc;
static wide::Decoder dec;
static Byte lookup[65536],pairs[128],plain[262145],coded[131075];
struct Part{std::vector<Byte> bytes;Input wire;};
int wmain(int argc,wchar_t** argv)try{
    check(argc==3 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]);Context old(a);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(a.lib,name));check(f!=nullptr);f(4);
    }
    Bytes packet(capacity),out(block);
    puts("set,frame,mode,parts,total,bytes,source,train,encode");
    visitFrames(argv[1],[&](const char* name,unsigned i,char* p,size_t n){
        if(name[1]>'2')return;
        auto bytes=old.pack(p,n,packet.data());old.restore(packet.data(),bytes,p,out.data(),n);
        Input data{(const Byte*)packet.data(),bytes};
        auto head=10+(data[0]==243?(n+131071)/131072:0);
        check(data[head-1]==217);
        auto orig=data.last(128);dec.open(orig.data());
        data=data.subspan(head,bytes-head-128);
        size_t h=0,crc=0;
        auto dc=beginBudget(data.data(),data.size(),&h,&crc);check(dc && !crc);endBudget(dc);take(data,h);
        std::vector<Part> parts;
        size_t total=0;
        for(bool last=false;!last;){
            auto code=peek(take(data,3),3);last=code&1;
            unsigned k=(code>>1)&3;check(k<3);
            auto body=take(data,k==1?1:code>>3);
            if(k==2){
                size_t len=0;
                auto wire=dec.read<4>(plain,len,body.data(),body.size());
                check(wire<body.size());
                if(len>=2048){parts.push_back({{plain,plain+len},body.first(wire)});total+=len;}
            }
        }
        check(data.empty());
        if(parts.empty())return;
        auto micros=[](auto d){return std::chrono::duration<double,std::micro>(d).count();};
        for(unsigned j=0;j<18;++j){
            unsigned mode=(i+j)%18;
            auto t0=Clock::now();model.clear();
            if(mode<=8)model.sample((const Byte*)p,unsigned(n),128);
            else if(mode<=11)model.sample((const Byte*)p,unsigned(n),64>>(mode-9));
            else if(mode<15)for(auto& part:parts)model.append(part.bytes.data(),unsigned(part.bytes.size()));
            else{
                if(mode>15)model.sample((const Byte*)p,unsigned(n),mode==16?32:64);
                model.append(parts[0].bytes.data(),unsigned(parts[0].bytes.size()));
            }
            auto rule=mode<=8?mode:mode==13?1:mode==14?4:0;
            switch(rule){
#define R(K) case K:model.finish<K>(lookup,pairs);break
                R(0);R(1);R(2);R(3);R(4);R(5);R(6);R(7);R(8);
#undef R
            }
            auto t1=Clock::now();
            if(mode==0)check(!memcmp(orig.data(),pairs,128));
            dec.open(pairs);size_t wire=128;
            double time=0;
            for(auto& part:parts){
                auto start=Clock::now();
                size_t z=enc.write<19>(coded,sizeof coded,part.bytes.data(),part.bytes.size(),lookup);
                time+=micros(Clock::now()-start);check(z<=part.bytes.size()+3);
                if(!mode)check(z==part.wire.size() && !memcmp(part.wire.data(),coded,z));
                size_t got=0;
                check(dec.read<4>(plain,got,coded,z)==z && got==part.bytes.size() && !memcmp(plain,part.bytes.data(),got));
                wire+=z;
            }
            printf("%c,%u,%u,%zu,%zu,%zu,%u,%.3f,%.3f\n",name[1],i,mode,parts.size(),total,wire,model.total,micros(t1-t0),time);
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
