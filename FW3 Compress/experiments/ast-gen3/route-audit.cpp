// Hold bytes and the original packet boundaries fixed while changing only
// the profile decision in an isolated, otherwise identical Duo build.
#define wmain bench_entry
#include "bench.cpp"
#undef wmain
#include "stream.hpp"
#include <map>
using Input=View;
#include "../ast-research/profile.hpp"
#include "../ast-research/wide-policy.hpp"
int wmain(int argc,wchar_t** argv)try{
    need(argc==5 && SetThreadAffinityMask(GetCurrentThread(),1));
    Api stock(argv[1]),test(fs::absolute(argv[2]).c_str());
    auto select=(void(*)(unsigned))GetProcAddress(test.mod,"AstRoute");need(select);
    Engine<DuoBase> original(stock),trial(test);
    Bytes x=input(argv[3]),a(room+header),b(room+header),out(frame);
    auto digest=hash(x);int rounds=std::stoi(argv[4]);need(rounds>0 && rounds<=8);
    std::map<std::pair<size_t,size_t>,U> ranges;
    Counts stats;
    for(size_t i=0;i<x.size();i+=groupBytes){
        auto data=Out(x).subspan(i,std::min(groupBytes,x.size()-i));
        Batch first,second;
        first.plan(data,stats);second.plan<true>(data,stats);
        for(auto& j:first.jobs)ranges[{j.raw.data()-x.data(),j.raw.size()}]|=1;
        for(auto& j:second.jobs)ranges[{j.raw.data()-x.data(),j.raw.size()}]|=2;
    }
    puts("pos,n,layouts,profile,votes,spread,weight,peak,zeros,adjacent,rep,trial,mode,bytes,kind,prefix,code,pack_us,unpack_us,wire");
    for(auto [range,layouts]:ranges){
        auto [at,n]=range;
        auto s=View(x).subspan(at,n);auto restored=Out(out).first(n);
        auto plan=probe(s);
        size_t skip=0;
        auto z=original.encode(s,a,plan,true,&skip);
        auto ref=View(a).subspan(skip,z);
        unsigned score=n>=128?spread(s):0,peak=0,zeros=0,adj=0,rep=0;
        std::array<U,2048> slots{};
        for(size_t k=0;k+grain<=n;k+=grain)peak=std::max(peak,spread(s.subspan(k,grain)));
        if(n>=128)for(U i=0;i<32;++i){
            auto p=s.data()+i*(n-128)/31;
            for(U k=0;k<128;k+=4){
                auto v=load(p+k);
                zeros+=!v;
                adj+=k && v==load(p+k-4);
                auto& cell=slots[(v*2654435761u)>>21];
                rep+=cell==v && v;cell=v;
            }
        }
        unsigned profile=selectProfile(s),votes=wide::votes(s.data(),n);
        const U modes[]={0,42,74,77};
        for(int r=-1;r<rounds;++r)for(int k=0;k<4;++k){
            auto mode=modes[(k+std::max(r,0))%4];
            select(mode);
            auto start=Clock::now();
            auto size=trial.encode(s,b,plan,true,&skip);
            auto wire=View(b).subspan(skip,size);
            auto encoded=Clock::now();
            original.decode(wire,restored);
            auto end=Clock::now();
            need(!std::memcmp(restored.data(),s.data(),n));
            if(!mode || mode==profile)need(size==z && !std::memcmp(wire.data(),ref.data(),size));
            auto type=wire[11];
            printf("%zu,%zu,%u,%u,%u,%u,%zu,%u,%u,%u,%u,%d,%u,%zu,%d,%u,%u,%.3f,%.3f,%016llx\n",
                   at,n,layouts,profile,votes,score,weight(s)/n,peak,zeros,adj,rep,r,mode,size,
                   int(type),type==Duo?U(wire[header]):0,type==Duo?U(wire[header+9]):0,
                   ms(encoded-start)*1e3,ms(end-encoded)*1e3,(unsigned long long)hash(wire));
        }
        fflush(stdout);
    }
    need(hash(x)==digest);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
