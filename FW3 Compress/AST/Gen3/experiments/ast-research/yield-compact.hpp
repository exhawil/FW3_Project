#pragma once
// Stage uncompressed literal sections in the final buffer. Only
// committed blocks enter the model. Shrink the sections in place,
// copying sequence data only when an earlier section got shorter.
#include "yield-model.hpp"
#ifdef ROUTE_METER
#include "route-meter.hpp"
#endif
extern "C" {
#include "common/huf.h"
}
namespace pending {
__declspec(noinline) static size_t raw954(Byte* dst,const Byte* at,unsigned n,unsigned code,Byte* tmp){
    HUF_CREATE_STATIC_CTABLE(table,255);
    HUF_repeat rep=HUF_repeat_none;
    alignas(8) Byte work[HUF_WORKSPACE_SIZE];
    size_t pos=0;
    unsigned consumed=0;
    while(consumed<n){
        const unsigned len=std::min(16320u,n-consumed);
        const unsigned last=consumed+len==n?(code&1):0;
        rep=HUF_repeat_none;
        auto src=at+3+consumed;
        auto z=len>=4096?HUF_compress4X_repeat(tmp+pos+9,len,src,len,255,11,work,sizeof(work),table,&rep,HUF_flags_bmi2):0;
        if(z>1 && z<len-7){
            wide::store24(tmp+pos,last|4|(unsigned(z+6)<<3));
            wide::store24(tmp+pos+3,islands976::marker);
            wide::store24(tmp+pos+6,len|0x200000u);
            pos+=z+9;
        }else{
            wide::store24(tmp+pos,last|(len<<3));
            std::memcpy(tmp+pos+3,src,len);
            pos+=len+3;
        }
        consumed+=len;
    }
    if(pos>=n+3)return 0;
    std::memcpy(dst,tmp,pos);
    return pos;
}
static inline size_t choose976(Byte* dst,const Byte* src,unsigned n,unsigned last,Byte* tmp,bool ok){
    if(n<4096 || n>131072)return 0;
    if(!ok)return islands976::pack(dst,src,n,last,tmp);
    auto merged=tmp+196608;
    unsigned pos=0;
    for(unsigned at=0;at<n;){
        unsigned count=std::min(12288u,n-at);
        if(n-at<16320u)count=n-at;
        unsigned mark=at+count==n?last:0;
        auto p=src+at;
        auto target=merged+pos;
        auto z=islands976::pack(target,p,count,mark,tmp);
        unsigned level=0;
        auto stride=phase995::choose(p,count,level);
        unsigned A=0,B=0;
        uint64_t plain[4]{},residual[4]{};
        for(unsigned k=0;k<8;k++){
            auto q=p+16+((count-48)*k)/7;
            for(unsigned j=0;j<32;j++){
                unsigned v=q[j],u=Byte(v-(q-stride)[j]);
                plain[v>>6]|=1ull<<(v&63);
                residual[u>>6]|=1ull<<(u&63);
            }
        }
        for(unsigned k=0;k<4;k++){
            A+=std::popcount(plain[k]);B+=std::popcount(residual[k]);
        }
        auto prior=z;
        if(!z || z*2>count){
            auto q=islands976::pack990(tmp+589824,p,count,mark);
            if(q && (!z || q<z)){std::memcpy(target,tmp+589824,q);z=q;}
        }
        unsigned r=0;
        if(level>=550 && B<=A+8 && (!z || z*3>count)){
            r=phase995::pack(tmp+786432,p,count,mark,tmp,stride);
            if(r && (!z || r<z)){std::memcpy(target,tmp+786432,r);z=r;}
        }
        if((!prior || prior*4>count*3) && (!r || A<=B+8)){
            bool tryHuf=A<162;
            if(!tryHuf){
                uint64_t bitmap[4]{};
                for(unsigned k=0;k<8;k++){
                    auto q=p+((count-32)*k)/7;
                    for(unsigned j=0;j<32;j++){unsigned v=q[j];bitmap[v>>6]|=1ull<<(v&63);}
                }
                unsigned seen=0;for(auto v:bitmap)seen+=std::popcount(v);
                tryHuf=seen<=(prior?127:151) || (!prior && (bitmap[0]&1) && seen<162);
            }
            if(tryHuf){
                auto h=raw954(tmp+393216,p-3,count,mark,tmp);
                if(h && (!z || h<z)){std::memcpy(target,tmp+393216,h);z=h;}
            }
        }
        if(!z){wide::store24(target,mark|(count<<3));std::memcpy(target+3,p,count);z=count+3;}
        pos+=unsigned(z);at+=count;
    }
    if(pos>=n+3)return 0;
    std::memcpy(dst,merged,pos);
    return pos;
}
#if defined(LINK_AUDIT) && defined(LINK_LITERALS)
static thread_local uint64_t skipped[2];
extern "C" __declspec(dllexport) void linkSkipped(uint64_t* out){
    out[0]=skipped[0];out[1]=skipped[1];skipped[0]=skipped[1]=0;
}
#endif
#ifndef WIDE_LEAN
static thread_local residual::Model model;
#endif
inline size_t stage(Byte* out,size_t cap,const Byte* in,size_t n){
#ifdef DUO_CLOCK
    meter::Scope stageClock{8};
#endif
    if(n>wide::limit || n+3>cap)return wide::fail;
    wide::writeSize(out,unsigned(n),true);
#ifdef LINK_LITERALS
#ifdef LINK_AUDIT
    if(in==out+3){++skipped[0];skipped[1]+=n;}
#endif
    if(n && in!=out+3)std::memcpy(out+3,in,n);
#else
    if(n)std::memcpy(out+3,in,n);
#endif
    return n+3;
}
inline size_t compact(Byte* data,size_t size,unsigned config,Byte* spare976){
#ifdef ROUTE_METER
    routeMeter::Watch compaction{4};
#endif
#ifdef DUO_CLOCK
    meter::Scope compactClock{1};
    auto before=meter::now();
#endif
    ZSTD_frameHeader f{};
    if(ZSTD_getFrameHeader(&f,data,size)!=0 || f.checksumFlag || f.headerSize>=size)return 0;
    auto start=data+f.headerSize,end=data+size;
#ifdef WIDE_PHRASE
    struct Train {residual::Model model;phrase::Follow follow;};
    static_assert(sizeof(Train)<=sizeof(wide::Encoder) && alignof(Train)<=alignof(wide::Encoder));
    auto& train=*::new(static_cast<void*>(literalWorkspace())) Train;
    auto& model=train.model;
#elif defined(WIDE_LEAN)
    auto& model=*::new(static_cast<void*>(literalWorkspace())) residual::Model;
#endif
    model.clear();
    Byte* at=start;
    bool raw976=false,safe976=true;
    for(bool last=false;!last;){
        if(end-at<3)return 0;
        unsigned code=wide::load24(at);at+=3;last=code&1;
        unsigned kind=(code>>1)&3,bytes=kind==1?1:code>>3;
        if(kind>2 || bytes>size_t(end-at))return 0;
        raw976|=kind==0 && bytes>=4096;
        if(kind==2 && bytes && (at[0]&3)==3)safe976=false;
        if(kind==2 && bytes>=3 && (wide::load24(at)&WIDE_MARK)==WIDE_MARK){
            unsigned n=(wide::load24(at)&WIDE_LEN)>>4;
            if(n+3>=bytes || n>wide::limit || !(at[2]&64))return 0;
#ifdef WIDE_SPREAD
            unsigned wanted=config==0?n:config<=3?(512u<<(config-1)):
                            config<=6?(512u<<(config-4)):std::clamp(n/16,512u,4096u);
            auto add=[&](const Byte* p,unsigned len){
#ifdef WIDE_STRIDE
                model.edges(p,len);
#else
                model.append(p,len);
#endif
            };
            if(wanted>=n)add(at+3,n);
            else if(config<=3)add(at+3+(n-wanted)/2,wanted);
            else for(unsigned j=0;j<8;++j)
                add(at+3+((2*j+1)*n-wanted)/16,wanted/8);
#else
            if(config==7)model.sample(at+3,n,2);
            else{
                unsigned count=config<3?n:std::min(n,512u<<(config-3));
                model.append(at+3+(n-count)/2,count);
            }
#endif
        }
        at+=bytes;
    }
    if(at!=end)return 0;
    if(!model.total){
#ifdef DUO_CLOCK
        meter::stats[0]+=meter::now()-before;
#endif
        if(!raw976)return size;
        auto dst=start;
        for(auto p=start;p<end;){
            unsigned code=wide::load24(p),kind=(code>>1)&3,bytes=kind==1?1:code>>3;
            auto next=p+3+bytes;
            size_t used=kind==0?choose976(dst,p+3,bytes,code&1,spare976,safe976):0;
            if(!used){
                used=3+bytes;
                if(dst!=p)std::memmove(dst,p,used);
            }
            dst+=used;p=next;
        }
        return size_t(dst-data);
    }
    auto& b=duo::book;
#ifdef WIDE_PHRASE
#ifdef WIDE_STRIDE
    model.singles();
    model.finish<5,true>(b.index,b.prefix);
#else
    model.finish<5>(b.index,b.prefix);
#endif
    train.follow.clear();
    // The first walk above validated all section lengths and markers.
    for(auto p=start;p<end;){
        unsigned code=wide::load24(p),kind=(code>>1)&3,bytes=kind==1?1:code>>3;
        if(kind==2 && bytes>=3 && (wide::load24(p+3)&WIDE_MARK)==WIDE_MARK){
            unsigned n=(wide::load24(p+3)&WIDE_LEN)>>4;
            unsigned wanted=std::clamp(n/16,512u,4096u);
            if(wanted>=n)train.follow.append<true>(p+6,n,b.index);
            else for(unsigned j=0;j<8;++j)
                train.follow.append<true>(p+6+((2*j+1)*n-wanted)/16,wanted/8,b.index);
        }
        p+=3+bytes;
    }
    train.follow.finish(model,b,100);
#if defined(LITERAL_FRAME) && !defined(LITERAL_LAZY)
    unsigned planAtoms[wide::alpha];
    std::fill_n(planAtoms,256,1u<<24);
    for(unsigned j=0;j<64;++j)planAtoms[256+j]=unsigned(2+((b.mask>>j)&1))<<24;
#endif
#ifdef WIDE_COMPACT
    static_assert(sizeof(phrase::Fast)==65536*sizeof(uint16_t));
    static_assert(sizeof(wide::Encoder)%alignof(phrase::Fast)==0);
    // Reusing command scratch requires a new, zero-filled lookup.
    auto& fast=*::new(static_cast<void*>(literalWorkspace()+sizeof(wide::Encoder))) phrase::Fast;
    fast.set(b,true);
#else
    static thread_local phrase::Fast fast;
    fast.set(b,true);
    struct Reset {~Reset(){fast.set(duo::book,false);}} reset;
#endif
#else
    Byte pairs[128];
#ifdef WIDE_SPREAD
    model.finish<5>(b.token,pairs);
#else
    if(config==0)model.finish<0>(b.token,pairs);
    else if(config==2)model.finish<5>(b.token,pairs);
    else model.finish<1>(b.token,pairs);
#endif
    for(unsigned i=0;i<64;++i)std::memcpy(b.header+2+3*i,pairs+2*i,2);
#endif
    b.ready=true;
#ifdef WIDE_LEAN
    auto& wideWriter=*::new(static_cast<void*>(literalWorkspace())) wide::Encoder;
#endif
#ifdef DUO_CLOCK
    meter::stats[0]+=meter::now()-before;
#endif
    at=start;auto dst=start;
    while(at<end){
        unsigned code=wide::load24(at),kind=(code>>1)&3,bytes=kind==1?1:code>>3;
        auto next=at+3+bytes;
        if(kind==2 && bytes>=3 && (wide::load24(at+3)&WIDE_MARK)==WIDE_MARK){
            unsigned n=(wide::load24(at+3)&WIDE_LEN)>>4;
#ifdef ROUTE_METER
            routeMeter::cells[9]+=n;
            auto started=routeMeter::now();
#endif
#ifdef DUO_CLOCK
            meter::stats[9]+=n;
#endif
#ifdef WIDE_PHRASE
            auto scan=[&](auto... args){return fast.scanWords(args...);};
#ifdef WIDE_COMPACT
            size_t used=wideWriter.write<3,false,WIDE_PHRASE,2,true>(dst+3,n+3,at+6,n,nullptr,scan
#ifdef LITERAL_COMPARE
                ,{nullptr,literalChoice,b.mask}
#elif defined(LITERAL_LAZY)
                ,{nullptr,LITERAL_FRAME,b.mask}
#elif defined(LITERAL_FRAME)
                ,{planAtoms,LITERAL_FRAME}
#endif
            );
#elif defined(WIDE_STRIDE)
            size_t used=wideWriter.write<3,false,WIDE_PHRASE,2>(dst+3,n+3,at+6,n,nullptr,scan);
#else
            size_t used=wideWriter.write<3,false,WIDE_PHRASE>(dst+3,n+3,at+6,n,nullptr,scan);
#endif
#elif defined(WIDE_QUARTER)
            size_t used=wideWriter.write<19,true>(dst+3,n+3,at+6,n,b.token);
#else
            size_t used=wideWriter.write<19>(dst+3,n+3,at+6,n,b.token);
#endif
#ifdef ROUTE_METER
            routeMeter::cells[5]+=routeMeter::now()-started;
#endif
            if(used>n+3)return 0;
            auto tail=bytes-3-n;
            std::memmove(dst+3+used,at+6+n,tail);
            wide::store24(dst,(code&7)|(unsigned(used+tail)<<3));
            dst+=3+used+tail;
        }else{
            if(kind==0 && bytes>=4096){
                size_t used=choose976(dst,at+3,bytes,code&1,spare976,safe976);
                if(used){dst+=used;at=next;continue;}
            }
            if(at!=dst)std::memmove(dst,at,3+bytes);
            dst+=3+bytes;
        }
        at=next;
    }
    return size_t(dst-data);
}
}
