#include "duo_win.hpp"
#include "route-run.hpp"
#include <barrier>
#include <thread>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <cstdio>
namespace fs=std::filesystem;
using namespace ast3;
using Clock=std::chrono::steady_clock;
using Vec=std::vector<B>;
constexpr size_t stride=room+64;
using Stamp=Clock::time_point;
static double ms(Stamp a,Stamp b){return std::chrono::duration<double,std::milli>(b-a).count();}
struct alignas(64) Stat {
    size_t z=0,skip=0; U type=0,profile=0;
    double probe=0,inner=0,seal=0,move=0,unpack=0,validate=0;
};
struct Measured:RouteBase {
    using RouteBase::RouteBase;
    Stat* rec=nullptr;
    size_t pack(View x,Out y,Out writable={},bool defer=false,Out predicted={},const B** landed=nullptr){
        auto a=Clock::now();
        size_t z=RouteBase::pack(x,y,writable,defer,predicted,landed);
        rec->inner+=ms(a,Clock::now());return z;
    }
    void unpack(View x,Out y){
        auto a=Clock::now();RouteBase::unpack(x,y);rec->unpack+=ms(a,Clock::now());
    }
};
// Standalone fixed-start packet output only. Probe/transfer writes to the
// final raw body. If repetitions are found, restart the original sparse parser.
static size_t fixed(Engine<Measured>& codec,View x,Out wire,Plan p,Stat& s) {
    auto& base=codec.base;
    if(p.kind!=Duo || p.inspect || x.size()<131072 || chooseProfile(x,4)!=42)
        return codec.encode(x,wire,p,true,&s.skip);
    auto a=Clock::now();
    auto& table=base.slots;
    if(table.size()<sparse::flat::entries)table.resize(sparse::flat::entries);
    std::fill_n(table.data(),sparse::flat::entries,0u);
    uint64_t digest=0;
    auto dst=wire.subspan(header);
    bool raw=sparse::flat::dispatch<true>(base.api.parallel?210:211,x,dst.data(),digest,{table.data(),x.data()});
    if(raw){
        s.inner+=ms(a,Clock::now());
        return direct(wire,U(x.size()),digest);
    }
    auto n=sparse::parse<30|128>(x,dst.subspan(10),table.data(),digest);
    s.inner+=ms(a,Clock::now());
    if(!sparse::islands::get(dst.data()+10)){
        need(n==x.size()+3);s.skip=13;
        return direct(wire.subspan(13),U(x.size()),digest);
    }
    dst[0]=151;put(dst.data()+1,digest);dst[9]=244;
    return seal(wire,Duo,U(x.size()),n+10);
}
int wmain(int argc,wchar_t** argv)try{
    need(argc==5);int nt=std::stoi(argv[2]),rounds=std::stoi(argv[3]),reverse=std::stoi(argv[4]);
    need(nt==1 || nt==20);
    std::vector<fs::path> paths;
    for(auto& e:fs::recursive_directory_iterator(argv[1]))if(e.is_regular_file())paths.push_back(e.path());
    std::sort(paths.begin(),paths.end());Vec x;x.reserve(610000000);
    for(auto& f:paths){
        auto n=fs::file_size(f),pos=x.size();x.resize(pos+n);
        need(bool(std::ifstream(f,std::ios::binary).read((char*)x.data()+pos,n)));
    }
    need(x.size()==610000000 && paths.size()==1000);
    auto count=(x.size()+frame-1)/frame;Vec wire(stride*count),y(x.size());
    std::vector<Stat> stats(count);
    auto part=[&](size_t i){return View(x).subspan(i*frame,std::min(frame,x.size()-i*frame));};
    for(size_t i=0;i<count;++i)stats[i].profile=chooseProfile(part(i),4);
    Api old(fs::absolute("Gen2.dll").c_str());
    RouteApi api(fs::absolute("FW3Ast.dll").c_str(),true,nt>1),reader(fs::absolute("FW3Ast.dll").c_str(),false,nt>1);
    std::barrier sync(nt+1);
    std::atomic<size_t> cursor{0};
    int arm=0;bool decoding=false,stop=false;
    std::vector<std::thread> pool;
    for(int w=0;w<nt;++w)pool.emplace_back([&]{
        DuoBase gen2(old);Engine<Measured> enc(api),dec(reader);
        for(;;){
            sync.arrive_and_wait();if(stop)return;
            for(size_t i;(i=cursor.fetch_add(1,std::memory_order_relaxed))<count;){
                auto raw=part(i);Out packet=Out(wire).subspan(i*stride,stride);
                auto& s=stats[i];enc.base.rec=dec.base.rec=&s;
                if(!decoding){
                    auto prof=s.profile;s={};s.profile=prof;
                    auto a=Clock::now();
                    if(arm==0 || arm==1){
                        s.z=arm?enc.base.pack(raw,packet):gen2.pack(raw,packet);
                        s.inner=ms(a,Clock::now());
                    }else{
                        auto plan=probe(raw);auto b=Clock::now();s.probe=ms(a,b);
                        s.z=arm==2?enc.encode(raw,packet,plan,true,&s.skip):fixed(enc,raw,packet,plan,s);
                        auto c=Clock::now();s.seal=ms(b,c)-s.inner;
                        need(s.z+s.skip<=stride);
                        if(s.skip)std::memmove(packet.data(),packet.data()+s.skip,s.z);
                        s.move=ms(c,Clock::now());s.type=packet[11];
                    }
                }else{
                    auto out=Out(y).subspan(i*frame,raw.size());auto buf=packet.first(s.z);
                    auto a=Clock::now();
                    if(arm<2){
                        if(arm)dec.base.unpack(buf,out);else gen2.unpack(buf,out);
                        s.unpack=ms(a,Clock::now());
                    }else{dec.decode(buf,out);s.validate=ms(a,Clock::now())-s.unpack;}
                }
            }
            sync.arrive_and_wait();
        }
    });
    auto pass=[&](bool decode,ULONG64& cycles){
        decoding=decode;cursor.store(0);ULONG64 a=0,b=0;
        need(QueryProcessCycleTime(GetCurrentProcess(),&a));auto start=Clock::now();
        sync.arrive_and_wait();sync.arrive_and_wait();auto end=Clock::now();
        need(QueryProcessCycleTime(GetCurrentProcess(),&b));cycles=b-a;return ms(start,end);
    };
    std::vector<uint64_t> reference(count);
    for(int r=-1;r<rounds;++r)for(int k=0;k<4;++k){
        arm=r<0?k:((reverse?3-k:k)+r)%4;
        ULONG64 ec=0,dc=0;
        std::fill(y.begin(),y.end(),B(0xcd));
        auto et=pass(false,ec),dt=pass(true,dc);
        need(!std::memcmp(x.data(),y.data(),x.size()));
        for(size_t i=0;i<count;++i){
            auto& s=stats[i];auto h=hash(View(wire).subspan(i*stride,s.z));
            if(arm==2 && r<0)reference[i]=h;
            if(arm>=2)need(reference[i]==h);
            if(r>=0)printf("%s,%d,%d,%d,%d,%zu,%u,%u,%zu,%zu,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.4f,%.4f,%llu,%llu\n",
              fs::path(argv[1]).filename().string().c_str(),nt,reverse,r,arm,i,s.profile,s.type,s.z,s.skip,
              s.probe,s.inner,s.seal,s.move,s.unpack,s.validate,et,dt,ec,dc);
        }
        fflush(stdout);
    }
    stop=true;sync.arrive_and_wait();for(auto& w:pool)w.join();
    return 0;
}catch(...){return 1;}
