#include "sequence-driver.hpp"
using Choice=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check(argc==6);
    Adapter old(argv[2]),generic(argv[3]),a(argv[4]),b(argv[5]);
    Context base(old),lab(generic),first(a),second(b);
    auto set=reinterpret_cast<Choice>(GetProcAddress(generic.lib,"setDistance"));
    check(set!=nullptr);
    Bytes control(capacity),packed(capacity),out(block);
    puts("set,frame,raw,tag,mode,packed");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        auto bytes=base.pack(p,n,control.data());
        base.restore(control.data(),bytes,p,out.data(),n);
        unsigned tag=Byte(control[0]);
        printf("%s,%u,%zu,%u,0,%zu\n",name,frame,n,tag,bytes);
        for(unsigned id:{97u,121u,116u,122u}){
            set(id);
            auto len=lab.pack(p,n,packed.data());
            set(0);
            check(Byte(packed[0])==id && Byte(packed[1])==tag);
            lab.restore(packed.data(),len,p,out.data(),n);
            if(id<121){
                auto& ctx=id==97?first:second;
                auto other=ctx.pack(p,n,control.data());
                check(len==other && !std::memcmp(control.data(),packed.data(),len));
                ctx.restore(packed.data(),len,p,out.data(),n);
            }
            printf("%s,%u,%zu,%u,%u,%zu\n",name,frame,n,tag,id,len);
        }
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
