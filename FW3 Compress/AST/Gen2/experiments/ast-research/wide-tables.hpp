#pragma once
// Private method 217. Canonical codes for code lengths. The only
// side information is a selector in two unused bits of the token count.
namespace widths {
struct Symbol {U bits=0,n=0;};
struct Tables {
    Symbol enc[256]{};
    uint16_t dec[4096]{};
};
constexpr Tables make(bool sparse){
    Tables table{};
    Symbol code[12]{};
    // Sparse: 0 in one bit, 5..11 in four, 1..4 in six.
    // Dense: 9 in two, 0 and 7,8,10,11 in three, 5..6 in five,
    // 1..4 in six. Both trees fill the prefix space exactly.
    U pos=0;
    for(U n=1;n<=6;++n){
        for(U i=0;i<12;++i){
            U len=sparse?(i==0?1:i<5?6:4):(i==9?2:i==0||i>=7?3:i>=5?5:6);
            if(len!=n)continue;
            U x=pos>>(6-len),bits=0;
            for(U j=0;j<len;++j){bits=2*bits+(x&1);x>>=1;}
            code[i]={bits,len};pos+=64>>len;
        }
    }
    for(U a=0;a<12;++a)for(U b=0;b<12;++b){
        U idx=a+16*b;
        U key=code[a].bits+(code[b].bits<<code[a].n),used=code[a].n+code[b].n;
        table.enc[idx]={key,used};
        for(U j=key;j<4096;j+=1u<<used)table.dec[j]=uint16_t(idx+(used<<8));
    }
    return table;
}
inline constexpr Tables sparse=make(true),dense=make(false);
constexpr U bytes=alpha/2;
static inline U pack(B* dst,const B* src,U& selector){
    U a=0,b=0;
    for(U j=0;j<bytes;++j){
        a+=sparse.enc[src[j]].n;b+=dense.enc[src[j]].n;
    }
    U len=(std::min(a,b)+7)/8;
    if(len>=bytes){selector=0;std::memcpy(dst,src,bytes);return bytes;}
    selector=a<b?1:2;
    auto& lut=selector==1?sparse.enc:dense.enc;
    W acc=0;U shift=0,t=0;
    for(U j=0;j<bytes;j+=4){
        auto x=lut[src[j]],y=lut[src[j+1]],z=lut[src[j+2]],w=lut[src[j+3]];
        U left=x.bits+(y.bits<<x.n),right=z.bits+(w.bits<<z.n);
        acc|=(left|(W(right)<<(x.n+y.n)))<<shift;
        shift+=x.n+y.n+z.n+w.n;
        std::memcpy(dst+t,&acc,8);
        t+=shift/8;acc>>=shift&~7u;shift&=7;
    }
    dst[t]=B(acc);return len;
}
// Eight mandatory jump bytes follow the coded lengths. Their presence
// permits the unaligned final read without any out-of-range access.
static inline U unpack(B* dst,const B* src,size_t available,U selector){
    if(selector<1 || selector>2 || available<8)return 0;
    const auto& lut=selector==1?sparse.dec:dense.dec;
    U consumed=0;
    for(U j=0;j<bytes;j+=4){
        if((consumed>>3)>available-8)return 0;
        W word;std::memcpy(&word,src+(consumed>>3),8);word>>=consumed&7;
        for(U k=0;k<4;++k){
            U item=lut[word&4095];dst[j+k]=B(item);
            word>>=item>>8;consumed+=item>>8;
        }
    }
    U n=(consumed+7)/8;
    if(n>=bytes || n>available-8)return 0;
    if((consumed&7) && (src[n-1]>>(consumed&7)))return 0;
    return n;
}
}
