#include "sequence-driver.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);
    for(auto lib:{a.lib,b.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=(void(*)(unsigned))GetProcAddress(lib,name);check(f);f(4);
    }
    auto probe=(void(*)(uint64_t*))GetProcAddress(b.lib,"linkCounts");check(probe);
    Context src(a),dst(b);
    Bytes old(capacity),alt(capacity),out(block);
#ifdef LINK_SLOT
    auto volume=(void(*)(uint64_t*))GetProcAddress(b.lib,"linkVolume");check(volume);
    auto avoided=(void(*)(uint64_t*))GetProcAddress(b.lib,"linkSkipped");
    printf("set,frame,raw,packed,text,base,wide,other,found,stock,issued,sent,kept,coded,rle,rcmd,store,scmd,legacy,converted,large,largeBytes,tiny,tinyBytes");
    puts(avoided?",avoided,avoidedBytes":"");
#else
    puts("set,frame,raw,packed,text,base,wide,other,found,long,issued,sent,kept,coded,rle,rcmd,store,scmd,legacy,converted");
#endif
    visitFrames(argv[1],[&](const char* name,unsigned i,char* p,size_t n){
        uint64_t stats[16];probe(stats);
        auto x=src.pack(p,n,old.data());
        auto y=dst.pack(p,n,alt.data());
        probe(stats);
        check(x==y && !memcmp(old.data(),alt.data(),x));
        src.restore(alt.data(),y,p,out.data(),n);
        dst.restore(old.data(),x,p,out.data(),n);
        printf("%c,%u,%zu,%zu",name[1],i,n,y);
        for(auto t:stats)printf(",%llu",t);
#ifdef LINK_SLOT
        uint64_t extras[4];volume(extras);for(auto t:extras)printf(",%llu",t);
        if(avoided){uint64_t x[2];avoided(x);for(auto t:x)printf(",%llu",t);}
#endif
        puts("");
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
