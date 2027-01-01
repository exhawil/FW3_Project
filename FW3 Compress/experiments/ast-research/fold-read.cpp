// Partition bytes made before inverse transforms. Parse a second time
// with the independent table reader after the actual DLL restore.
#include "cmd-window.hpp"
#ifdef ROUTE_LEDGER
#include "phrase.hpp"
#endif
using namespace streamlab;
#ifdef DUET_RUNS
#include "duet-runs.hpp"
#endif
static Windows independent;
static Cmd work[maxCmd+1];
#ifdef PULSE_TEST
#include "pulse-test.hpp"
#endif
#ifdef JOINT_BILL
#include "joint-bill.hpp"
#endif
struct Volume{
#ifdef ROUTE_LEDGER
    static constexpr U book=238;
#elif defined(CMD_LADDER)
    static constexpr U book=236;
#else
    static constexpr U book=232;
#endif
    W direct=0,copy=0,literal=0,sparse=0,other=0,commands=0;
    void parse(Input data,size_t n){
        U type=take(data,10+(data[0]==243?(n+131071)/131072:0)).back();
        if(type==139){
            U records=U(peek(take(data,3),3));
            for(U j=0;j<records;++j){
                auto desc=take(data,9);
                U len=U(peek(desc,3));take(data,len);direct+=len;
                U match=U(peek(desc.subspan(3),3));
                check(match && peek(desc.subspan(6),3)<direct+sparse);sparse+=match;
            }
            direct+=data.size();return;
        }
        check(type==175 || type==book || type==book+1);
        if(type==book){
#ifdef ROUTE_LEDGER
            check(data.size()>=136);
            U bytes=136+std::popcount(peek(data.last(8),4))+std::popcount(peek(data.last(4),4));
            check(data.size()>=bytes && phrase::Book::open(reader,data.last(bytes).data(),bytes));
            data=data.first(data.size()-bytes);
#else
            check(data.size()>=128);
            reader.open(data.last(128).data());data=data.first(data.size()-128);
#endif
        }
        size_t h=0,crc=0;
        std::unique_ptr<void,decltype(&endBudget)> state(beginBudget(data.data(),data.size(),&h,&crc),endBudget);
        check(state && !crc);take(data,h);
        for(bool last=false;!last;){
            U code=U(peek(take(data,3),3)),kind=(code>>1)&3;
            last=code&1;check(kind<3);
            auto body=take(data,kind==1?1:code>>3);
            if(kind==0){direct+=body.size();continue;}
            if(kind==1){other+=code>>3;continue;}
            size_t ll=0;
            if(type==book && body.size()>=3 && (wide::load24(body.data())&WIDE_MARK)==WIDE_MARK){
#ifdef ROUTE_LEDGER
                static B expanded[wide::phraseSpace];
                auto z=reader.read<4,5>(expanded,ll,body.data(),body.size());
#else
                auto z=reader.read<4>(literals,ll,body.data(),body.size());
#endif
                check(z<body.size());
                if(wide::load24(body.data())&WIDE_RAW)direct+=ll;
                else literal+=ll;
                take(body,z);
            }else{
                U tag=U(peek(body,1)),mode=tag&3,fmt=(tag>>2)&3;
                U head=mode<2?(fmt==1?2:fmt==3?3:1):(fmt<2?3:fmt+2);
                auto field=peek(take(body,head),head);
                ll=mode<2?field>>(head==1?3:4):(field>>4)&((W(1)<<(4*head-2))-1);
                if(!mode)direct+=ll;else other+=ll;
                take(body,mode==0?ll:mode==1?1:field>>(head*4+2));
            }
            if(type==175){
                BudgetBlock b{};
                check(!readBudget(state.get(),body.data(),body.size(),&b,work,maxCmd+1));
                for(U j=0;j<b.count;++j)other+=work[j].match;
            }else{
                W used=0,matched=0;
#ifdef JOINT_BILL
                joint::begin();
#endif
                U count=independent.read<2,false,2>(body.data(),U(body.size()),[&](U j,U gap,U len,U rank){
#ifdef PULSE_TEST
                    check(j<maxCmd);work[j]={gap,len,rank};
#endif
#ifdef JOINT_BILL
                    joint::record(j,gap,len,rank);
#endif
#ifdef DUET_RUNS
                    check(j<maxCmd);
                    runs::original[j]={gap,len,rank};
#endif
                    matched+=len;used+=gap;
                });
                check(count<=maxCmd && used<=ll && ll+matched<=131072);
#ifdef PULSE_TEST
                pulsetest::run(body.data(),U(body.size()),count);
#endif
#ifdef JOINT_BILL
                joint::finish(count,body);
#endif
#ifdef DUET_RUNS
                runs::evaluate(count,U(body.size()));
#endif
                copy+=matched;commands+=count;
            }
        }
        check(data.empty());
    }
};
int wmain(int argc,wchar_t** argv)try{
#ifdef RUNS_HOLD
    check(argc>2);Adapter lib(argv[1]);Context ctx(lib);
#else
    check(argc==3);Adapter lib(argv[2]);Context ctx(lib);
#endif
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(lib.lib,name));check(f);f(4);
    }
    Bytes packet(capacity),out(block);
#ifdef PULSE_TEST
    check(SetProcessAffinityMask(GetCurrentProcess(),1));
    puts("set,frame,part,count,mode,ns,rounds");
#elif defined(JOINT_BILL)
    joint::header();
#elif defined(DUET_RUNS)
    runs::test();
    puts("set,frame,section,periods,count,control,packed,copied,enc,dec");
#else
    puts("set,frame,raw,packed,direct,copy,literal,sparse,other,commands");
#endif
#ifdef RUNS_HOLD
    Bytes input(block);
    for(int file=2;file<argc;++file){
        std::ifstream f(argv[file],std::ios::binary);check(bool(f));
        for(U j=0;;++j){
            f.read(input.data(),block);
            auto n=size_t(f.gcount());
            if(!n){check(f.eof());break;}
            runs::group=file-2;runs::frame=j;runs::index=0;
            auto z=ctx.pack(input.data(),n,packet.data());
            ctx.restore(packet.data(),z,input.data(),out.data(),n);
            auto at=9+(Byte(packet[0])==243?(n+131071)/131072:0);
            check(z>at);
            U tag=Byte(packet[at]);
            Volume v;
            if(tag==238 || tag==239){
                v.parse({(const B*)packet.data(),z},n);
                check(v.direct+v.copy+v.literal+v.sparse+v.other==n);
            }
            printf("%u,%u,%u,99,%llu,%zu,%zu,%u,0,0\n",runs::group,j,runs::index,v.commands,n,z,tag);
        }
    }
#else
    visitFrames(argv[1],[&](const char* name,U j,char* p,size_t n){
#ifdef PULSE_TEST
        if(name[1]>'2')return;
        pulsetest::s=name[1]-'0';pulsetest::i=j;pulsetest::section=0;
#endif
#ifdef JOINT_BILL
        joint::group=name[1]-'0';joint::frame=j;joint::part=0;
#endif
#ifdef DUET_RUNS
        runs::group=name[1]-'0';runs::frame=j;runs::index=0;
#endif
        auto z=ctx.pack(p,n,packet.data());
        ctx.restore(packet.data(),z,p,out.data(),n);
        Volume v;v.parse({(const B*)packet.data(),z},n);
        check(v.direct+v.copy+v.literal+v.sparse+v.other==n);
#if defined(JOINT_BILL)
        joint::endFrame(n,z,v.commands);
#elif !defined(DUET_RUNS) && !defined(PULSE_TEST)
        printf("%c,%u,%zu,%zu,%llu,%llu,%llu,%llu,%llu,%llu\n",name[1],j,n,z,
            v.direct,v.copy,v.literal,v.sparse,v.other,v.commands);
#endif
    });
#endif
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
