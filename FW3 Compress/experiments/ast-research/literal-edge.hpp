#pragma once
// Compare both algorithms at each edge of a protected allocation.
namespace literalEdge {
struct Guard {
    Byte *base,*end;
    explicit Guard(size_t n){
        size_t len=(n+4095)&~size_t(4095);
        base=static_cast<Byte*>(VirtualAlloc(nullptr,len+8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        DWORD prior;
        check(base && VirtualProtect(base,4096,PAGE_NOACCESS,&prior));
        end=base+4096+len;
        check(VirtualProtect(end,4096,PAGE_NOACCESS,&prior));
    }
    Byte* at(size_t n,bool right){return right?end-n:base+4096;}
    ~Guard(){VirtualFree(base,0,MEM_RELEASE);}
};
static Guard source(wide::limit+256),dest(wide::phraseSpace);
static unsigned sections,cuts,flips,invalid,synthetic;
static bool validate(Byte* p,size_t n,bool right){
    auto out=dest.at(wide::phraseSpace,right);
    size_t a=0,b=0;
    auto old=dec.read<4,5>(expanded,a,p,n);
    auto got=dec.read<5,5,0,2,2>(out,b,p,n);
    check(old==got);
    if(old==wide::fail)return false;
    check(a==b && b<=wide::limit && !memcmp(out,expanded,b));
    return true;
}
static void inspect(Input src){
    size_t n=src.size();check(n>=3 && n<=wide::limit+256);
    for(bool right:{false,true}){
        auto p=source.at(n,right);
        memcpy(p,src.data(),n);
        check(validate(p,n,right));++sections;
        for(size_t k=0;k<6;++k){
            size_t j=k<3?k:k==3?n-1:k==4?n/2:(sections*2654435761u)%n;
            Byte mask=Byte(1u<<((sections+k)%8));
            p[j]^=mask;
            invalid+=!validate(p,n,right);++flips;
            p[j]^=mask;
        }
        for(size_t len:{n-1,n/2,size_t(2),size_t(0)}){
            p=source.at(len,right);memcpy(p,src.data(),len);
            check(!validate(p,len,right));++cuts;
        }
    }
}
static void edges(){
    // One-bit symbols emit either 00 or 12 34 56. Construct streams
    // independently of the writer, including the final partial refill.
    for(U i=0;i<256;++i)dec.atom[i]=i|(1u<<24);
    for(U i=256;i<320;++i)dec.atom[i]=0x03563412;
    for(U i=1;i<=84;++i)for(U t:{i,wide::limit-i}){
        U triples=std::min(20u,std::min(t,(wide::limit-t)/2));
        for(bool overflow:{false,true}){
            auto emit=overflow?std::min(t,20u):triples;
            U declared=overflow?t:t+2*emit;
            std::vector<Byte> wire(wide::header,0);
            wide::writeSize(wire.data(),declared,false);wide::store24(wire.data()+3,t);
            wire[6]=wire[6+128]=1;
            for(U a=0;a<4;++a){
                U bits=(t+3-a)/4,z=bits/8+1;
                wire[wide::header-8+a*2]=Byte(z);
                wire[wide::header-7+a*2]=Byte(z>>8);
                size_t start=wire.size();wire.resize(start+z);
                wire[start+bits/8]=Byte(1u<<(bits%8));
                for(U k=0;k<bits && a+4*(bits-1-k)>=t-emit;++k)
                    wire[start+k/8]|=Byte(1u<<(k%8));
            }
            for(bool right:{false,true}){
                auto p=source.at(wire.size(),right);memcpy(p,wire.data(),wire.size());
                check(validate(p,wire.size(),right)==!overflow);
                if(!overflow){
                    auto d=dest.at(wide::phraseSpace,right);
                    for(U j=0;j<t-emit;++j)check(!d[j]);
                    for(U j=t-emit;j<declared;j+=3)check(d[j]==18 && d[j+1]==52 && d[j+2]==86);
                }
                ++synthetic;
            }
        }
    }
}
}
