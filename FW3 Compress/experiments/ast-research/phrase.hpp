#pragma once
// A symbol emits one to three bytes. Each two-byte prefix can have a
// single meaning. An absent suffix always falls back to one byte.
#include "duo-wide.hpp"
#include "yield-model.hpp"
namespace phrase {
using namespace wide;
struct Book {
    B index[65536],prefix[128],suffix[65];
    W mask;
    U bytes() const {return 128+8+std::popcount(mask);}
    U save(B* p)const{
        std::memcpy(p,prefix,128);
        U at=128;
        for(U j=0;j<64;++j)if((mask>>j)&1)p[at++]=suffix[j+1];
        std::memcpy(p+at,&mask,8);
        return at+8;
    }
    static bool open(Decoder& d,const B* p,U bytes){
        if(bytes<136)return false;
        W mask;std::memcpy(&mask,p+bytes-8,8);
        if(bytes!=136+std::popcount(mask))return false;
        for(U j=0;j<256;++j)d.atom[j]=j|(1u<<24);
        U at=128;
        for(U j=0;j<64;++j){
            U word=scan::load(p+2*j);
            d.atom[j+256]=(mask>>j)&1?word|(U(p[at++])<<16)|(3u<<24):word|(2u<<24);
        }
        return true;
    }
    U scanWords(const B* p,U n,uint16_t* dst,U* freq)const{
        U i=0,t=0;
        while(i<n){
            U id=i+1<n?index[scan::load(p+i)]:0;
            U size=1,s=p[i];
            if(id){
                if(id<=64){s=255+id;size=2;}
                else if(i+2<n && suffix[id-64]==p[i+2]){s=191+id;size=3;}
            }
            i+=size;dst[t++]=uint16_t(s);++freq[s];
        }
        return t;
    }
};
struct Follow {
    U next[65][256];
    void clear(){std::memset(next,0,sizeof next);}
    template<bool branchless=false>void append(const B* p,U n,const B* index){
        for(U i=0;i+2<n;++i){
            U id=index[scan::load(p+i)];
            if(branchless || id)++next[id][p[i+2]];
        }
    }
    void finish(const residual::Model& m,Book& book,U threshold,U scale=1)const{
        book.mask=0;
        const auto cost=[&](U n){return std::min(2816,m.lg(m.total)-m.lg(n));};
        for(U j=0;j<64;++j){
            U ab=scan::load(book.prefix+j*2);
            if(book.index[ab]!=j+1)continue;
            auto row=next[j+1];
            U c=U(std::max_element(row,row+256)-row);
            if(row[c]<3)continue;
            U freq=std::min({scale*row[c],m.hist[ab],m.count[c]});
            int common=cost(m.count[ab&255])+cost(m.count[ab>>8]);
            int gain=common+cost(m.count[c])-cost(freq)-512;
            if(gain<=0 || uint64_t(freq)*gain*100<=uint64_t(m.score<5>(ab,m.hist[ab]))*threshold+204800)continue;
            book.mask|=W(1)<<j;
            book.suffix[j+1]=B(c);
            book.index[ab]+=64;
        }
    }
};
}
