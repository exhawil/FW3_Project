// One byte-identity pass on all four sets, alternating independent
// file comparisons, cross-decode and checksum rejection on every trial.
#include "sequence-driver.hpp"
#include <chrono>
using Clock=std::chrono::steady_clock;
int wmain(int argc,wchar_t** argv)try{
    check(argc>=5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]);
    Context base(a),fixed(b);
    Bytes raw(block),out(block),one(capacity),two(capacity);
    puts("group,frame,trial,raw,route,packed,base_us,fixed_us");
    auto run=[&](const char* group,unsigned id,char* p,size_t n,int rounds){
        for(int t=-1;t<rounds;++t){
            double elapsed[2];size_t size[2];
            for(unsigned j=0;j<2;++j){
                unsigned m=(j+t+1+id)%2;
                auto start=Clock::now();
                size[m]=(m?fixed:base).pack(p,n,m?two.data():one.data());
                elapsed[m]=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
            }
            check(size[0]==size[1] && !std::memcmp(one.data(),two.data(),size[0]));
            base.restore(two.data(),size[0],p,out.data(),n);
            fixed.restore(one.data(),size[0],p,out.data(),n);
            one[1]^=1;
            check(!b.decode(one.data(),size[0],out.data(),n,&fixed.opt));
            auto route=Byte(two[0])==243?243:selectProfile({(Byte*)p,n});
            printf("%s,%u,%d,%zu,%u,%zu,%.2f,%.2f\n",group,id,t,n,route,size[0],elapsed[0],elapsed[1]);
        }
    };
    visitFrames(argv[1],[&](const char* group,unsigned id,char* p,size_t n){run(group,id,p,n,0);});
    for(int j=4;j<argc;++j){
        std::ifstream f(argv[j],std::ios::binary|std::ios::ate);
        check(bool(f) && f.tellg()>0);
        size_t left=size_t(f.tellg());f.seekg(0);
        char label[24];std::snprintf(label,sizeof(label),"file%d",j-4);
        for(unsigned i=0;left;++i){
            auto n=std::min(block,left);
            check(bool(f.read(raw.data(),n)));left-=n;run(label,i,raw.data(),n,8);
        }
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
