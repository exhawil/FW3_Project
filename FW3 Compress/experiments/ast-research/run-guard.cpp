#include "adapter.hpp"
#include "run-copy.hpp"
#ifdef RANGE_FAST
#include "range-rank.hpp"
#endif
#include <random>
using namespace streamlab;
struct Guarded{
    B* original;
    B* end;
    explicit Guarded(size_t n){
        original=(B*)VirtualAlloc(nullptr,n+8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
        DWORD x;
        check(original && VirtualProtect(original,4096,PAGE_NOACCESS,&x));
        end=original+4096+n;
        check(VirtualProtect(end,4096,PAGE_NOACCESS,&x));
    }
    ~Guarded(){VirtualFree(original,0,MEM_RELEASE);}
    B* at(bool right,size_t n){return right?end-n:original+4096;}
};
static U valid,invalid;
static Guarded output(262144),literal(131072);
static B gold[262144];
static Cmd command[maxCmd];
static std::mt19937 rng(1541);
static void exercise(U prior,U count,U end,U pad,bool right){
#ifdef GUARD_TRACE
    fprintf(stderr,"prior=%u count=%u end=%u pad=%u right=%u l=%u m=%u r=%u\n",prior,count,end,pad,
            unsigned(right),command[0].literal,command[0].match,command[0].distance);
#endif
    U bytes=0,total=0;
    for(U i=0;i<count;++i){
        bytes+=command[i].literal;total+=command[i].literal+command[i].match;
    }
    U len=bytes+end,logical=total+end,cap=logical+pad;
    check(cap<=131072 && len<=131072 && prior<=131072);
    B* lit=literal.at(right,len);
    B* start=output.at(right,prior+cap);
    B* dst=start+prior;
    for(U j=0;j<prior;++j)gold[j]=start[j]=B(j*71+j/3);
    for(U j=0;j<len;++j)lit[j]=B(5+j*17+j/17);
    U pos=prior,read=0;
    U rep[3]={1,4,8};
    for(U i=0;i<count;++i){
        auto [l,m,r]=command[i];
        for(U j=0;j<l;++j)gold[pos++]=lit[read++];
        U d=r<=3?rep[r-1]:r-3;
        check(d && d<=pos);
        if(r>=3)rep[2]=rep[1];
        if(r>=2)rep[1]=rep[0];
        rep[0]=d;
        for(U j=0;j<m;++j){gold[pos]=gold[pos-d];++pos;}
    }
    while(read<len)gold[pos++]=lit[read++];
    check(pos==prior+logical);
    std::memset(dst,0x81,cap);
    auto run=[&](size_t size,size_t n){
#ifdef RANGE_FAST
        static_assert(!(CMD_EXEC&64));
        return spanrun::Fast<CMD_EXEC>{}.finish(dst,size,prior,lit,n,command,count);
#else
        return runner::execute<CMD_EXEC>(dst,size,prior,lit,n,command,count);
#endif
    };
    check(run(cap,len)==logical && !memcmp(start,gold,pos));++valid;
    if(logical){
        std::memset(dst+logical-1,0x5b,pad+1);
        check(run(logical-1,len)==runner::bad);++invalid;
        for(U i=logical-1;i<cap;++i)check(dst[i]==0x5b);
    }
    if(bytes){
        check(run(cap,bytes-1)==runner::bad);++invalid;
    }
    if(count){
        U save=command[0].distance;
        command[0].distance=prior+command[0].literal+4;
        check(run(cap,len)==runner::bad);++invalid;
        command[0].distance=save;
    }
}
int main()try{
#ifdef GUARD_TRACE
    command[0]={0,3,6};
    exercise(3,1,15,47,true);
    return 0;
#endif
    for(bool side:{false,true}){
        exercise(0,0,0,0,side);exercise(0,0,131072,0,side);
        for(U m:{3u,4u,7u,8u,15u,16u,17u,31u,32u,33u,47u,48u,49u,63u,64u,65u,129u}){
            for(U d=1;d<=66;++d)for(U l:{0u,1u,15u,16u,17u,32u,33u,64u}){
                command[0]={l,m,d+3};
                for(U end:{0u,14u,15u,16u,47u,48u})
                    for(U pad:{0u,1u,31u,46u,47u,48u})
                        exercise(d>l?d-l:0,1,end,pad,side);
            }
        }
        command[0]={0,131072,4};exercise(1,1,0,0,side);
        command[0]={131069,3,4};exercise(0,1,0,0,side);
        for(U j=0;j<maxCmd;++j)command[j]={0,3,1+j%3};
        exercise(8,maxCmd,2,0,side);
        for(U t=0;t<4096;++t){
            U count=1+rng()%128,prior=8+rng()%300,available=prior;
            for(U i=0;i<count;++i){
                U l=rng()%48,m=3+rng()%128,r=rng()%6;
                command[i]={l,m,r<3?r+1:4+rng()%(available+l)};
                available+=l+m;
            }
            exercise(prior,count,rng()%50,rng()%50,side);
        }
    }
    puts("mode,valid,invalid");
    printf("%u,%u,%u\n",CMD_EXEC,valid,invalid);return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
