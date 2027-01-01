#pragma once
#include <vector>
#include <chrono>
// Candidate representation of one complete command section, after
// rank formation. The rank stream is preserved even across repeats.
namespace runs {
using namespace streamlab;
struct Triple {
    U gap,length,rank;
    bool operator==(const Triple&)const=default;
};
using Data=std::vector<B>;
static void number(Data& out,U x){
    while(x>=128){out.push_back(B(x|128));x>>=7;}
    out.push_back(B(x));
}
static void write(Data& out,const Triple* src,U n,U periods,U& copied){
    out.clear();
    U head=0xc000+std::min(n,16383u);
    out.push_back(B(head));out.push_back(B(head>>8));
    if(n>=16383){out.push_back(B(n));out.push_back(B(n>>8));}
    copied=0;
    for(U i=0;i<n;){
        U best=1,which=0;
        for(U k=0;k<periods && (1u<<k)<=i;++k){
            U step=1u<<k,run=0;
            while(i+run<n && src[i+run]==src[i+run-step])++run;
            if(run>best){best=run;which=k;}
        }
        if(best>1){
            out.push_back(B(128+which*32+std::min(best-2,31u)));
            if(best>=33)number(out,best-33);
            copied+=best;i+=best;continue;
        }
        auto x=src[i++];
        U a=x.gap,b=x.length-3,c=x.rank-1;
        out.push_back(B(std::min(a,7u)+8*std::min(b,3u)+32*std::min(c,3u)));
        if(a>=7)number(out,a-7);
        if(b>=3)number(out,b-3);
        if(c>=3)number(out,c-3);
    }
}
static bool read(const B* src,size_t size,Triple* dst,U expected){
    if(size<2 || src[1]<192 || expected>maxCmd)return false;
    U n=src[0]+256*src[1]-0xc000;
    size_t pos=2;
    if(n==16383){
        if(size<4)return false;
        n=src[2]+256*src[3];pos=4;
        if(n<16383)return false;
    }
    if(n!=expected)return false;
    auto add=[&](U& v,U max){
        for(U shift=0;shift<=21 && pos<size;shift+=7){
            U b=src[pos++];
            v+=(b&127)<<shift;
            if(v>max)return false;
            if(b<128)return !shift || b!=0;
        }
        return false;
    };
    for(U i=0;i<n;){
        if(pos==size)return false;
        U token=src[pos++];
        if(token>=128){
            U step=1u<<((token>>5)&3),len=(token&31)+2;
            if(step>i || (len==33 && !add(len,n)) || len>n-i)return false;
            while(len--){dst[i]=dst[i-step];++i;}
        }else{
            U a=token&7,b=((token>>3)&3)+3,c=(token>>5)+1;
            if((a==7 && !add(a,131072)) || (b==6 && !add(b,131072)) ||
               (c==4 && !add(c,(1u<<22)+3)))return false;
            dst[i++]={a,b,c};
        }
    }
    return pos==size;
}
static Triple original[maxCmd],restored[maxCmd];
static Data buf;
static void test(){
    buf.reserve(12*maxCmd+8);
    for(U step:{1u,2u,4u,8u})for(U n:{0u,1u,2u,32u,33u,35u,41u,16382u,16383u,maxCmd}){
        for(U i=0;i<n;++i)original[i]={i%step,131072,4194307};
        U count;
        write(buf,original,n,4,count);
        check(read(buf.data(),buf.size(),restored,n));
        check(std::equal(original,original+n,restored));
        for(size_t i=0;i<buf.size();++i)check(!read(buf.data(),i,restored,n));
    }
    for(auto bad:{Data{2,192,128},Data{2,192,0,128},Data{1,192,7,128,0},
                  Data{1,192,7,255,255,255,255},Data{0,192,0},Data{255,255,0,0}})
        check(!read(bad.data(),bad.size(),restored,bad[0]));
}
using Timer=std::chrono::steady_clock;
static U group,frame,index;
static void evaluate(U n,U bytes){
    check(n<=maxCmd);
    static constexpr U options[]={0,1,4};
    for(U j=0;j<3;++j){
        U periods=options[(index+j)%3],copied;
        auto a=Timer::now();
        write(buf,original,n,periods,copied);
        auto b=Timer::now();
        bool ok=read(buf.data(),buf.size(),restored,n);
        auto c=Timer::now();
        check(ok && std::equal(original,original+n,restored));
        check(!read(buf.data(),buf.size()-1,restored,n));
        printf("%u,%u,%u,%u,%u,%u,%zu,%u,%lld,%lld\n",group,frame,index,periods,n,
            bytes,buf.size(),copied,std::chrono::duration_cast<std::chrono::nanoseconds>(b-a).count(),
            std::chrono::duration_cast<std::chrono::nanoseconds>(c-b).count());
    }
    ++index;
}
}
