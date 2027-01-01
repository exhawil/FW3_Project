// One linked encoder, one reader and the same worker context for all policies.
#include "core-queue.hpp"
using Fn=void(*)(unsigned);
#ifdef CLUSTER_TEST
constexpr unsigned ids[]={198100,198101,198113,198118},idBase=198100;
#elif defined(PLAN_TEST)
constexpr unsigned ids[]={19711,19705,19706,19707},idBase=19700;
#else
constexpr unsigned ids[]={19570,19571,19574,19575},idBase=19570;
#endif
static Fn enable,kernel,route;
static void choose(unsigned id){
    enable(4);kernel(4);route(id-idBase);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==5);
    Adapter control(argv[2]),fixed(argv[3]),mixed(argv[4]);
    for(auto lib:{control.lib,fixed.lib,mixed.lib}){
        enable=Fn(GetProcAddress(lib,"setDuo"));kernel=Fn(GetProcAddress(lib,"setDuoKernel"));
        check(enable && kernel);enable(4);kernel(4);
    }
#ifdef CLUSTER_TEST
    route=Fn(GetProcAddress(mixed.lib,"setCluster"));check(route);
    auto prior=Fn(GetProcAddress(fixed.lib,"setLiteral"));check(prior);prior(5);
#else
    route=Fn(GetProcAddress(mixed.lib,"setLiteral"));check(route);
#endif
#ifdef PLAN_TEST
    auto prior=Fn(GetProcAddress(fixed.lib,"setLiteral"));check(prior);prior(5);
#endif
    Context ref(control),plan(fixed),test(mixed);
    Bytes tmp(capacity);
    constexpr unsigned order[4][4]={{0,1,3,2},{1,2,0,3},{2,3,1,0},{3,0,2,1}};
    Cores cpu;check(cpu.all.size()==20);
#ifdef CLUSTER_TEST
    for(auto group:{"03-hard","04-random"}){
#else
    for(auto group:{"01-easy","02-medium"}){
#endif
        printf("group,%s\n",group);Queue::header();
        Batch data(610000000);
        size_t pos=0;
        for(unsigned j=0;j<1000;++j){
            char name[32];std::snprintf(name,sizeof name,"%04u.bin",j);
            std::ifstream f(fs::path(argv[1])/group/name,std::ios::binary|std::ios::ate);
            check(bool(f));size_t n=size_t(f.tellg());f.seekg(0);
            check(n<=data.input.size()-pos && f.read(data.input.data()+pos,n));pos+=n;
        }
        check(pos==data.input.size());
        std::vector<Bytes> refs[4];
        for(unsigned m=0;m<4;++m){
            choose(ids[m]);
            refs[m].resize(data.count);
            for(size_t j=0;j<data.count;++j){
                auto p=data.input.data()+j*block;
                auto n=data.len(j);
                auto z=test.pack(p,n,tmp.data());
                auto& raw=refs[m][j];raw.assign(tmp.begin(),tmp.begin()+z);
                test.restore(raw.data(),z,p,data.decoded.data()+block*j,n);
#if defined(PLAN_TEST) || defined(CLUSTER_TEST)
                if(m==0 || (idBase==19700 && m==1)){
                    auto want=plan.pack(p,n,tmp.data());
                    check(want==z);
#else
                if(m==0 || m==2){
                    auto want=(m?plan:ref).pack(p,n,tmp.data());
                    check(want==z);
                    auto at=9+(static_cast<unsigned char>(tmp[0])==243?(n+131071)/131072:0);
                    check(at<z);
                    if(m==0 && (uint8_t(tmp[at])==238 || uint8_t(tmp[at])==239))
                        tmp[at]=char(uint8_t(tmp[at])+8);
#endif
                    check(!memcmp(tmp.data(),raw.data(),z));
                }
            }
        }
        for(unsigned w:{1,20}){
            Queue q(cpu,mixed,mixed,data,w);q.selectCodec=choose;
            std::vector<unsigned> place(w,w==1?cpu.p.front():64);
            for(int t=-1;t<8;++t){
                for(unsigned m:order[t<0?0:t<4?t:7-t]){
                    data.reference.swap(refs[m]);
                    q.run(w==1?"single":"parallel",t,m,ids[m],false,place,fifo);
                    data.reference.swap(refs[m]);
                }
            }
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
