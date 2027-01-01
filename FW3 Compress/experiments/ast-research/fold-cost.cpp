#include "cmd-state.hpp"
using namespace streamlab;
struct Event{U l,m,d,r;};
struct Cost{
    W tail=0,header=0;
    double payload=0;
    void weigh(const U* a,U n){
        U slots[53]{},total=0,peak=0,used=0;
        for(U i=0;i<n;++i){total+=a[i];if(a[i]>a[peak])peak=i;}
        if(!total){header+=n+16;return;}
        for(U i=0;i<n;++i)if(a[i]){
            slots[i]=std::max(1u,(a[i]*256+total/2)/total);used+=slots[i];
        }
        if(used<256)slots[peak]+=256-used;
        while(used>256){
            U cut=std::min(used-256,slots[peak]-1);
            slots[peak]-=cut;used-=cut;
            if(used>256)for(U i=0;i<n;++i)if(slots[i]>slots[peak])peak=i;
        }
        for(U i=0;i<n;++i){
            header+=2*std::bit_width(slots[i]+1)-1;
            if(a[i])payload+=a[i]*(8-std::log2(double(slots[i])));
        }
    }
};
static Event events[maxCmd];
static constexpr U count=32;
int wmain(int argc,wchar_t** argv)try{
    puts("set,frame,mode,parts,count,tail,header,model");
    each(argc,argv,[](U s,U i,size_t,size_t,const auto& parts){
        U total=0;Cost est[count]{};
        for(auto& part:parts){
            U n=0;History h;
            for(auto& x:part.cmd){
                U d=x.distance,r=h.rank(d);
                if(r>=3)h.c=h.b;
                if(r>=2)h.b=h.a;
                h.a=d;
                events[n++]={ZSTD_LLcode(x.literal),ZSTD_MLcode(x.match-3),d,r};
            }
            total+=n;if(!n)continue;
            for(U k=0;k<count;++k){
                U off[4][53]{},ml[2][53]{},alphabet=23;
                U align=(k>=12 && k<24)?2+(k-12)%6:0;
                bool split=k==1 || k==3 || k==5 || k==7 || k==9 || k==11 || k>=18 && k<24;
                if(split)++alphabet;
                U low=std::max(align,4u);
                if(align)alphabet+=23-low;
                for(U j=0;j<n;++j){
                    auto [l,m,d,r]=events[j];
                    U g=std::min(3u,l),p=l!=0;
                    if(k>=2 && k<12){
                        constexpr U cuts[][2]={{2,3},{2,5},{2,9},{3,9},{4,16},{3,5}};
                        auto t=cuts[k/2];g=(l!=0)+(l>=t[0])+(l>=t[1]);
                    }
                    if(k>=24 && k<=27){constexpr U gate[]={2,3,5,9};p=l>=gate[k-24];}
                    if(k>=28){constexpr U gate[]={2,4,8,14};g=(l!=0)+2*(m>=gate[k-28]);}
                    U b=std::bit_width(r)-1,sym=b;
                    if(split){
                        sym=r<=3?r-1:b+1;
                        if(r<=3)b=0;
                    }
                    if(align && b>=low && !(d&((1u<<align)-1))){
                        sym=23+split+b-low;b-=align;
                    }
                    ++off[g][sym];++ml[p][m];est[k].tail+=b;
                }
                for(auto& bin:off)est[k].weigh(bin,alphabet);
                for(auto& bin:ml)est[k].weigh(bin,53);
            }
        }
        for(U k=0;k<count;++k)printf("%u,%u,%u,%zu,%u,%llu,%llu,%lld\n",s,i,k,parts.size(),total,est[k].tail,est[k].header,std::llround(est[k].payload));
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
