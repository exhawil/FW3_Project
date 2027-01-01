#define wmain bench_entry
#include "bench.cpp"
#undef wmain
#include "stream.hpp"
#include "sparse.hpp"
using Input=View;
#include "../ast-research/profile.hpp"
using Fn=size_t(*)(View,Out,std::vector<U>&,bool);
int wmain(int argc,wchar_t** argv)try{
    need(argc==4 && SetThreadAffinityMask(GetCurrentThread(),1));
    Api api(argv[1]);DuoBase installed(api);
    auto x=input(argv[2]);auto digest=hash(x);
    int rounds=std::stoi(argv[3]);need(rounds>0 && rounds<=16);
    Bytes ref(room),buf(room),out(frame);std::vector<U> table;
    Counts stats;
    Fn fn[]={nullptr,sparse::encode<0>,sparse::encode<14>,sparse::encode<30>,sparse::encode<14|128>,sparse::encode<30|128>};
    puts("pos,n,trial,arm,bytes,records,pack_us,unpack_us,wire");
    for(size_t i=0;i<x.size();i+=groupBytes){
        auto data=Out(x).subspan(i,std::min(groupBytes,x.size()-i));
        Batch batch;batch.plan(data,stats);
        for(auto& j:batch.jobs){
            View s=j.raw;
            if(s.size()<131072 || selectProfile(s)!=42)continue;
            auto size=installed.pack(s,ref);
            for(int t=-1;t<rounds;++t)for(size_t k=0;k<std::size(fn);++k){
                U arm=U((k+std::max(t,0))%std::size(fn));
                auto a=Clock::now();
                auto n=arm?fn[arm](s,buf,table,false):installed.pack(s,buf);
                auto b=Clock::now();
                installed.unpack(View(buf).first(n),Out(out).first(s.size()));
                auto c=Clock::now();
                need(n<=room && !std::memcmp(out.data(),s.data(),s.size()));
                if(arm<=1)need(n==size && !std::memcmp(buf.data(),ref.data(),n));
                printf("%zu,%zu,%d,%u,%zu,%zu,%.3f,%.3f,%016llx\n",size_t(s.data()-x.data()),s.size(),t,arm,
                    n,sparse::islands::get(buf.data()+10),ms(b-a)*1000,ms(c-b)*1000,(unsigned long long)hash(View(buf).first(n)));
            }
            fflush(stdout);
        }
    }
    need(hash(x)==digest);return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
