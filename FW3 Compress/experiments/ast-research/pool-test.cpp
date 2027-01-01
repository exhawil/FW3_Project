// Diagnostic only. Link with the unmodified lzbench threadpool.cpp.
#include "adapter.hpp"
#include "threadpool.h"
#include "batch-plan.hpp"
#include <chrono>
#include <span>
using Byte=unsigned char;
using Input=std::span<const Byte>;
#include "profile.hpp"
#include "wave-input.hpp"
using Clock=std::chrono::steady_clock;
static double ms(Clock::duration t){return std::chrono::duration<double,std::milli>(t).count();}
constexpr unsigned workers=20, countFrames=51;
constexpr size_t stride=GET_COMPRESS_BOUND(block);

static void alternate(Bytes& data,const fs::path& base){
    const char* dirs[]={"03-hard","04-random","01-easy","02-medium"};
    for(unsigned i=0;i<countFrames;++i){
        const unsigned j=i/4;
        char name[32];std::snprintf(name,sizeof(name),"%04u.bin",4+j%7);
        std::ifstream file(base/dirs[i%4]/name,std::ios::binary|std::ios::ate);
        check(bool(file) && file.tellg()>=std::streamoff(block));
        const auto at=j<7?0:size_t(file.tellg())-block;
        file.seekg(at);check(bool(file.read(data.data()+block*i,block)));
    }
}

static void run(const fs::path& base,Adapter& original,Adapter& compact,unsigned layout){
    Bytes input(countFrames*block),packed(countFrames*stride),output(input.size());
    if(layout==2)alternate(input,base);else load(input,base,layout==1);
    std::vector<Bytes> ref(countFrames);
    for(unsigned trial=0;trial<8;++trial)for(unsigned k=0;k<4;++k){
        unsigned method=(trial+k)%4;
        auto& api=method<2?original:compact;
        const auto policy=method%2?batch::Policy::weighted:batch::Policy::fifo;
        std::vector<std::unique_ptr<Context>> contexts;
        std::vector<char*> buffers;
        for(unsigned w=0;w<workers;++w){
            contexts.push_back(std::make_unique<Context>(api));
            buffers.push_back(contexts.back()->opt.work_mem);
        }
        codec_options_t opt{0,0,buffers.front(),1};
        ThreadPool pool(workers,countFrames);
        batch::Plan plan;
        for(unsigned warm=0;warm<2;++warm){
            pool.clear();
            auto begin=Clock::now();
            plan.prepare(input.size(),workers,policy,[&](size_t pos,size_t n){
                return selectProfile({(Byte*)input.data()+pos,n});
            });
            auto dispatch=Clock::now();
            for(size_t i:plan.order)
                pool.enqueue({true,i,(Byte*)input.data()+i*block,block,
                    (Byte*)packed.data()+i*stride,stride,api.encode,&opt,&buffers});
            pool.waitForCompletion();
            auto end=Clock::now();
            size_t total=0;
            for(auto n:pool.compSizes){check(n>10 && n<=stride);total+=n;}
            std::fill(output.begin(),output.end(),char(0xcd));
            auto startD=Clock::now();
            plan.restore(workers,policy,[&](size_t i,batch::Frame f){
                return Byte(packed[i*stride+9])==139?f.length/16:std::min(pool.compSizes[i],f.length/2);
            });
            auto dispatchD=Clock::now();
            for(size_t i:plan.order)
                pool.enqueue({false,i,(Byte*)packed.data()+i*stride,pool.compSizes[i],
                    (Byte*)output.data()+i*block,block,api.decode,&opt,&buffers});
            pool.waitForCompletion();
            auto endD=Clock::now();
            check(input==output);
            for(size_t i=0;i<countFrames;++i){
                auto p=packed.data()+i*stride;
                auto n=pool.compSizes[i];
                check(pool.chunkSizes[i]==block);
                if(!trial && !k && !warm)ref[i].assign(p,p+n);
                check(ref[i].size()==n && !std::memcmp(ref[i].data(),p,n));
            }
            std::printf("%u,%u,%u,%u,%u,%zu,%zu,%.6f,%.6f,%.6f,%.6f\n",
                layout,trial,method<2?285:316,method%2,warm,input.size(),total,
                ms(end-begin),ms(dispatch-begin),ms(endD-startD),ms(dispatchD-startD));
        }
    }
    std::fflush(stdout);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter original(argv[1]),compact(argv[2]);
    puts("layout,trial,codec,weighted,warm,raw,bytes,enc,eprep,dec,dprep");
    for(unsigned i=0;i<3;++i)run(argv[3],original,compact,i);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
