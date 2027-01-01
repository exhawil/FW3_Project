#include "core-queue.hpp"
using Fn=void(*)(unsigned);
struct Selector{Fn enable,mode;};
static Selector setup[3];
#ifdef CMD_COMPARE
#ifdef CMD_PRIOR
constexpr unsigned priorEngine=CMD_PRIOR,newEngine=CMD_COMPARE;
#else
constexpr unsigned priorEngine=1521,newEngine=CMD_COMPARE;
#endif
#else
constexpr unsigned priorEngine=1518,newEngine=1521;
#endif
static void selectEngine(unsigned id){
#ifdef SCOUT_HYBRID
    for(auto s:setup)if(s.enable){s.enable(4);s.mode(4);}
#else
    auto s=setup[id==0?0:id==priorEngine?1:2];s.enable(4);s.mode(4);
#endif
}
int wmain(int argc,wchar_t** argv)try{
#if defined(PHRASE_TWO) || defined(PIN_DUAL)
    check(argc==4);
    Adapter first(argv[2]),second(argv[3]);
    unsigned i=0;
    for(auto ptr:{&first,&second}){
#else
    check(argc==5);
    Adapter first(argv[2]),second(argv[3]),third(argv[4]);
    unsigned i=0;
    for(auto ptr:{&first,&second,&third}){
#endif
        auto& s=setup[i++];
        s.enable=Fn(GetProcAddress(ptr->lib,"setDuo"));s.mode=Fn(GetProcAddress(ptr->lib,"setDuoKernel"));
        check(s.enable && s.mode);
    }
    Cores cpu;check(cpu.all.size()==20);
    for(auto group:{"01-easy","02-medium"}){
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
        std::vector<Bytes> refs[3];for(auto& v:refs)v.resize(data.count);
        for(unsigned width:{1,20}){
#ifdef SCOUT_NULL
            if(width!=20)continue;
#endif
#ifdef PIN_DUAL
            Queue q(cpu,first,second,data,width,nullptr,newEngine);
            q.lane=reinterpret_cast<decltype(q.lane)>(GetProcAddress(second.lib,"selectLane"));
            check(q.lane && first.lib!=second.lib);
#elif defined(PHRASE_TWO)
            Queue q(cpu,first,second,data,width);
#else
            Queue q(cpu,first,second,data,width,&third,newEngine);
#endif
#ifdef CMD_CONTROL
            q.baselineId=CMD_CONTROL;
#elif defined(JOIN_TEXT_BATCH)
            q.baselineId=1543;
#else
            q.baselineId=1489;
#endif
            q.selectCodec=selectEngine;
            std::vector<unsigned> place(width,width==1?cpu.p.front():64);
#ifdef SCOUT_HYBRID
            check(width==20 && cpu.p.size()==6 && cpu.e.size()==8 && cpu.s.size()==6);
            place=cpu.all;
#endif
            unsigned ids[]={0,priorEngine,newEngine};
#if defined(SCOUT_NULL)
            constexpr int perms[6][3]={{0,1,2},{1,2,0},{2,0,1},{2,1,0},{0,2,1},{1,0,2}};
#ifndef PIN_DUAL
            check(first.lib!=second.lib && first.lib!=third.lib && second.lib!=third.lib);
#endif
            for(int t=-1;t<12;++t)for(int j=0;j<3;++j){
                int m=perms[t<0?0:t<6?t:11-t][j];
#elif defined(PHRASE_TWO)
            for(int t=-1;t<(width==1?4:6);++t)for(int j=0;j<2;++j){
                int m=(j+std::max(t,0))%2;
#else
            for(int t=-1;t<(width==1?3:6);++t)for(int j=0;j<3;++j){
                int m=(j+std::max(t,0))%3;
#endif
                refs[m].swap(data.reference);
                q.run(width==1?"single":"parallel",t,m,ids[m],false,place,fifo);
                refs[m].swap(data.reference);
            }
        }
#ifdef PIN_DUAL
        check(refs[0]==refs[1] && refs[1]==refs[2]);
        selectEngine(0);
        Context read(second);
        Bytes out(block);
        for(size_t j=0;j<data.count;++j){
            auto& packet=refs[0][j];
            read.restore(packet.data(),packet.size(),data.input.data()+block*j,out.data(),data.len(j));
        }
#elif !defined(PHRASE_TWO)
        selectEngine(priorEngine);selectEngine(newEngine);
#ifdef FOLD_BATCH
        check(refs[1]==refs[2]);
        selectEngine(0);
        Context old(first);
#elif defined(JOIN_TEXT_BATCH) || defined(CMD_CONTROL)
        check(refs[0]==refs[1]);
#endif
        Context c(second),d(third);Bytes out(block);
        for(size_t j=0;j<data.count;++j){
            auto p=data.input.data()+block*j;auto n=data.len(j);
            auto& a=refs[1][j];auto& b=refs[2][j];
#ifdef FOLD_BATCH
            auto& z=refs[0][j];
            auto at=9+(uint8_t(z[0])==243?(n+131071)/131072:0);
            check(z.size()>at && a.size()>at && a[0]==z[0]);
#ifdef PHRASE_BATCH
            constexpr unsigned oldTag=236,step=2;
#elif defined(LADDER_BATCH)
            constexpr unsigned oldTag=234,step=2;
#elif defined(TIER_BATCH)
            constexpr unsigned oldTag=232,step=2;
#else
            constexpr unsigned oldTag=224,step=8;
#endif
            if(uint8_t(z[at])==oldTag || uint8_t(z[at])==oldTag+1){
                check(uint8_t(a[at])==uint8_t(z[at])+step);
                check(!first.decode(a.data(),a.size(),out.data(),n,&old.opt));
                check(!second.decode(z.data(),z.size(),out.data(),n,&c.opt));
                check(!third.decode(z.data(),z.size(),out.data(),n,&d.opt));
            }else check(z==a);
#endif
#if defined(CMD_PEAK) || defined(CMD_ECHO)
            auto at=9+(uint8_t(a[0])==243?(n+131071)/131072:0);
            check(a.size()>at && b.size()>at && a[0]==b[0]);
            if(uint8_t(a[at])==224 || uint8_t(a[at])==225){
#ifdef CMD_ECHO_GATE
                check(uint8_t(b[at])==uint8_t(a[at])+6);
#elif defined(CMD_ECHO)
                check(uint8_t(b[at])==uint8_t(a[at])+4);
#else
                check(uint8_t(b[at])==uint8_t(a[at])+2);
#endif
                check(!second.decode(b.data(),b.size(),out.data(),n,&c.opt));
                check(!third.decode(a.data(),a.size(),out.data(),n,&d.opt));
                continue;
            }
#endif
#ifdef JOIN_TEXT_BATCH
            // Independent searches can emit different valid sequences
            // at equal length. Cross-decode both streams unconditionally.
#elif !defined(CMD_COMPARE)
            if(a.size()==b.size())
                check(a==b);
#else
            check(a==b);
#endif
            c.restore(b.data(),b.size(),p,out.data(),n);
            d.restore(a.data(),a.size(),p,out.data(),n);
        }
#endif
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
