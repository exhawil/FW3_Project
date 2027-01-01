#pragma once
// Included inside namespace wide. Parent i consumes two children.
// Only the queue split at the first parent of each depth is needed.
// The leaf queue wins ties. Cut positions preserve that decision.
template<U rule>
static bool levels(const U* keys,U n,U* count,U& total){
    U leaves[alpha+2],inner[alpha+1],cut[alpha];
    for(U i=0;i<n;++i)leaves[i]=keys[i]>>9;
    leaves[n]=leaves[n+1]=~0u;
    U a=0,b=0,i=0;
    if constexpr(rule==1){
        for(;i<n-1 && a<n;++i){
            cut[i]=b;
            auto pull=[&](){
                if(b==i || leaves[a]<=inner[b])return leaves[a++];
                return inner[b++];
            };
            U first=pull();inner[i]=first+pull();
        }
    }else{
        inner[0]=leaves[0]+leaves[1];cut[0]=0;a=2;i=1;
        while(i<n-1 && a<n){
            cut[i]=b;
            if constexpr(rule==2){
                inner[i]=~0u;
                auto pull=[&](){
                    U x=leaves[a],y=inner[b];a+=x<=y;b+=y<x;
                    return std::min(x,y);
                };
                U first=pull();inner[i]=first+pull();
            }else if constexpr(rule==3){
                inner[i]=~0u;
                U x=leaves[a],y=inner[b],xx=leaves[a+1],yy=inner[b+1];
                U l=xx<=y,r=yy<x;
                if(l)inner[i]=x+xx;
                else if(r)inner[i]=y+yy;
                else inner[i]=x+y;
                a+=1+l-r;b+=1+r-l;
            }else{
                if(leaves[a+1]<=inner[b]){
                    inner[i]=leaves[a]+leaves[a+1];a+=2;
                    if constexpr(rule==5){
                        while(leaves[a+1]<=inner[b]){
                            ++i;cut[i]=b;inner[i]=leaves[a]+leaves[a+1];a+=2;
                        }
                    }
                }else if(b+1<i && inner[b+1]<leaves[a]){
                    inner[i]=inner[b]+inner[b+1];b+=2;
                    if constexpr(rule==5){
                        while(b+1<i+1 && inner[b+1]<leaves[a]){
                            ++i;cut[i]=b;inner[i]=inner[b]+inner[b+1];b+=2;
                        }
                    }
                }else{
                    inner[i]=leaves[a++]+inner[b++];
                }
            }
            ++i;
        }
    }
    U first=n-2,parents=1;
    for(U depth=1;parents;++depth){
        U begin=first<i?cut[first]:2*first-n;
        if(begin>first || first-begin>2*parents)return false;
        U nodes=first-begin;
        U num=2*parents-nodes,len=std::min(width,depth);
        count[len]+=num;total+=num*(slots>>len);
        parents=nodes;first=begin;
    }
    return true;
}
