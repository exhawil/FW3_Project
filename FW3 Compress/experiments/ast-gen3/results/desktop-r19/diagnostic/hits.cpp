#define wmain bench_main
#include "bench.cpp"
#undef wmain
namespace ast3 { struct LabScout {
    std::unique_ptr<U[]> slots;U g=0;
    static bool structured(View x){
        if(x.size()<262144)return false;
        unsigned zeros=0;
        uint64_t high=0;
        for(U i=0;i<8;++i){
            auto p=x.data()+i*(x.size()-32)/7;
            for(U j=0;j<32;j+=8){
                auto v=key(p+j);
                high|=v;
                zeros+=std::popcount((v-0x0101010101010101ULL)&~v&0x8080808080808080ULL);
            }
        }
        return zeros>=6 && zeros<220 && (high&0x8080808080808080ULL);
    }
    template<U step,bool selective=false,bool witness=false> void scan(auto jobs,auto publish){
        constexpr U cells=1u<<17,div=1u<<14,mask=(1u<<19)-1;
        static_assert(frame/step<div);
        need(jobs.size()<=cohort);
        bool ready=false;
        bool found=false;
        size_t examined=0;
        for(U id=0;id<jobs.size();++id){
            if(id)publish(id);
            auto& job=jobs[id];
            job.borrow={};
            auto x=job.raw;
            if(!structured(x))continue;
            if constexpr(selective){
                // Stop spending a full dictionary pass on a cohort with
                // no useful hits in its first third. Remaining decisions
                // were initialized to "independent" before dispatch.
                if(!found && examined>=std::max<size_t>(3,(jobs.size()+2)/3))break;
                ++examined;
            }
            if(!ready){
                if(!slots)slots=std::make_unique_for_overwrite<U[]>(cells);
                std::fill_n(slots.get(),cells,0u);
                ready=true;
            }
            // A distinct slope per frame over a prime stripe width.
            // For any pair, even a non-aligned shift can yield equal seeds.
            auto at=[](U stripe,U lane){return stripe*step+(stripe*(lane+1))%step;};
            auto p=x.data();
            U end=0,attempts=0;
            for(U k=0;(k+1)*step+15<=x.size();++k){
#if defined(__AVX2__) || defined(_M_AVX2)
                if((k+17)*step<=x.size())_mm_prefetch((const char*)(p+at(k+16,id)),_MM_HINT_T0);
#endif
                U i=at(k,id);
                auto bits=key(p+i);
                auto hash=bits*0x9e3779b185ebca87ULL;
                auto& slot=slots[hash>>47];
                U old=slot,tag=U(hash)&~mask;
                slot=tag|((id+1)*div+k);
                if(((old^tag)&~mask) || !old || i<end)continue;
                U lane=(old&mask)/div-1;
                if(lane>=id)continue;
                auto y=jobs[lane].raw;
                U j=at(old%div,lane);
                auto q=y.data();
                if(key(q+j)!=bits || bits==key(p+i+1) || key(p+i+8)!=key(q+j+8))continue;
                if constexpr(witness){
                    // A 64 KiB span containing this 16-byte seed must
                    // also match eight bytes at least this far on one side.
                    constexpr U delta=8184;
                    if(!(i>=delta && j>=delta && key(p+i-delta)==key(q+j-delta)) &&
                       !(i+delta+8<=x.size() && j+delta+8<=y.size() &&
                         key(p+i+delta)==key(q+j+delta)))continue;
                }
                if(++attempts>128)break;
                U before=0,after=16,limit=U(std::min(x.size()-i,y.size()-j));
                while(before+8<=std::min(i,j) && key(p+i-before-8)==key(q+j-before-8))before+=8;
                while(before<std::min(i,j) && p[i-before-1]==q[j-before-1])++before;
                while(after+8<=limit && key(p+i+after)==key(q+j+after))after+=8;
                while(after<limit && p[i+after]==q[j+after])++after;
                end=i+after;
                U len=std::min(U(x.size()-131072),before+after);
                if(len>=16384){ printf("%u,%u,%u,%u,%u,%u,%u\n",step,g,id,id-lane,j-before,i-before,len);
                    job.borrow={id-lane,j-before,i-before,len};
                    found=true;
                }
            }
        }
    }
};
}

int wmain(int argc,wchar_t** argv){
  auto data=input(argv[1]); LabScout s;
  puts("step,group,id,back,src,dst,len");
  for(size_t g=0;g<data.size();g+=cohort*frame){
    std::vector<Job> jobs;
    for(size_t i=g;i<std::min(data.size(),g+cohort*frame);i+=frame)
        jobs.push_back({View(data).subspan(i,std::min(frame,data.size()-i))});
    s.g=U(g/frame);
    auto publish=[](U){};
    s.scan<1021,false,true>(jobs,publish);
    s.scan<509,false,true>(jobs,publish);
    s.scan<383,false,true>(jobs,publish);
    s.scan<263,false,true>(jobs,publish);
  }
}
