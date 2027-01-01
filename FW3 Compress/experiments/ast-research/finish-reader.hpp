#pragma once
// Private FW3 tags only. Read single-segment, known-size frames emitted
// by the research writer. Keep the history contiguous until final inverse.
extern "C" {
#include "common/huf.h"
size_t commandRead(Byte*,size_t,size_t,const Byte*,size_t,const Byte*,size_t);
}
namespace finish {
struct Small {
    HUF_DTable table[HUF_DTABLE_SIZE(HUF_TABLELOG_MAX)];
    unsigned work[HUF_DECOMPRESS_WORKSPACE_SIZE_U32];
};
static thread_local Small small;
static size_t header(Input data,size_t size){
    expect(data.size()>=6 && data[0]==0x28 && data[1]==0xb5 && data[2]==0x2f && data[3]==0xfd);
    const auto spec=data[4];
    expect(spec==0x20 || spec==0x60 || spec==0xa0);
    const auto n=1u<<(spec>>6);
    expect(data.size()>=5+n);
    uint32_t content=0;std::memcpy(&content,data.data()+5,n);
    expect(content+(n==2?256:0)==size);
    return 5+n;
}
struct Reader {
    bool ready=false,book=false;
    size_t literals(Input src,Byte* lit,size_t& len,const Byte*& view){
        expect(src.size()>=2);
        auto p=src.data();
        if(src.size()>=3 && (wide::load24(p)&WIDE_MARK)==WIDE_MARK){
            expect(book);
#ifdef FINISH_VIEW
            auto field=wide::load24(p);
            if(field&WIDE_RAW){
                len=(field&WIDE_LEN)>>4;
                expect(len<=wide::limit && len<src.size()-3);
                view=p+3;return len+3;
            }
#endif
            return wideRead(lit,&len,p,src.size());
        }
        const unsigned type=p[0]&3,fmt=(p[0]>>2)&3;
        unsigned bytes=type<2?(fmt==1?2:fmt==3?3:1):fmt<=1?3:fmt+2;
        expect(src.size()>bytes);
        uint64_t field=0;std::memcpy(&field,p,bytes);
        auto data=p+bytes;
        if(type<2){
            len=field>>(bytes==1?3:4);
            expect(len<=wide::limit);
            if(type){std::memset(lit,*data,len);return bytes+1;}
            expect(len<src.size()-bytes);
#ifdef FINISH_VIEW
            view=data;
#else
            std::memcpy(lit,data,len);
#endif
            return bytes+len;
        }
        unsigned bits=4*bytes-2;
        len=(field>>4)&((1u<<bits)-1);
        size_t packed=field>>(bits+4);
        expect(len && len<=wide::limit && (fmt==0 || len>=6) && packed && packed<src.size()-bytes);
        size_t got;
        constexpr int flags=HUF_flags_bmi2;
        if(type==3){
            expect(ready);
            got=(fmt?HUF_decompress4X_usingDTable:HUF_decompress1X_usingDTable)
                (lit,len,data,packed,small.table,flags);
        }else{
            small.table[0]=HUF_TABLELOG_MAX*0x01000001u;
            got=(fmt?HUF_decompress4X_hufOnly_wksp:HUF_decompress1X1_DCtx_wksp)
                (small.table,lit,len,data,packed,small.work,sizeof small.work,flags);
            ready=true;
        }
        expect(got==len);
        return bytes+packed;
    }
    template<bool mapped>
    uint64_t read(Input src,Output out,Input map){
        src=src.subspan(header(src,out.size()));
        size_t done=0,hashed=0;
        mix::DigestCopy<131072,true> digest(out.data());
        for(bool last=false;!last;){
            expect(src.size()>=3);
            auto code=wide::load24(src.data());src=src.subspan(3);
            last=code&1;
            auto kind=(code>>1)&3;
            size_t n=code>>3,used=kind==1?1:n;
            size_t cap=std::min<size_t>(wide::limit,out.size()-done);
            expect(kind<3 && n<=wide::limit && used<=src.size());
            auto dst=out.data()+done;
            if(kind==2){
                auto lit=wideExpansion();
                size_t len=0;
                const Byte* view=lit;
                auto z=literals(src.first(n),lit,len,view);
                expect(z<n && len<=cap);
#ifndef FINISH_VIEW
                std::memset(lit+len,0,64);
#else
                // The bounded Span copier needs no read padding. Its
                // wide loads require at least gap + literal length.
                static_assert(CMD_SPAN==691);
#endif
                auto got=commandRead(dst,cap,done,src.data()+z,n-z,view,len);
                expect(got<=cap);
                done+=got;
            }else{
                expect(n<=cap);
                if(kind==0)std::memcpy(dst,src.data(),n);
                else std::memset(dst,src[0],n);
                done+=n;
            }
            src=src.subspan(used);
            if constexpr(!mapped)if(done-hashed>=131072){
                digest.include(out.data()+done);hashed=done;
            }
        }
        expect(src.empty() && done==out.size());
        if constexpr(mapped)return targets::striped<true>(out,out,map,534);
        return digest.finish(out.data()+done);
    }
};
}
