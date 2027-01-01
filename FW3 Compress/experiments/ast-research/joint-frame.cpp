#include "sequence-driver.hpp"
using Fn=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter old(argv[2]),fresh(argv[3]);Context a(old),b(fresh);
    for(auto lib:{old.lib,fresh.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(lib,name));check(f);f(4);
    }
    Bytes orig(capacity),next(capacity),out(block);
#ifdef LITERAL_TRIAL
    auto select=Fn(GetProcAddress(fresh.lib,"setLiteral"));check(select);select(LITERAL_TRIAL);
#endif
    puts("set,frame,raw,control,packed,tag,newtag,wrongReader,malformed");
    visitFrames(argv[1],[&](const char* name,unsigned i,char* p,size_t n){
        auto x=a.pack(p,n,orig.data()),y=b.pack(p,n,next.data());
        auto at=9+(Byte(orig[0])==243?(n+131071)/131072:0);
        check(x>at && y>at && orig[0]==next[0]);
        unsigned tag=Byte(orig[at]),trial=Byte(next[at]),rejected=0,wrong=0;
        a.restore(orig.data(),x,p,out.data(),n);
        b.restore(next.data(),y,p,out.data(),n);
        if(tag==238 || tag==239){
#ifdef EXPECT_BOOK
            check(trial==tag-238+EXPECT_BOOK);
#else
            check(trial==tag+16);
#endif
            check(!old.decode(next.data(),y,out.data(),n,&a.opt));++wrong;
            check(!fresh.decode(orig.data(),x,out.data(),n,&b.opt));++wrong;
            auto reject=[&](size_t z){check(!fresh.decode(next.data(),z,out.data(),n,&b.opt));++rejected;};
            next[1]^=1;reject(y);next[1]^=1;
            reject(y-1);
            next[at]=char(253);reject(y);next[at]=char(trial);
            if(!(trial&1)){
                uint64_t mask;check(y>136);memcpy(&mask,next.data()+y-8,8);
                size_t trailer=136+std::popcount(mask);check(y>at+1+trailer);
                next[y-1]^=char(128);reject(y);next[y-1]^=char(128);
                reject(y-trailer);
            }
        }else check(x==y && !memcmp(orig.data(),next.data(),x));
        b.restore(next.data(),y,p,out.data(),n);
        printf("%c,%u,%zu,%zu,%zu,%u,%u,%u,%u\n",name[1],i,n,x,y,tag,trial,wrong,rejected);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
