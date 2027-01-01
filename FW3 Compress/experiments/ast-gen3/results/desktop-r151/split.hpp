#pragma once
#include "route-run.hpp"
namespace ast3::sparse {
constexpr U Split=10;
inline size_t reverseRecord(B* end,size_t gap,size_t len,size_t distance,size_t previous){
    B tmp[9];
    auto bytes=islands::mini::write<4>(tmp,gap,len,distance,previous);
    for(size_t k=0;k<bytes;++k)end[-1-ptrdiff_t(k)]=tmp[k];
    return bytes;
}
#include "split-parse.inc"
// Literal bytes are all reflected in the decoded digest. Cover every
// non-literal byte before interpreting commands, including the raw digest.
inline uint64_t check(View wire,size_t size){
    return hash(wire.last(size+11),hash(wire.first(12)));
}
inline size_t splitFrame(View x,Out wire,std::vector<U>& table,bool parallel){
    need(x.size()>=131072 && x.size()<=frame && wire.size()>=header+room);
    if(table.size()<flat::entries)table.resize(flat::entries);
    std::fill_n(table.data(),flat::entries,0u);
    auto body=wire.subspan(header,room);
    uint64_t digest=0;
    if(flat::dispatch<true>(parallel?210:211,x,body.data(),digest,{table.data(),x.data()}))
        return direct(wire,U(x.size()),digest);
    size_t cmds=0;
    auto n=splitParse<30|128>(x,body,table.data(),digest,cmds);
    if(!cmds){need(n==x.size());return direct(wire,U(n),digest);}
    need(n+cmds+11<=body.size());
    std::memmove(body.data()+n,body.data()+body.size()-cmds,cmds);
    n+=cmds;
    islands::put(body.data()+n,cmds);put(body.data()+n+3,digest);
    n+=11;
    put(wire.data(),magic);put(wire.data()+4,U(x.size()));put(wire.data()+8,U(n)|(Split<<24));
    put(wire.data()+12,check(wire.first(header+n),cmds));
    return header+n;
}
inline void restoreSplit(View wire,Out y){
    need(y.size()>=131072 && y.size()<=frame && wire.size()>=header+13 && wire.size()<=header+room);
    need(load(wire.data())==magic && load(wire.data()+4)==y.size());
    auto size=wire.size()-header;
    need(load(wire.data()+8)==((Split<<24)|size));
    size_t cmds=islands::get(wire.last(11).data());
    need(cmds>=2 && cmds<=size-11 && cmds<=9*(y.size()/12));
    need(key(wire.data()+12)==check(wire,cmds));
    View lit=wire.subspan(header,size-11-cmds);
    auto p=lit.data()+lit.size();
    size_t pos=0,previous=0;
    flat::GapCopy<true,true,2048> copy{y};
    while(cmds){
        B tmp[9];size_t span=std::min<size_t>(9,cmds);
        for(size_t k=0;k<span;++k)tmp[k]=p[cmds-1-k];
        View in{tmp,span};
        auto r=islands::mini::read<4>(in,previous);
        cmds-=span-in.size();
        need(r.gap<=lit.size() && r.gap<=y.size()-pos);
        if(r.gap)copy(y.data()+pos,lit.data(),r.gap);
        pos+=r.gap;lit=lit.subspan(r.gap);
        need(r.distance && r.distance<=pos && r.length<=y.size()-pos);
        slide(y,pos,r.distance,r.length);pos+=r.length;previous=r.distance;
    }
    need(lit.size()==y.size()-pos);
    if(!lit.empty())copy(y.data()+pos,lit.data(),lit.size());
    need(copy.finish()==key(wire.last(8).data()));
}
}
