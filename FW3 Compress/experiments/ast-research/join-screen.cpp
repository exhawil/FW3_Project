#include "cmd-parts.hpp"
using namespace streamlab;
int wmain(int argc,wchar_t** argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]);
    for(auto v:{&a,&b})for(auto name:{"setDuo","setDuoKernel"}){
        Fn f=Fn(GetProcAddress(v->lib,name));check(f);f(4);
    }
    Fn choose=Fn(GetProcAddress(b.lib,"setJoin"));check(choose);
    auto read=reinterpret_cast<W(*)()>(GetProcAddress(b.lib,"readFastBytes"));check(read);
    Context old(a),now(b);
    Bytes ref(capacity),test(capacity),out(block);
    puts("set,frame,trial,mode,packed,searched,ns");
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        U s=U(name[1]-'0');
        size_t expected=old.pack(p,n,ref.data());
        old.restore(ref.data(),expected,p,out.data(),n);
        for(U t=0;t<(s<=2?2u:1u);++t)for(U j=0;j<7;++j){
            U m=(i+(t?6-j:j))%7;
            choose(7+8*m);
            auto start=Clock::now();
            auto y=now.pack(p,n,test.data());
            auto stop=Clock::now();
            auto visited=read();
            check(y==expected && !memcmp(ref.data(),test.data(),y));
            now.restore(test.data(),y,p,out.data(),n);
            auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count();
            printf("%u,%u,%u,%u,%zu,%llu,%lld\n",s,i,t,m,y,visited,ns);
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
