#pragma once
#include "fields.hpp"
namespace g4 {
enum Scripts : u32 { BySource=1, ByHistory=2, ByShape=4, ByPlace=8, Reverse=16, Adjust=32 };
struct ScriptStats {u32 trials[5]{},used[5]{},tuned=0;};
// Every table refers to answers already read from this very frame.
// The performer uses identical integer keys and needs no external book.
struct ScriptBook {
    Step source[1024]{},history[1024]{},shape[1024]{},place[1024]{};
    Step last{};
    u32 head=0,depth=0,lag=0;
    ScriptStats stats{};
    static u32 hash(u32 x) {return (x*0x9e3779b1u)>>22;}
    static u32 token(Step a) {return (a.same<<12)|(a.a<<6)|a.b;}
    void start(u32 n,u32 d) {head=n;lag=d;depth=0;}
    template<class D>
    Step apply(D &io,Answers &recent,bool memo,u32 mask,u32 q,Step s={}) {
        Step &ref=source[hash(q)];
        Step &past=history[hash(token(last))];
        Step &kind=shape[hash(head*257u+depth)];
        Step &pos=place[hash(lag*991u+depth)];
        const Step guesses[]{ref,past,kind,pos,{last.b,last.a,last.same}};
        const u32 order[]{0,2,3,1,4};
        bool found=false;
        for(auto j:order) {
            if(!(mask&(1u<<j))) continue;
            const Step expected=guesses[j];
            if(!expected.legal()) continue;
            bool duplicate=false;
            for(auto k:order) {
                if(k==j) break;
                if((mask&(1u<<k)) && guesses[k]==expected) duplicate=true;
            }
            if(duplicate) continue;
            ++stats.trials[j];
            const u32 ctx=4288+j*16+(depth!=0)+2*(recent.index(expected)<8)+4*(expected.a==expected.b);
            if(io.bit(ctx,s==expected)) {
                s=expected;found=true;
                ++stats.used[j];break;
            }
        }
        if(!found && (mask&Adjust) && past.legal()) {
            const bool exact=past.a==s.a && past.b==s.b;
            if(io.bit(4370+(past.a==past.b),exact)) {
                s.a=past.a;s.b=past.b;
                s.same=number(io,20,s.same);
                require(s.legal());found=true;++stats.tuned;
            }
        }
        if(found) {
            if(memo) recent.learn(s);
        } else s=answer(io,recent,memo,s);
        ref=past=kind=pos=last=s;
        ++depth;
        return s;
    }
};
} // namespace g4
