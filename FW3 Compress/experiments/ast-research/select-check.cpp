#define LIFT_LIBRARY
#include "pair-lift.cpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc>=5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Lift bench(argv);
    auto direct=reinterpret_cast<Lift::Direct>(GetProcAddress(bench.l.lib,"setDirectHook"));
    check(direct);
    wide=true;
    Bytes input(block),ref[3];
    constexpr unsigned cases[]={0,4,5,10,10};
    puts("file,frame,trial,mode,raw,used,seen,packed,prefix,splits,encode_us,decode_us");
    for(int file=4;file<argc;++file){
        std::ifstream f(argv[file],std::ios::binary|std::ios::ate);
        check(bool(f) && f.tellg()>0);
        size_t left=size_t(f.tellg());f.seekg(0);
        for(unsigned id=0;left;++id){
            size_t n=std::min(block,left);
            check(bool(f.read(input.data(),n)));left-=n;
            for(auto& entry:ref)entry.clear();
            for(int t=-1;t<10;++t)for(unsigned j=0;j<5;++j){
                auto m=t<0?j:(j+id+t+file)%5;
                bench.direct=m==4?direct:nullptr;
                auto r=bench.run(input.data(),n,cases[m]);
                if(m){
                    auto& encoded=ref[std::min(3u,m)-1];
                    auto p=bench.output.data()+maxHeader-r.pre;
                    if(encoded.empty())encoded.assign(p,p+r.size);
                    else check(encoded.size()==r.size && !std::memcmp(encoded.data(),p,r.size));
                }
                printf("%d,%u,%d,%u,%zu,%u,%u,%zu,%zu,%u,%.2f,%.2f\n",
                     file-4,id,t,m,n,r.used,r.nlit,r.size,r.pre,r.split,r.encTime,r.decTime);
            }
        }
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
