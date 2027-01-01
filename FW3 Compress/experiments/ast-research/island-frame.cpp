// Differential tests for private tag 244. Read only self-generated frames.
#include "sequence-driver.hpp"
using Fn=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter control(argv[2]),candidate(argv[3]);Context before(control),after(candidate);
    auto select=[](HMODULE h,const char* name,unsigned mode){
        auto f=Fn(GetProcAddress(h,name));check(f);f(mode);
    };
    for(auto lib:{control.lib,candidate.lib}){
        select(lib,"setDuo",4);select(lib,"setDuoKernel",4);select(lib,"setLiteral",5);
    }
    Bytes old(capacity),trial(capacity),out(block);
    puts("set,frame,raw,mode,base,packed,tag,records,rejections");
    visitFrames(argv[1],[&](const char* group,unsigned id,char* p,size_t n){
        auto x=before.pack(p,n,old.data());
        before.restore(old.data(),x,p,out.data(),n);
        bool sparse=Byte(old[0])==151 && Byte(old[9])==139;
        for(unsigned m:{13,18}){
            select(candidate.lib,"setCluster",m);
            auto y=after.pack(p,n,trial.data());
            auto at=9+(Byte(trial[0])==243?(n+131071)/131072:0);
            check(y>at);
            unsigned tag=Byte(trial[at]),count=0,probes=0;
            if(sparse){
                check(Byte(trial[0])==151 && y>=13 && y<=n+13);
                count=Byte(trial[10])|(unsigned(Byte(trial[11]))<<8)|(unsigned(Byte(trial[12]))<<16);
                check(tag==(count?244:139));
                if(count){
                    auto reject=[&](size_t len){
                        check(!candidate.decode(trial.data(),len,out.data(),n,&after.opt));++probes;
                    };
                    check(!control.decode(trial.data(),y,out.data(),n,&before.opt));++probes;
                    trial[1]^=1;reject(y);trial[1]^=1;
                    reject(y-1);reject(13);
                    char bytes[3];std::memcpy(bytes,trial.data()+10,3);
                    std::memset(trial.data()+10,0,3);reject(y);
                    std::memset(trial.data()+10,255,3);reject(y);
                    std::memcpy(trial.data()+10,bytes,3);
                    // A repeat-distance record cannot be the first record.
                    auto first=trial[13];trial[13]=0;reject(y);trial[13]=first;
                }
            }else check(x==y && !std::memcmp(old.data(),trial.data(),x));
            after.restore(trial.data(),y,p,out.data(),n);
            printf("%c,%u,%zu,%u,%zu,%zu,%u,%u,%u\n",group[1],id,n,m,x,y,tag,count,probes);
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
