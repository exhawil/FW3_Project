#pragma once
#include <cstring>
extern "C" {
#include "compress/zstd_compress_sequences.h"
}

// Exercise the same tables and boundary capacities in ordinary and lab builds.
template<class Write>
static bool checkWriter(Write write) {
    constexpr unsigned count=257;
    SeqDef seq[count];
    BYTE ml[count],of[count],ll[count];
    FSE_CTable mt[FSE_CTABLE_SIZE_U32(MLFSELog,MaxML)];
    FSE_CTable lt[FSE_CTABLE_SIZE_U32(LLFSELog,MaxLL)];
    FSE_CTable ot[FSE_CTABLE_SIZE_U32(OffFSELog,MaxOff)];
    short uniform[MaxOff+1];
    for(auto& w:uniform)w=1;
    unsigned scratch[FSE_BUILD_CTABLE_WORKSPACE_SIZE_U32(MaxML,MaxFSELog)];
    if(ERR_isError(FSE_buildCTable_wksp(mt,ML_defaultNorm,MaxML,ML_defaultNormLog,scratch,sizeof scratch)) ||
       ERR_isError(FSE_buildCTable_wksp(lt,LL_defaultNorm,MaxLL,LL_defaultNormLog,scratch,sizeof scratch)) ||
       ERR_isError(FSE_buildCTable_wksp(ot,uniform,MaxOff,5,scratch,sizeof scratch)))return false;
    U32 seed=39457;
    auto next=[&] { seed=seed*1664525u+1013904223u; return seed; };
    for(unsigned pass=0;pass<76;++pass) {
        for(unsigned i=0;i<count;++i) {
            seq[i]=SeqDef{next()|1,U16(next()),U16(next())};
            ml[i]=pass==0?MaxML:BYTE((next()>>8)%(MaxML+1));
            ll[i]=pass==0?MaxLL:BYTE((next()>>8)%(MaxLL+1));
            of[i]=pass==0?MaxOff:BYTE((next()>>8)%(MaxOff+1));
        }
        // One to three constant alphabets exercise zero-bit transitions.
        if(pass>=68) {
            // Rare symbols emit all 26 state bits. Sweep both sides
            // of the 30-bit fast path and the 56-bit split threshold.
            constexpr unsigned widths[]={29,30,31,55,56,57,62,63};
            const unsigned width=widths[pass-68];
            const unsigned m=width<32?0:MaxML;
            const unsigned o=width-LL_bits[MaxLL]-ML_bits[m];
            auto build=[&](FSE_CTable* table,unsigned log,unsigned rare,unsigned maxCode) {
                short weights[MaxML+1]{};
                weights[rare]=1;
                weights[rare?0:1]=short((1u<<log)-1);
                return !ERR_isError(FSE_buildCTable_wksp(table,weights,maxCode,log,scratch,sizeof scratch));
            };
            if(!build(mt,MLFSELog,m,MaxML) || !build(lt,LLFSELog,MaxLL,MaxLL) ||
               !build(ot,OffFSELog,o,MaxOff))return false;
            std::memset(ml,m,count);
            std::memset(ll,MaxLL,count);
            std::memset(of,o,count);
        } else if(pass>=64) {
            if(ERR_isError(FSE_buildCTable_rle(mt,3)))return false;
            std::memset(ml,3,count);
            if(pass>=65) {
                if(ERR_isError(FSE_buildCTable_rle(lt,0)))return false;
                std::memset(ll,0,count);
            }
            if(pass>=66) {
                if(ERR_isError(FSE_buildCTable_rle(ot,0)))return false;
                std::memset(of,0,count);
            }
        }
        const size_t n=pass==67?1:pass==0 || pass>=64?count:1+(pass-1)*4;
        BYTE ref[4096],test[4096];
        const auto full=ZSTD_encodeSequences(ref,sizeof ref,mt,ml,ot,of,lt,ll,seq,n,0,0);
        if(ERR_isError(full) || full+32>=sizeof ref)return false;
        auto compare=[&](size_t cap) {
            const auto expected=ZSTD_encodeSequences(ref,cap,mt,ml,ot,of,lt,ll,seq,n,0,0);
            {
                std::memset(test+cap,0x5a,16);
                auto r=write(test,cap,mt,ml,ot,of,lt,ll,seq,n);
                if(expected!=r || (!ERR_isError(r) && (r>cap || std::memcmp(ref,test,r))))return false;
                for(unsigned k=0;k<16;++k)if(test[cap+k]!=0x5a)return false;
            }
            return true;
        };
        for(size_t cap=8;cap<=full+12;cap+=cap+24<full?17:1)if(!compare(cap))return false;
        for(size_t cap=12*n+7;cap<=12*n+9;++cap)if(!compare(cap))return false;
    }
    return true;
}
