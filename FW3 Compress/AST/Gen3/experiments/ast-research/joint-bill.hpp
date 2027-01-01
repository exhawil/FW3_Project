#pragma once
// Extract actual commands from each private section using the separate
// reader, then reproduce every bit including headers and final states.
namespace joint {
using Shape=tier::Layout<10>;
static U group,frame,part;
static History h;
static Weave<2,false> model;
static B dst[maxWire+8];
static Entry tmp[maxCmd+1];
#ifdef CHANNEL_AUDIT
}
#include "channel.hpp"
namespace joint {
static void classify(U n){
    struct Counts{U count[42];} freq[4]{};
    U totals[4]{};
    for(U i=0;i<n;++i){
        U g=std::min(3u,U(tmp[i].l));++freq[g].count[tmp[i].m];++totals[g];
    }
    auto [z,a,b,c]=totals;
    printf("%u,%u,%u,%u,%u,%u,%u,%u,%d,%d,%d,%d\n",group,frame,part++,n,z,a,b,c,
        channel::gain<4>(freq,a,b,c),channel::gain<8>(freq,a,b,c),
        channel::gain<16>(freq,a,b,c),channel::gain<42>(freq,a,b,c));
}
#endif
#ifdef JOINT_SCREEN
}
#include "joint-screen.hpp"
namespace joint {
#endif
static U counts[2][6][6][4]{};
static void begin(){h=History{};}
static void record(U j,U gap,U len,U rank){
    check(j<maxCmd && len>=3 && rank);
    U dist=h.resolve(rank);
    check(dist && h.rank(dist)==rank);
    work[j]={gap,len,dist};
    if(rank>2)h.c=h.b;
    if(rank>1)h.b=h.a;
    h.a=dist;
    if(group<=2)++counts[group-1][std::min(gap,5u)][std::min(len-3,5u)][std::min(rank-1,3u)];
}
static U head(const State<8,4>& t,U n){
    U bits=0;
    for(U i=1;i<n;++i){
        U k=i+1<n?std::bit_width(t.count[i+1]+1)-1:0;
        bits+=2*std::bit_width(t.count[i]+(1u<<k))-1-k;
    }
    return bits;
}
static void header(){
#ifdef CHANNEL_AUDIT
    puts("set,frame,part,n,zero,one,two,more,g4,g8,g16,g42");
#elif defined(JOINT_SCREEN)
    puts("set,frame,part,mode,n,control,bytes");
#else
    puts("set,frame,part,n,bytes,gapHead,gapAns,gapExtra,matchHead,matchAns,matchExtra,distHead,distAns,distExtra,fixed");
#endif
}
static void finish(U n,Input src){
    U size=model.write<0,516,3,0,10>(dst,tmp,work,n);
    check(size==src.size() && !memcmp(src.data(),dst,size));
#ifdef CHANNEL_AUDIT
    return classify(n);
#elif defined(JOINT_SCREEN)
    return screen::run(n,src);
#endif
    U b[10]{};
    if(n){
        b[0]=head(model.ll,Shape::gap.size);
        b[3]=head(model.ml[0],Shape::zero.size)+head(model.ml[1],Shape::positive.size);
        for(auto& t:model.off)b[6]+=head(t,27);
        U z[2][3]={{256,256,256},{256,256,256}};
        for(U j=n;j-->0;){
            auto [raw,l,m,d,width]=tmp[j];
            auto* lane=z[j&1];
            b[1]+=model.ll.push(lane[0],l);
            b[4]+=model.ml[l!=0].push(lane[1],m);
            b[7]+=model.off[std::min(3u,U(l))].push(lane[2],d);
            b[2]+=Shape::gap.bits[l];
            b[5]+=Shape::zero.bits[m];
            b[8]+=width;
        }
        for(U j=0;j<6;++j)check(B(z[j/3][j%3])==dst[2+j]);
        b[9]=64+9-std::bit_width(dst[size-1]);
    }else b[9]=16;
    U total=0;for(auto x:b)total+=x;check(total==8*size);
    printf("%u,%u,%u,%u,%u",group,frame,part++,n,size);
    for(U x:b)printf(",%u",x);
    puts("");
}
static void endFrame(size_t raw,size_t bytes,W n){
#if defined(JOINT_SCREEN) || defined(CHANNEL_AUDIT)
    return;
#endif
    printf("%u,%u,-1,%llu,%zu,%zu,0,0,0,0,0,0,0,0,0\n",group,frame,n,bytes,raw);
    if(frame==145 && group<=2)for(U g=0;g<6;++g)for(U m=0;m<6;++m){
        auto p=counts[group-1][g][m];
        fprintf(stderr,"%u,%u,%u,%u,%u,%u,%u\n",group,g,m+3,p[0],p[1],p[2],p[3]);
    }
}
}
