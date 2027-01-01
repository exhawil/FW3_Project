#define LIFT_LIBRARY
#include "pair-lift.cpp"
int wmain(int argc,wchar_t**argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    wide=true;
    Lift bench(argv);
    puts("set,frame,raw,mode,used,seen,packed,prefix,splits,encode_us,decode_us");
    visitFrames(argv[1],[&](const char* group,unsigned id,char* src,size_t n){
        for(unsigned j=0;j<=7;++j){
            unsigned m=j?4+(id+j-1)%7:0;
            auto r=bench.run(src,n,m);
            printf("%s,%u,%zu,%u,%u,%u,%zu,%zu,%u,%.2f,%.2f\n",group,id,n,m,r.used,r.nlit,r.size,r.pre,r.split,r.encTime,r.decTime);
        }
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
