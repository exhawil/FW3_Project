#include <array>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
using U=unsigned;
using Vec=std::array<int,53>;
struct Record{uint16_t n,f[53];};
static_assert(sizeof(Record)==108);
void check(bool x){if(!x)std::abort();}
double bits[257];
struct Cost{double payload=0,header=0;};
struct Scores {
    double net=0,payload=0,head=0;
    int tables=0,wins=0,loss=0;
    void add(Cost base,Cost other){
        auto y=base.payload-other.payload;
        auto h=base.header-other.header;
        net+=y+h;payload+=y;head+=h;
        ++tables;wins+=(y+h>1e-7);loss+=(y+h< -1e-7);
    }
};
struct Model {
    int n,t=0,peak=0;
    Vec a{};
    Model(const Record& r):n(r.n){
        check(n>0 && n<=53);
        for(int i=0;i<n;++i){
            a[i]=r.f[i];t+=a[i];
            if(a[i]>a[peak])peak=i;
        }
        if(!t)a[0]=t=1;
        check(t<=43690);
    }
    int desc(const Vec& f,int i)const{
        if(i<=0 || i>=n)return 0;
        int k=i+1<n?std::bit_width(U(f[i+1]+1))-1:0;
        return 2*std::bit_width(U(f[i]+(1<<k)))-1-k;
    }
    Cost price(const Vec& f)const{
        Cost c;int tot=0;
        for(int i=0;i<n;++i){
            check((a[i]==0)==(f[i]==0) && f[i]>=0 && f[i]<=256);
            c.payload+=a[i]*(8-bits[f[i]]);c.header+=desc(f,i);tot+=f[i];
        }
        check(tot==256);
        return c;
    }
    Vec fit(int mode)const{
        Vec f{};
        auto scale=[&](int m,int total){
            int sum=0;
            for(int i=0;i<n;++i){
                f[i]=std::max(int(a[i]>0),(m*a[i]+total/2)/total);
                sum+=f[i];
            }
            return sum;
        };
        int sum=scale(256,t);
        if(mode==1 || mode==2){
            int tiny=0,spent=0;
            for(int i=0;i<n;++i)if(a[i] && a[i]*512<(mode==1?2:3)*t){++tiny;spent+=a[i];}
            sum=scale(256-tiny,t-spent);
        }
        if(mode==3 && sum>256)sum=scale(512-sum,t);
        if(mode==4 || mode==5){
            while(sum!=256){
                int k=-1,delta=sum>256?-1:1;
                double best=-1e90;
                for(int i=0;i<n;++i)if(f[i]>0 && f[i]+delta>0 && f[i]+delta<=256){
                    double win=a[i]*(bits[f[i]+delta]-bits[f[i]]);
                    if(mode==5){
                        win+=desc(f,i-1)+desc(f,i); f[i]+=delta;
                        win-=desc(f,i-1)+desc(f,i); f[i]-=delta;
                    }
                    if(win>best)k=i,best=win;
                }
                check(k>=0); f[k]+=delta;sum+=delta;
            }
        }
        if(sum<256)f[peak]+=256-sum;
        int k=peak;
        while(sum>256){
            int take=std::min(sum-256,f[k]-1);
            f[k]-=take;sum-=take;
            if(sum>256)k=int(std::max_element(f.begin(),f.begin()+n)-f.begin());
        }
        if(mode>=6)for(int step=0;step<16;++step){
            int src=0,dst=0;double high=1e-7;
            for(int i=0;i<n;++i)if(f[i]>1){
                double take=a[i]*(bits[f[i]-1]-bits[f[i]]);
                if(mode==7)take+=desc(f,i)+desc(f,i-1);
                --f[i];
                if(mode==7)take-=desc(f,i)+desc(f,i-1);
                for(int j=0;j<n;++j)if(i!=j && f[j]){
                    double win=take+a[j]*(bits[f[j]+1]-bits[f[j]]);
                    if(mode==7){
                        win+=desc(f,j)+desc(f,j-1);++f[j];
                        win-=desc(f,j)+desc(f,j-1);--f[j];
                    }
                    if(win>high)src=i,dst=j,high=win;
                }
                ++f[i];
            }
            if(src==dst)break;
            --f[src];++f[dst];
        }
        return f;
    }
};
int main(int argc,char** argv){
    check(argc==2);
    for(U j=1;j<=256;++j)bits[j]=std::log2(double(j));
    auto file=std::fopen(argv[1],"rb");check(file);
    Record row;int count=0;
    Scores data[8][8]{};
    while(std::fread(&row,sizeof(row),1,file)){
        auto m=Model(row);
        auto base=m.price(m.fit(0));
        for(int j=1;j<=7;++j){
            auto c=m.price(m.fit(j));
            data[j][count%7].add(base,c);data[j][7].add(base,c);
        }
        ++count;
    }
    check(count && count%7==0 && !std::ferror(file) && std::ftell(file)==sizeof(row)*count);
    std::fclose(file);
    puts("mode,table,tables,wins,losses,payload_saved,header_saved,net_saved");
    for(int j=1;j<=7;++j)for(int k=0;k<8;++k){
        auto& d=data[j][k];
        std::printf("%d,%d,%d,%d,%d,%.2f,%.2f,%.2f\n",j,k,d.tables,d.wins,d.loss,d.payload/8,d.head/8,d.net/8);
    }
}
