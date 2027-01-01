// Full frame replay, both readers and writers. Keep the old packet ledger.
#include "sequence-driver.hpp"
using Fn=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);Adapter a(argv[2]),b(argv[3]);Context before(a),after(b);
    auto set=[&](const char* name,unsigned mode){
        for(auto h:{a.lib,b.lib}){
            auto f=Fn(GetProcAddress(h,name));check(f);f(mode);
        }
    };
    set("setDuo",4);set("setDuoKernel",4);set("setLiteral",5);
    Bytes old(capacity),buf(capacity),out(block);
    puts("set,frame,raw,mode,packed,tag,records,rejections");
    visitFrames(argv[1],[&](const char* name,unsigned i,char* raw,size_t n){
        for(unsigned m:{13,18}){
            set("setCluster",m);
            auto x=before.pack(raw,n,old.data());
            auto y=after.pack(raw,n,buf.data());
            check(x==y && !std::memcmp(buf.data(),old.data(),y));
            before.restore(buf.data(),y,raw,out.data(),n);
            after.restore(old.data(),x,raw,out.data(),n);
            auto off=9+(Byte(buf[0])==243?(n+131071)/131072:0);
            check(off<y);
            unsigned tag=Byte(buf[off]),count=0,probes=0;
            if(tag==244){
                check(off==9 && y>13 && Byte(buf[0])==151);
                count=Byte(buf[10])|(unsigned(Byte(buf[11]))<<8)|(unsigned(Byte(buf[12]))<<16);
                auto reject=[&](size_t len){
                    check(!b.decode(buf.data(),len,out.data(),n,&after.opt));++probes;
                };
                buf[1]^=1;reject(y);buf[1]^=1;
                reject(y-1);reject(13);
                std::memset(buf.data()+10,0,3);reject(y);
                std::memset(buf.data()+10,255,3);reject(y);
                std::memcpy(buf.data()+10,old.data()+10,3);
                buf[13]=0;reject(y);
            }
            printf("%c,%u,%zu,%u,%zu,%u,%u,%u\n",name[1],i,n,m,x,tag,count,probes);
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
