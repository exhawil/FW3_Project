// Perturb only the leading model bits of one large local command
// stream per eligible frame. Keep the external length and digest.
#include "cmd-parts.hpp"
using namespace streamlab;
int wmain(int argc,wchar_t** argv)try{
    check(argc==3);
    Adapter lib(argv[2]);Context ctx(lib);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(lib.lib,name));check(f);f(4);
    }
    Bytes packed(capacity),copy(capacity),out(block);
    puts("set,frame,packed,tag,section,drop,flip,range");
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        auto z=ctx.pack(p,n,packed.data());ctx.restore(packed.data(),z,p,out.data(),n);
        Input packet{(const B*)packed.data(),z};
        U tag=take(packet,10+(packet[0]==243?(n+131071)/131072:0)).back();
        printf("%c,%u,%zu,%u",name[1],i,z,tag);
        if(tag!=226 && tag!=227){puts(",0,-1,-1,-1");return;}
        if(tag==226){check(packet.size()>=128);packet=packet.first(packet.size()-128);}
        size_t head=0,crc=0;
        auto dc=beginBudget(packet.data(),packet.size(),&head,&crc);check(dc && !crc);endBudget(dc);take(packet,head);
        size_t at=0,end=0,best=0;
        for(bool last=false;!last;){
            auto hdr=take(packet,3);U code=wide::load24(hdr.data());
            last=code&1;U kind=(code>>1)&3;
            auto body=take(packet,kind==1?1:code>>3);
            if(kind==2 && body.size()>best && body.back()){
                at=size_t(hdr.data()-(const B*)packed.data());
                best=body.size();end=at+3+best;
            }
        }
        check(packet.empty() && best>=16 && end<=z);
        printf(",%zu",best);
        auto orig=(const B*)packed.data();
        U pos=std::bit_width(orig[end-1])-1;
        for(U mode=0;mode<3;++mode){
            auto q=(B*)copy.data();
            std::memcpy(q,orig,z);size_t len=z;
            if(mode==0){
                // Move the stop bit one bit down, retaining all other
                // data. Remove the empty byte if we cross a boundary.
                if(!pos){
                    q[end-2]|=128;
                    std::memmove(q+end-1,q+end,z-end);--len;
                    wide::store24(q+at,wide::load24(q+at)-8);
                }else q[end-1]=B((q[end-1]^(1u<<pos))|(1u<<(pos-1)));
            }else{
                U word=q[end-2]+256*q[end-1];
                if(mode==1)word^=1u<<(pos+7);
                else word|=31u<<(pos+3); // alphabet of 23
                q[end-2]=B(word);q[end-1]=B(word>>8);
            }
            std::fill_n(out.data(),n,char(0x57));
            auto got=lib.decode(copy.data(),len,out.data(),n,&ctx.opt);
            check(!got || (got==int64_t(n) && !memcmp(out.data(),p,n)));
            if(mode==2)check(!got);
            printf(",%u",U(got!=0));
        }
        puts("");
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
