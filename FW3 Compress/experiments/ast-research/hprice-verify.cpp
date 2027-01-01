#include "sequence-driver.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==6);
    Adapter a(argv[2]),b(argv[3]),c(argv[4]),d(argv[5]);
    Context old(a),fast(b),ref(c),scalar(d);
    auto set=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(c.lib,"setPrice"));check(set!=nullptr);set(20);
    Bytes gold(capacity),encoded(capacity),out(block);
    puts("set,frame,raw,packed,prior");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        auto prior=old.pack(p,n,gold.data());
        fast.restore(gold.data(),prior,p,out.data(),n);
        auto bytes=fast.pack(p,n,encoded.data());
        for(auto ctx:{&ref,&scalar}){
            auto expected=ctx->pack(p,n,gold.data());
            check(expected==bytes && !std::memcmp(encoded.data(),gold.data(),bytes));
        }
        old.restore(encoded.data(),bytes,p,out.data(),n);
        fast.restore(encoded.data(),bytes,p,out.data(),n);
        encoded[1]^=1;
        check(!b.decode(encoded.data(),bytes,out.data(),n,&fast.opt));
        printf("%s,%u,%zu,%zu,%zu\n",name,frame,n,bytes,prior);
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
