#include "cmd-parts.hpp"
using namespace streamlab;
struct Audit{W calls[6]{},bytes[6]{};};
using Read=void(*)(Audit*);
static void set(Adapter& a,const char* name,unsigned mode){
    auto f=Fn(GetProcAddress(a.lib,name));check(f);f(mode);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==6 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]),c(argv[4]),d(argv[5]);
    for(auto ptr:{&a,&b,&c,&d}){set(*ptr,"setDuo",4);set(*ptr,"setDuoKernel",4);}
    Context standard(a),custom(b),left(c),right(d);
    Bytes ref(capacity),test(capacity),out(block);
    puts("set,frame,raw,mode,tag,bytes,route,calls,searched,parts,commands,matched,cmdbytes");
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        for(unsigned k=0;k<2;++k){
            auto& old=k?custom:standard;
            auto& now=k?right:left;
            auto read=Read(GetProcAddress(now.a.lib,"readJoin"));check(read);
            auto x=old.pack(p,n,ref.data());
            for(unsigned m:{0u,7u}){
                set(now.a,"setJoin",m);
                auto y=now.pack(p,n,test.data());
                Audit stats;read(&stats);
                U route=6,calls=0,searched=0;
                for(U q=0;q<6;++q)if(stats.calls[q]){
                    check(route==6);route=q;calls=U(stats.calls[q]);searched=U(stats.bytes[q]);
                }
                check(searched<=n);
                if(!m || route==6)check(x==y && !memcmp(ref.data(),test.data(),x));
                now.restore(test.data(),y,p,out.data(),n);
                old.restore(test.data(),y,p,out.data(),n);
                now.restore(ref.data(),x,p,out.data(),n);
                test[1]^=1;check(!now.a.decode(test.data(),y,out.data(),n,&now.opt));test[1]^=1;
                check(!now.a.decode(test.data(),y-1,out.data(),n,&now.opt));
                U tag=B(test[9+(B(test[0])==243?(n+131071)/131072:0)]);
                U commands=0,matched=0,sections=0,bytes=0;
                if(!k){
                    auto list=parts({(const B*)test.data(),y},n);
                    sections=U(list.size());
                    for(auto& part:list){
                        commands+=U(part.cmd.size());bytes+=U(part.src.size());
                        for(auto& t:part.cmd)matched+=t.match;
                    }
                }
                printf("%c,%u,%zu,%u,%u,%zu,%u,%u,%u,%u,%u,%u,%u\n",name[1],i,n,k+2*(m!=0),tag,y,route,calls,searched,sections,commands,matched,bytes);
            }
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
