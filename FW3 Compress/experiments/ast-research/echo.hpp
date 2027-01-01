#pragma once
#include "cmd-core.hpp"
namespace streamlab {
// Never renumber an ordinary distance. Ranks >=2^23 are internal
// tokens for one of the extra ANS symbols. Only the low payload is
// carried in the bypass stream.
template<U id>struct Echo{
    static constexpr U kind=id/100,width=id%100,limit=1u<<width;
    static constexpr bool separate=kind>=15 && kind<=18;
    static constexpr bool dual=kind==19 || kind==20;
    static constexpr U symbols=separate?(kind==15?25:26):dual?(kind==19?25:26):id?24:23;
    static constexpr bool cache=kind==5 || kind==6 || kind==7;
    static constexpr U flag=1u<<23;
    U book[cache?limit:1]{},at=0,last=0,prior=0;
    static U hash(U d){
        if constexpr(kind==6)return d&(limit-1);
        else return (d*2654435761u)>>(32-width);
    }
    static U bits(U s){
        if constexpr(dual)return s<23?s:s==23?3:width;
        return s>=23?width:s;
    }
    U center(const History& h,U l,U m)const{
        if constexpr(kind==1)return h.a;
        if constexpr(kind==3)return h.c;
        if constexpr(kind==8)return h.b+l;
        if constexpr(kind==9)return h.b+l+last;
        if constexpr(kind==10)return h.b+last;
        if constexpr(kind==11)return h.b-m;
        if constexpr(kind==12)return h.b+prior+l+last;
        if constexpr(kind==13)return h.a+l;
        return h.b;
    }
    // Distance and history must always refer to the source, including
    // after a predicted hit. History registers are updated by the caller.
    void advance(U d,U l,U m){
        if constexpr(cache)book[hash(d)]=d;
        prior=l;last=m;++at;
    }
    U encode(const History& h,U r,U d,U l,U m){
        if constexpr(!id)return r;
        if constexpr(separate || dual){
            U token=r;
            U a=d-h.a+limit/2,b=d-h.b+limit/2,c=d-h.c+limit/2;
            if constexpr(separate){
                if(a<limit)token=flag+a;
                if(kind!=15 && c<limit)token=(flag<<2)+c;
                if(b<limit)token=(flag<<1)+b;
            }else{
                if(kind==20 && a<limit)token=(flag<<2)+a;
                if(b<limit)token=(flag<<1)+b;
                U inner=d-h.b+4;
                if(inner<8)token=flag+inner;
            }
            constexpr U threshold=limit<<(kind==17?5:kind==18?7:3);
            return ((r>3)&(d>=threshold))?token:r;
        }
        U payload=limit;
        if constexpr(cache){
            U key=hash(d);
            if(book[key]==d)payload=key;
        }else if constexpr(kind==4){
            U a=d-h.a+limit/4,b=d-h.b+limit/4;
            if(a<limit/2)payload=a;
            if(b<limit/2)payload=b+limit/2;
        }else if constexpr(kind==14){
            U a=d-h.a+limit/8,b=d-h.b+limit/4,c=d-h.c+limit/8;
            if(a<limit/4)payload=a;
            if(c<limit/4)payload=c+limit/4;
            if(b<limit/2)payload=b+limit/2;
        }else payload=d-center(h,l,m)+limit/2;
        advance(d,l,m);
        bool hit=(r>3)&(d>=(limit<<(kind==7?1:3)))&(payload<limit);
        return hit?flag+payload:r;
    }
    U decode(const History& h,U r,U l,U m)const{
        if(r<flag)return h.resolve(r);
        if constexpr(separate || dual){
            if(r>=(flag<<2))return (dual?h.a:h.c)+(r-(flag<<2))-limit/2;
            if(r>=(flag<<1))return h.b+(r-(flag<<1))-limit/2;
            if constexpr(dual)return h.b+(r-flag)-4;
            return h.a+(r-flag)-limit/2;
        }
        U t=r-flag;
        if(t>=limit)return 0;
        if constexpr(cache)return book[t];
        if constexpr(kind==4)return (t<limit/2?h.a:h.b)+(t&(limit/2-1))-limit/4;
        if constexpr(kind==14){
            if(t>=limit/2)return h.b+t-limit/2-limit/4;
            return (t<limit/4?h.a:h.c)+(t&(limit/4-1))-limit/8;
        }
        return center(h,l,m)+t-limit/2;
    }
};
}
