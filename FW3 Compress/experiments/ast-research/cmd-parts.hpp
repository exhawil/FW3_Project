#pragma once
// Read the untouched 1489 packet. Skip standard and private literals
// separately, retaining FSE state across all command-bearing blocks.
#include "budget-parse.hpp"
#include "duo-wide.hpp"
#include <chrono>
namespace streamlab {
using namespace wire;
using U=uint32_t;
using W=uint64_t;
using B=Byte;
using Cmd=BudgetCommand;
using Fn=void(*)(unsigned);
using Clock=std::chrono::steady_clock;
static wide::Decoder reader;
static B literals[wide::limit*2+1];
struct Part{Input src;std::vector<Cmd> cmd;U ll;};
static std::vector<Part> parts(Input data,size_t n){
    std::vector<Part> ret;
    auto type=take(data,10+(data[0]==243?(n+131071)/131072:0)).back();
    if(type==139)return ret;
    check(type==175 || type==218);
    if(type==218){
        reader.open(data.last(128).data());data=data.first(data.size()-128);
    }
    size_t h=0,crc=0;
    std::unique_ptr<void,decltype(&endBudget)> state(beginBudget(data.data(),data.size(),&h,&crc),endBudget);
    check(state && !crc);take(data,h);
    std::vector<Cmd> work(131072/3+1);
    size_t made=0;
    for(bool last=false;!last;){
        auto code=peek(take(data,3),3);last=code&1;
        U k=U((code>>1)&3);check(k<3);
        auto body=take(data,k==1?1:code>>3);
        if(k<2){made+=code>>3;continue;}
        size_t ll=0;
        if(type==218 && body.size()>=3 && (wide::load24(body.data())&WIDE_MARK)==WIDE_MARK){
            auto z=reader.read<4>(literals,ll,body.data(),body.size());take(body,z);
        }else{
            U tag=U(peek(body,1)),mode=tag&3,fmt=(tag>>2)&3;
            size_t head=mode<2?(fmt==1?2:fmt==3?3:1):(fmt<2?3:fmt+2);
            auto field=peek(take(body,head),head);
            ll=mode<2?field>>(head==1?3:4):(field>>4)&((W(1)<<(4*head-2))-1);
            take(body,mode==0?ll:mode==1?1:field>>(head*4+2));
        }
        BudgetBlock b{};
        check(!readBudget(state.get(),body.data(),body.size(),&b,work.data(),work.size()));
        size_t match=0,used=0;
        for(U j=0;j<b.count;++j){
            auto& c=work[j];used+=c.literal;
            check(c.match>=3 && c.distance>0 && c.distance<=made+used+match);
            match+=c.match;
        }
        check(used<=ll && ll+match<=131072);made+=ll+match;
        ret.push_back({body,{work.begin(),work.begin()+b.count},U(ll)});
    }
    check(data.empty() && made==n);
    return ret;
}
template<class F>void each(int argc,wchar_t** argv,F visit){
    check(argc==3 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter lib(argv[2]);Context ctx(lib);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(lib.lib,name));check(f);f(4);
    }
    Bytes packet(capacity),out(block);
    visitFrames(argv[1],[&](const char* name,unsigned i,char* p,size_t n){
        size_t bytes=ctx.pack(p,n,packet.data());
        ctx.restore(packet.data(),bytes,p,out.data(),n);
        auto all=parts({(const Byte*)packet.data(),bytes},n);
        visit(U(name[1]-'0'),i,n,bytes,all);
    });
}
}
