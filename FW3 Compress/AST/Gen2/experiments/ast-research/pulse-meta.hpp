#pragma once
#include "cmd-state.hpp"
namespace streamlab::meta {
// Frequencies are normalized to 256. The omitted highest frequency
// is recoverable from the rest, even when two symbols tie.
template<U mode,U k>void write(Stack& out,const U* f){
    U peak=k;
    if constexpr(mode&1){
        peak=0;
        for(U j=1;j<k;++j)if(f[j]>f[peak])peak=j;
    }
    W mask=0;
    U prev=1;
    for(U j=0;j<k;++j){
        if(j==peak)continue;
        U x=f[j]+1;
        if constexpr(mode&2){
            if(!f[j])continue;
            mask|=W(1)<<j;
            x=f[j];
            if constexpr(mode&4){
                // Fold the signed difference from the previous nonzero
                // frequency. The decoder traverses symbols from high to low.
                int d=int(f[j])-int(prev);
                x=U(d>=0?2*d+1:-2*d);prev=f[j];
            }
        }
        out.push(x,2*std::bit_width(x)-1);
    }
    if constexpr(mode&2)out.push(mask,k);
    if constexpr(mode&1)out.push(peak,std::bit_width(k-1));
}
template<U mode,U k>bool read(Source& in,U* f){
    U peak=k;
    if constexpr(mode&1){
        peak=in.pop(std::bit_width(k-1));if(peak>=k)return false;
    }
    U sum=0;
    if constexpr(mode&2){
        if(in.bits<k)return false;
        W mask=in.top()>>(64-k);in.bits-=k;
        if(peak<k && (mask&(W(1)<<peak)))return false;
        std::fill_n(f,k,0u);
        while(mask){
            U i=std::bit_width(mask)-1;
            f[i]=in.frequency()+1;
            mask^=W(1)<<i;
            if constexpr(!(mode&4))sum+=f[i];
        }
        if constexpr(mode&4){
            int prev=1;
            for(U j=0;j<k;++j)if(f[j]){
                int x=int(f[j]);prev+=(x&1)?x/2:-x/2;
                if(prev<=0 || prev>256)return false;
                sum+=f[j]=U(prev);
            }
        }
    }else{
        for(U i=k;i-->0;)if(i!=peak){f[i]=in.frequency();sum+=f[i];}
    }
    if constexpr(mode&1){
        if(sum>=256)return false;
        f[peak]=256-sum;
        return true;
    }
    return sum==256;
}
template<U mode,U k>void encode(Stack& out,const U* f){
    if constexpr(mode&4 && !(mode&2)){
        if(f[0]==256){out.push(1,1);return;}
        write<mode&1,k>(out,f);out.push(0,1);
    }else write<mode,k>(out,f);
}
template<U mode,U k>bool decode(Source& in,U* f){
    if constexpr(mode&4 && !(mode&2)){
        if(in.pop(1)){std::fill_n(f,k,0u);f[0]=256;return true;}
        return read<mode&1,k>(in,f);
    }else return read<mode,k>(in,f);
}
}
