#pragma once
#include "sequence-driver.hpp"
#include "budget.h"
#pragma comment(lib,"budget-reader.lib")
namespace wire {
using N=uint64_t;
static Input take(Input& src,size_t n){
    check(n<=src.size());
    auto part=src.first(n);src=src.subspan(n);return part;
}
static N peek(Input src,size_t n){
    check(n<=src.size() && n<=5);
    N x=0;
    for(size_t i=0;i<n;++i)x|=N(src[i])<<(8*i);
    return x;
}
struct Row{
    N from=0,raw=0,packed=0,kind=0,lc=0,commands=0,lit=0,copied=0;
    N frame=0,map=0,blockHead=0,rawBytes=0,sparse=0,records=0;
    N literalHead=0,tree=0,jumps=0,literalPayload=0,cmdHead=0;
    N state[3]{},extra[3]{},tail=0;
    N sum()const{
        return 8*(frame+map+blockHead+rawBytes+sparse+records+
               literalHead+tree+jumps+literalPayload+cmdHead)+tail+
               state[0]+state[1]+state[2]+extra[0]+extra[1]+extra[2];
    }
};
template<class Report>void parse(Input src,size_t size,Report report){
    const size_t packed=src.size();
    auto id=peek(src,1);
    check(id==151 || id==243);
    auto map=id==243?(size+131071)/131072:0;
    auto header=take(src,10+map);
    unsigned type=header.back();
    if(type==139){
        check(id==151);
        Row r{};r.kind=3;r.frame=13;r.packed=packed;r.raw=size;
        r.commands=peek(take(src,3),3);
        for(size_t j=0;j<r.commands;++j){
            auto rec=take(src,9);r.records+=9;
            N skip=peek(rec,3),len=peek(rec.subspan(3),3),pos=peek(rec.subspan(6),3);
            take(src,skip);r.sparse+=skip;
            check(len && pos<r.sparse+r.copied);
            r.copied+=len;
        }
        r.sparse+=src.size();r.lit=r.sparse;
        check(r.sparse+r.copied==size && r.sum()==packed*8);
        report(r,std::span<const BudgetCommand>{});
        return;
    }
    check(type==175);
    size_t h=0,checksum=0;
    std::unique_ptr<void,decltype(&endBudget)> reader(beginBudget(src.data(),src.size(),&h,&checksum),endBudget);
    check(reader!=nullptr);
    take(src,h);
    std::vector<BudgetCommand> cmds(131072/3+1);
    bool last=false;
    size_t produced=0,used=0;
    while(!last){
        Row r{};r.from=produced;
        if(!used){r.frame=10+h;r.map=map;}
        N marker=peek(take(src,3),3);
        last=marker&1;r.kind=(marker>>1)&3;
        check(r.kind<3);
        auto len=marker>>3;
        auto body=take(src,r.kind==1?1:len);
        r.blockHead=3;
        if(last){take(src,checksum);r.frame+=checksum;}
        r.packed=r.frame+r.map+3+body.size();
        if(r.kind<2){
            r.raw=r.lit=len;r.rawBytes=body.size();
        }else{
            unsigned first=unsigned(peek(body,1)),fmt=(first>>2)&3;
            r.lc=first&3;
            if(r.lc<2){
                r.literalHead=fmt==1?2:fmt==3?3:1;
                r.lit=peek(body,r.literalHead)>>(r.literalHead==1?3:4);
                r.literalPayload=r.lc?1:r.lit;
                take(body,r.literalHead+r.literalPayload);
            }else{
                r.literalHead=fmt<2?3:fmt+2;
                auto bits=peek(take(body,r.literalHead),r.literalHead)>>4;
                auto width=r.literalHead*4-2;
                r.lit=bits&((N(1)<<width)-1);
                auto section=take(body,bits>>width);
                if(r.lc==2){
                    N lead=peek(section,1);
                    r.tree=1+(lead>=128?(lead-126)/2:lead);
                    take(section,r.tree);
                }
                if(fmt){r.jumps=6;take(section,6);}
                r.literalPayload=section.size();
            }
            BudgetBlock b{};
            check(readBudget(reader.get(),body.data(),body.size(),&b,cmds.data(),cmds.size())==0);
            r.commands=b.count;r.cmdHead=b.header;r.tail=b.tail;
            for(unsigned i=0;i<3;++i)r.state[i]=b.initial[i];
            size_t literal=0;
            for(size_t j=0;j<b.count;++j){
                auto& v=cmds[j];
                literal+=v.literal;
                check(v.match>=3 && v.distance && v.distance<=produced+literal+r.copied);
                r.copied+=v.match;
                for(unsigned i=0;i<3;++i){r.state[i]+=v.state[i];r.extra[i]+=v.extra[i];}
            }
            check(literal<=r.lit);
            r.raw=r.lit+r.copied;
        }
        check(r.raw<=131072 && r.sum()==r.packed*8);
        report(r,std::span<const BudgetCommand>(cmds.data(),r.commands));
        used+=r.packed;produced+=r.raw;
    }
    check(used==packed && produced==size && src.empty());
}
}
