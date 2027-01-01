#define CMD_ALL_ACTIVE
#include "core-queue.hpp"
#include "balance-cost.hpp"
#ifdef BALANCE_ORDER
#include "balance-order.hpp"
#ifdef BALANCE_FILES
#include <random>
#endif
#endif
#ifdef BALANCE_WALK
#include "balance-walk.hpp"
#endif
using Fn=void(*)(unsigned);
static Fn enable,kernel;
static void setup(unsigned){enable(4);kernel(4);}
static void loadSet(Batch& data,const fs::path& dir){
    size_t pos=0;
    for(unsigned j=0;j<1000;++j){
        char name[32];std::snprintf(name,sizeof name,"%04u.bin",j);
        std::ifstream f(dir/name,std::ios::binary|std::ios::ate);
        check(bool(f));size_t n=size_t(f.tellg());f.seekg(0);
        check(n<=data.input.size()-pos && f.read(data.input.data()+pos,n));pos+=n;
    }
    check(pos==data.input.size());
}
static void measure(Cores& cpu,Adapter& a,Batch& data,const char* name,unsigned threads=20){
    Context ref(a);setup(0);
    for(size_t i=0;i<data.count;++i){
        auto dst=data.packed.data()+i*capacity;
        auto n=data.len(i);
        auto src=data.input.data()+i*block;
        auto z=data.ticks[i].bytes=ref.pack(src,n,dst);
        ref.restore(dst,z,src,data.decoded.data()+i*block,n);
        auto h=balance::Hints::read({(const Byte*)dst,z},n);
#ifdef BALANCE_ORDER
        auto p=balance::Packet((const Byte*)dst,z);
        printf("weight,%s,%zu,%u,%llu,%llu,%llu\n",name,i,h.tag,
               balance::score(p,n,1),balance::score(p,n,2),balance::score(p,n,3));
#elif !defined(BALANCE_WALK)
        printf("info,%s,%zu,%u,%u,%u\n",name,i,h.tag,h.tiles,h.records);
#else
        for(unsigned pass=0;pass<5;++pass)for(unsigned j=0;j<2;++j){
            unsigned mode=unsigned((j+pass+i)%2);
            auto packet=balance::Packet((const Byte*)dst,z);
            balance::Census c{};
            auto start=Clock::now();
            bool ok=mode?c.walk<true>(packet,n,h.tag):c.walk<false>(packet,n,h.tag);
            auto stop=Clock::now();
            check(ok);
            printf("%c,%zu,%zu,%zu,%u,%u,%u,%u,%u,%u,%u,%u,%.6f\n",name[1],i,n,z,h.tag,h.tiles,h.records,
                pass,mode,c.commands,c.tokens,c.parts,ms(stop-start));
        }
#endif
    }
    data.verify(true);
#ifdef BALANCE_WALK
    return;
#endif
#ifdef BALANCE_ORDER
#ifdef BALANCE_POOL
    balance::TailOrder tail;
#endif
    Queue q(cpu,a,a,data,threads);q.baselineId=1765;q.selectCodec=setup;q.restoreOnly=true;
    std::vector<unsigned> cpus(threads,threads==1?cpu.p.front():64);
    balance::Order plan;
    plan.workers=cpus.size();
    auto schedule=[&](Batch& b,bool,unsigned mode){
#ifdef BALANCE_POOL
        q.tail=mode==3?&tail:nullptr;
        if(q.tail){
            tail.prepare(b.count,threads,[&](size_t i){
                return balance::Packet((const Byte*)b.packed.data()+capacity*i,b.ticks[i].bytes);
            },[&](size_t i){return b.len(i);});
            return;
        }
#endif
        plan.plan(b.order,mode,[&](size_t i){
            return balance::Packet((const Byte*)b.packed.data()+capacity*i,b.ticks[i].bytes);
        },[&](size_t i){return b.len(i);});
    };
    for(int t=-1;t<12;++t)for(unsigned j=0;j<4;++j){
        constexpr unsigned order[]={0,1,3,2};
        unsigned mode=(order[j]+std::max(t,0))%4;
        q.run(name,t,mode,0,false,cpus,schedule);
#ifdef BALANCE_POOL
        if(q.tail)for(size_t i=0;i<data.count;++i)data.order[i]=tail[i];
#endif
        if(t<0){
            printf("order,%s,%u",name,mode);
            for(auto v:data.order)printf(",%zu",v);
            puts("");
        }
        auto perm=data.order;
        std::sort(perm.begin(),perm.end());
        for(size_t i=0;i<perm.size();++i)check(perm[i]==i);
    }
#else
    for(unsigned width:{1,20}){
        Queue q(cpu,a,a,data,width);
        q.baselineId=1765;q.selectCodec=setup;q.restoreOnly=true;
        auto cpus=std::vector<unsigned>(width,width==1?cpu.p.front():64);
        for(int t=-1;t<7;++t)q.run(name,t,width,0,false,cpus,fifo);
    }
#endif
    data.verify(true);
}
int wmain(int argc,wchar_t** argv)try{
    Cores cpu;check(argc==3 && cpu.all.size()==20);
    Adapter a(argv[2]);
    enable=Fn(GetProcAddress(a.lib,"setDuo"));kernel=Fn(GetProcAddress(a.lib,"setDuoKernel"));
    check(enable && kernel);
#ifdef BALANCE_WALK
    check(SetProcessAffinityMask(GetCurrentProcess(),1));
    puts("set,frame,raw,packed,method,tiles,records,pass,mode,cmd,tokens,parts,ms");
#else
    Queue::header();
#endif
#ifndef BALANCE_FILES
    for(auto group:{"01-easy","02-medium","03-hard","04-random"}){
        Batch data(610000000);loadSet(data,fs::path(argv[1])/group);
        measure(cpu,a,data,group);
    }
#ifdef BALANCE_ORDER
#ifdef BALANCE_GATE
    const char* groups[]={"01-easy","02-medium","03-hard","04-random"};
    for(unsigned count:{23u,39u,57u,77u,89u,120u}){
        Batch sweep(count*block);
        for(auto mix:{"012","123","0123","01"}){
            auto len=std::strlen(mix);
            std::array<unsigned,4> file{};
            std::array<std::ifstream,4> input;
            for(unsigned i=0;i<count;++i){
                auto g=mix[i%len]-'0';
                auto dst=sweep.input.data()+i*block;
                for(size_t left=block;left;){
                    auto& f=input[g];
                    if(!f.is_open() || f.eof()){
                        char name[32];std::snprintf(name,sizeof name,"%04u.bin",++file[g]);
                        f=std::ifstream(fs::path(argv[1])/groups[g]/name,std::ios::binary);
                        check(bool(f));
                    }
                    f.read(dst,left);check(f.good() || f.eof());
                    left-=f.gcount();dst+=f.gcount();
                }
            }
            for(auto& p:sweep.reference)p.clear();
            measure(cpu,a,sweep,(std::to_string(count)+"-"+mix).c_str());
        }
    }
#else
    {Batch mixed(argv[1],51*block,true);measure(cpu,a,mixed,"mixed");}
    for(auto count:{39u,57u,146u}){
        Batch b(count*block);
        const char* groups[]={"01-easy","02-medium","03-hard","04-random"};
        for(size_t i=0;i<count;++i){
            std::ifstream f(fs::path(argv[1])/groups[i%4]/"0000.bin",std::ios::binary);
            check(bool(f.seekg((i/4)*block).read(b.input.data()+i*block,block)));
        }
        measure(cpu,a,b,("cycle"+std::to_string(count)).c_str());
    }
#endif
#endif
#else
    std::array<Bytes,3> streams;
    std::ifstream files(argv[1]);check(bool(files));
    std::string line;
    while(std::getline(files,line)){
        check(line.size()>2 && line[0]>='0' && line[0]<='2' && line[1]==' ');
        auto& bytes=streams[line[0]-'0'];
        fs::path path(std::u8string((const char8_t*)line.data()+2,line.size()-2));
        std::ifstream f(path,std::ios::binary|std::ios::ate);
        check(bool(f));
        size_t n=size_t(f.tellg()),off=bytes.size();
        check(n<=40u*1024*1024 && n+off<=160u*1024*1024);
        bytes.resize(off+n);check(bool(f.seekg(0).read(bytes.data()+off,n)));
    }
    size_t frames=30;
    for(auto& v:streams)frames=std::min(frames,v.size()/block);
    check(frames>=8);
    Batch b(3*frames*block);
    std::vector<size_t> order(b.count);
    std::vector<Bytes> refs(b.count);
    for(auto label:{"files-group","files-cycle","files-random"}){
        std::iota(order.begin(),order.end(),0);
        if(std::string_view(label)=="files-cycle")
            for(size_t i=0;i<b.count;++i)order[i]=(i%3)*frames+i/3;
        if(std::string_view(label)=="files-random"){
            std::mt19937 rng(1797);
            for(size_t i=b.count;i>1;--i)std::swap(order[i-1],order[rng()%i]);
        }
        for(size_t i=0;i<b.count;++i){
            auto k=order[i];
            std::memcpy(b.input.data()+i*block,streams[k/frames].data()+block*(k%frames),block);
            b.reference[i].clear();
        }
#ifdef BALANCE_POOL
        if(std::string_view(label)=="files-random"){
            for(unsigned width:{1u,4u,8u,12u,16u,20u}){
                measure(cpu,a,b,("w"+std::to_string(width)).c_str(),width);
            }
        }else measure(cpu,a,b,label);
#else
        measure(cpu,a,b,label);
#endif
        for(size_t i=0;i<b.count;++i){
            auto& r=refs[order[i]];
            if(r.empty())r=b.reference[i];
            else check(r==b.reference[i]);
        }
    }
#endif
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
