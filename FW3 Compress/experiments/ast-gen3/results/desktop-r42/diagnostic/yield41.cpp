// Diagnostic at R41. Build against that snapshot, using the bench flags.
#define wmain bench_entry
#include "bench.cpp"
#undef wmain
#include "stream.hpp"
int wmain(int argc,wchar_t** argv)try{
    need(argc==3);
    need(SetThreadAffinityMask(GetCurrentThread(),1));
    Api api(argv[1]);Engine<DuoBase> w(api);
    auto data=input(argv[2]);auto original=hash(data);
    Bytes packet(room+header),out(frame),copy(frame);
    Scout scout;Batch batch;Counts stats;
    puts("group,lane,n,trial,linked,count,removed,move,parents,largest,wire,pack_us,unpack_us,scan_us");
    for(size_t pos=0;pos<data.size();pos+=groupBytes){
        size_t n=std::min(groupBytes,data.size()-pos);
        batch.plan(Out(data).subspan(pos,n),stats);
        auto jobs=std::span(batch.jobs);
        for(size_t index=0;index<jobs.size();index+=cohort){
            auto range=jobs.subspan(index,std::min(cohort,jobs.size()-index));
            auto t=Clock::now();
            if(!scanGroup(range,Full4))continue;
            scout.scan<509,true,true,true,true,16,4096>(range,[](U){});
            double scoutTime=ms(Clock::now()-t)*1e3;
            for(size_t i=0;i<range.size();++i){
                const auto& j=range[i];const auto& b=j.borrow;
                auto p=probe(j.raw);if(!b.count || p.kind!=Duo || p.inspect)continue;
                auto gaps=Gaps(b,U(j.raw.size()));U parents=0,largest=0;
                for(U k=0;k<b.count;++k){
                    auto a=b.spans[k];parents|=1u<<a.back;
                    largest=std::max(largest,a.length);
                }
                for(int trial=-1;trial<4;++trial)for(int order=0;order<2;++order){
                    bool link=(std::max(trial,0)&1)^order;
                    auto size=j.raw.size();auto y=Out(out).first(size);
                    std::memcpy(copy.data(),j.raw.data(),size);
                    auto src=Out(copy).first(size);
                    size_t skip=0;
                    auto t1=Clock::now();
                    auto z=link?w.link(src,packet,b,src):w.encode(src,packet,p,true,&skip);
                    auto t2=Clock::now();
                    auto wire=View(packet).subspan(skip,z);
                    if(link){
                        auto info=parseLinks(wire,size);
                        w.residual(wire,y,info);
                        for(U k=0;k<info.count;++k){
                            auto a=info.spans[k];
                            std::memcpy(y.data()+a.dst,range[i-a.back].raw.data()+a.src,a.length);
                        }
                        need(hash(y)==info.check);
                    }else w.decode(wire,y);
                    auto t3=Clock::now();
                    need(!std::memcmp(y.data(),j.raw.data(),size));
                    printf("%zu,%zu,%zu,%d,%d,%u,%u,%zu,%d,%u,%zu,%.4f,%.4f,%.4f\n",
                        pos/groupBytes,index+i,size,trial,int(link),b.count,b.length,
                        size-b.length-gaps.r[gaps.pivot].len,std::popcount(parents),largest,z,
                        ms(t2-t1)*1e3,ms(t3-t2)*1e3,scoutTime);
                }
            }
        }
    }
    need(original==hash(data));
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
