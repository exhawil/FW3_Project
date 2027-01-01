// Compare every packed byte with the independently frozen 573 DLL, then
// decode using that independent DLL. The audit entry is never timed.
#include "sequence-driver.hpp"
#include <chrono>
using Clock=std::chrono::steady_clock;
static double us(Clock::duration t){return std::chrono::duration<double,std::micro>(t).count();}
using SetWalk=void(*)(unsigned);
using ReadWalk=size_t(*)(unsigned long long*,size_t);
struct Walk{
    Adapter old,lab;
    Context original,trial;
    SetWalk select;
    ReadWalk read;
    Bytes gold=Bytes(capacity),candidate=Bytes(capacity),out=Bytes(block);
    Walk(wchar_t** argv):old(argv[2]),lab(argv[3]),original(old),trial(lab),
        select(reinterpret_cast<SetWalk>(GetProcAddress(lab.lib,"setWalk"))),
        read(reinterpret_cast<ReadWalk>(GetProcAddress(lab.lib,"walkStats"))){check(select && read);}
    size_t control(char* src,size_t n){
        return original.pack(src,n,gold.data());
    }
    double run(unsigned m,char* src,size_t n,size_t base){
        select(m==0?573:m);
        auto& ctx=m?trial:original;
        auto t=Clock::now();
        auto size=ctx.pack(src,n,candidate.data());
        auto spent=us(Clock::now()-t);
        if(size!=base || std::memcmp(gold.data(),candidate.data(),size)){
            std::fprintf(stderr,"disagreement %u input %zu control %zu result %zu\n",m,n,base,size);
            check(false);
        }
        original.restore(candidate.data(),size,src,out.data(),n);
        return spent;
    }
    void audit(const char* group,unsigned i,char* src,size_t n){
        auto base=control(src,n);
        run(604,src,n,base);
        unsigned long long stats[36]{};
        check(read(stats,sizeof(stats))==sizeof(stats));
        auto route=Byte(gold[0])==243?243:selectProfile({(Byte*)src,n});
        for(unsigned j=0;j<2;++j){
            printf("%s,%u,%zu,%u,%zu,%u",group,i,n,route,base,6+j);
            for(unsigned k=0;k<18;++k)printf(",%llu",stats[18*j+k]);
            puts("");
        }
    }
    void screen(const char* group,unsigned i,char* src,size_t n,bool packed){
        auto base=control(src,n);
        const auto route=Byte(gold[0])==243?243:selectProfile({(Byte*)src,n});
        // 0 is the archived DLL. 573 is the same parser inside the study DLL.
        constexpr unsigned modes[]={0,573,605,606,607,608,609,610,611,612,613,614,615,616};
        for(int t=-1;t<7;++t)for(unsigned j=0;j<std::size(modes);++j){
            auto m=modes[(i+5*(t+1)+j)%std::size(modes)];
            if(packed && m>=605)m+=12;
            auto elapsed=run(m,src,n,base);
            printf("%s,%u,%zu,%u,%zu,%d,%u,%.2f\n",group,i,n,route,base,t,m,elapsed);
        }
        std::fflush(stdout);
    }
};
int wmain(int argc,wchar_t** argv)try{
    check(argc==5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Walk w(argv);
    std::wstring_view op=argv[4];
    if(op==L"--audit"){
        puts("set,frame,raw,route,packed,width,probes,misses,repeats,left,right,chain,tagChecks,sourceChecks,oldNear,oldFar,repeatShort,directShort,emptyRuns,back,chainShort,alias,stale,notOlder");
        visitFrames(argv[1],[&](const char* group,unsigned i,char* p,size_t n){w.audit(group,i,p,n);});
    }else if(op==L"--screen" || op==L"--packed"){
        puts("set,frame,raw,route,packed,trial,mode,encode_us");
        Bytes data(block);
        for(auto group:{"01-easy","02-medium","03-hard"})for(unsigned i=0;i<16;++i){
            char part[32];std::snprintf(part,sizeof(part),"%04u.bin",i%4);
            std::ifstream f(fs::path(argv[1])/group/part,std::ios::binary|std::ios::ate);
            check(bool(f) && size_t(f.tellg())>=block);f.seekg((size_t(f.tellg())-block)*(i/4)/3);
            check(bool(f.read(data.data(),block)));
            if(selectProfile({(Byte*)data.data(),block})==42)continue;
            w.screen(group,i,data.data(),block,op==L"--packed");
        }
    }else if(op==L"--edge" || op==L"--guard"){
        // Leave no readable byte beyond the input. Hit both sides of each
        // boundary, with repeats, literal tails and matches exceeding 64 KiB.
        auto p=(char*)VirtualAlloc(nullptr,block+4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
        check(p);DWORD old;check(VirtualProtect(p+block,4096,PAGE_NOACCESS,&old));
        Bytes real(block);
        std::ifstream file(fs::path(argv[1])/"02-medium"/"0000.bin",std::ios::binary|std::ios::ate);
        check(bool(file) && size_t(file.tellg())>=block);
        file.seekg((size_t(file.tellg())-block)/3);
        check(bool(file.read(real.data(),block)));
        puts("length,pattern,route,packed,probes");
        for(size_t center:{4096u,65536u,131072u,262144u,4194304u})
        for(int shift:{-13,-12,-11,-8,-1,0,1,7,8,11,12,13})for(unsigned pattern=0;pattern<4;++pattern){
            auto n=center+shift;if(n>block)continue;
            char* src=p+block-n;
            unsigned seed=4207;
            if(pattern==3)std::memcpy(src,real.data(),n);
            else for(size_t j=0;j<n;++j){
                seed=seed*1664525u+1013904223u;
                src[j]=pattern==0?char((j%257)*11%80):pattern==1?char((seed>>24)&63):char((j%11)*23);
                if(pattern==1 && j>8192 && (j&255)<17)src[j]=src[j-8192];
                if(pattern==2 && j%31==0 && j%62!=0)src[j]=char(0xe8);
            }
            auto base=w.control(src,n);
            w.run(604,src,n,base);
            unsigned long long stats[36]{};
            check(w.read(stats,sizeof(stats))==sizeof(stats));
            for(unsigned m=605;m<=616;++m)w.run(op==L"--guard"?m+12:m,src,n,base);
            printf("%zu,%u,%u,%zu,%llu\n",n,pattern,Byte(w.gold[0])==243?243:selectProfile({(Byte*)src,n}),base,stats[0]+stats[18]);
        }
        VirtualFree(p,0,MEM_RELEASE);
    }else check(false);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
