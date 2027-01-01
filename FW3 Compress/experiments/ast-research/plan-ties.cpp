// Check ties and span reconstruction independently of entropy tables.
#include "duo-wide.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <random>
using namespace wide;
static constexpr int changes[]={-256,-193,-192,-191,-1,0,1,191,192,193,256};
constexpr U radix=U(std::size(changes)),maxGroups=limit/64;
static uint16_t stream[limit];
static U score[alpha],bytes[maxGroups],bits[maxGroups],mask[maxGroups];
static B path[maxGroups];
static Range spans[maxGroups/2];
static void require(bool ok){if(!ok)std::abort();}
static void append(U g,U k){
    int d=changes[k];
    U n=64+((-d)&3);
    U b=U((31*int(n)-d)/4);
    bytes[g]=n;bits[g]=b;
    // IDs encode 1/2-byte symbols with any permitted bit length.
    for(U i=0;i<64;++i)stream[g*64+i]=uint16_t((i<n-64?16:0)+b/64+(i<b%64));
}
template<U k>void compare(U groups){
    U raw=0,b=0,n=forwardRanges<k>(score,stream,groups,spans,raw,b),j=0,r=0,x=0,p=0;
    for(U i=0;i<groups;++i){
        if(j<n && spans[j].last==i){require(spans[j].to==p);++j;}
        if(j<n && spans[j].first==i)require(spans[j].from==p && spans[j].last>i);
        require((j<n && spans[j].first<=i)==bool(mask[i]));
        p+=bytes[i];if(mask[i]){r+=bytes[i];x+=bits[i];}
    }
    if(j<n){require(spans[j].last==groups && spans[j].to==p);++j;}
    require(r==raw && b==x && j==n);
}
static void run(U groups){
    int c=0,r=100000000;
    for(U i=0;i<groups;++i){
        path[i]=B((r<c)|((r<=c+192)<<1));
        int a=std::min(c,r)+4*bits[i],b=std::min(c+192,r)+31*bytes[i];
        c=a;r=b;
    }
    U s=r<c;
    for(U i=groups;i-->0;){mask[i]=s;s=(path[i]>>s)&1;}
    if(groups<=5){
        // Enumerate every possible assignment, including tied optima.
        int best=100000000;
        for(U m=0;m<(1u<<groups);++m){
            int cost=0;
            for(U i=0;i<groups;++i)cost+=(m&(1u<<i))?31*bytes[i]+(!i || !(m&(1u<<(i-1)))?192:0):4*bits[i];
            best=std::min(best,cost);
        }
        require(best==std::min(c,r));
    }
    compare<0>(groups);compare<1>(groups);compare<2>(groups);
    compare<3>(groups);compare<4>(groups);compare<5>(groups);
}
int main(){
    for(U j=0;j<32;++j)score[j]=((1+(j>>4))<<16)|(j&15);
    U cases=0;
    for(U len=0,count=1;len<=5;++len,count*=radix)for(U j=0;j<count;++j){
        U z=j;for(U g=0;g<len;++g){append(g,z%radix);z/=radix;}
        run(len);++cases;
    }
    std::mt19937 random(1969);
    for(U j=0;j<260;++j){
        U n=j<4?maxGroups:1+random()%maxGroups;
        for(U g=0;g<n;++g)append(g,j==0?0:j==1?5:j==2?10:j==3?(g%2?10:0):random()%radix);
        run(n);
    }
    printf("methods,exhaustive,large,capacity\n6,%u,260,%u\n",cases,maxGroups);
}
