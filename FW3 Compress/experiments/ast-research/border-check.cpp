#include "sequence-driver.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);Context control(a),probe(b);
    auto set=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(b.lib,"setBorder"));check(set!=nullptr);
    Bytes gold(capacity),packed(capacity),out(block);
    puts("set,frame,raw,tag,mode,method,packed");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        auto base=control.pack(p,n,gold.data());
        control.restore(gold.data(),base,p,out.data(),n);
        probe.restore(gold.data(),base,p,out.data(),n);
        auto at=9+(Byte(gold[0])==243?(n+131071)/131072:0);
        check(at<base);
        for(unsigned mode=0;mode<=2;++mode)try{
            set(mode);
            auto bytes=probe.pack(p,n,packed.data());
            set(0);
            check(bytes>at && !std::memcmp(gold.data(),packed.data(),at));
            if(!mode || Byte(gold[at])==139)check(base==bytes && !std::memcmp(gold.data(),packed.data(),bytes));
            else check(Byte(packed[at])==180+mode);
            probe.restore(packed.data(),bytes,p,out.data(),n);
            if(mode && Byte(gold[at])!=139){
                check(!a.decode(packed.data(),bytes,out.data(),n,&control.opt));
                packed[1]^=1;check(!b.decode(packed.data(),bytes,out.data(),n,&probe.opt));packed[1]^=1;
            }
            printf("%s,%u,%zu,%u,%u,%u,%zu\n",name,frame,n,Byte(gold[0]),mode,Byte(packed[at]),bytes);
        }catch(...){std::fprintf(stderr,"%s frame %u mode %u\n",name,frame,mode);throw;}
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
