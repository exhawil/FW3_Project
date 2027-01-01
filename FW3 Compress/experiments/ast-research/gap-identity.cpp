#include "sequence-driver.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc>4);
    Adapter a(argv[2]),b(argv[3]);
    Context base(a),next(b);
    Bytes old(capacity),packed(capacity),out(block);
    puts("set,frame,raw,tag,packed,candidate,same");
    auto verify=[&](const char* name,unsigned i,char* p,size_t n){
        auto first=base.pack(p,n,old.data());
        auto second=next.pack(p,n,packed.data());
        bool same=first==second && !std::memcmp(old.data(),packed.data(),first);
        check(old[0]==packed[0]);
        if(Byte(old[0])==243)check(same);
        base.restore(packed.data(),second,p,out.data(),n);
        next.restore(old.data(),first,p,out.data(),n);
        printf("%s,%u,%zu,%u,%zu,%zu,%d\n",name,i,n,unsigned(Byte(old[0])),first,second,int(same));
    };
    visitFrames(argv[1],verify);
    Bytes raw(block);
    size_t used=0;
    unsigned id=0;
    for(int i=4;i<argc;++i){
        std::ifstream f(argv[i],std::ios::binary);
        auto left=fs::file_size(argv[i]);
        while(left){
            auto part=std::min<size_t>(left,block-used);
            check(bool(f.read(raw.data()+used,part)));
            used+=part;left-=part;
            if(used==block){verify("vsix",id++,raw.data(),used);used=0;}
        }
    }
    if(used)verify("vsix",id,raw.data(),used);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
