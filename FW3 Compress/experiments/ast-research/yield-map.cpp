// Match outer blocks between stable 659 and the wide adapter.
// Inspect accepted literal sections, including raw fallback.
#include "budget-parse.hpp"
#include "duo-wide.hpp"
using namespace wire;
using SetterFn=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);
    Context ref(a),custom(b);
    auto train=SetterFn(GetProcAddress(b.lib,"setDuo"));
    auto read=SetterFn(GetProcAddress(b.lib,"setDuoKernel"));
    check(train && read);train(4);read(4);
    Bytes gold(capacity),packed(capacity),out(block);
    static wide::Decoder dec;
    static Byte literals[2*131072+1];
    puts("set,frame,block,raw,base,wide,bkind,wkind,lc,lit,refbytes,wire,pairs,ascii,zero,distinct,nh,score,sequences,equal");
    visitFrames(argv[1],[&](const char* name,unsigned i,char* p,size_t n){
        if(name[1]>'2')return;
        size_t base=ref.pack(p,n,gold.data());
        ref.restore(gold.data(),base,p,out.data(),n);
        size_t bytes=custom.pack(p,n,packed.data());
        custom.restore(packed.data(),bytes,p,out.data(),n);
        Input src{(const Byte*)gold.data(),base},data{(const Byte*)packed.data(),bytes};
        auto head=10+(data[0]==243?(n+131071)/131072:0);
        check(data[head-1]==217 && src[head-1]==175 && !memcmp(data.data(),src.data(),head-1));
        dec.open(data.last(128).data());
        data=data.first(bytes-128);
        take(data,head);take(src,head);
        size_t h=0,crc=0;
        auto dc=beginBudget(data.data(),data.size(),&h,&crc);check(dc && !crc);endBudget(dc);
        check(!memcmp(take(data,h).data(),take(src,h).data(),h));
        unsigned j=0;
        for(bool last=false;!last;++j){
            auto code=peek(take(data,3),3),old=peek(take(src,3),3);
            unsigned w=(code>>1)&3,k=(old>>1)&3;
            check(w<3 && k<3 && ((code^old)&1)==0);last=code&1;
            auto body=take(data,w==1?1:code>>3),prev=take(src,k==1?1:old>>3);
            size_t m=body.size()+3+(j?0:head+h+128),g=prev.size()+3+(j?0:head+h);
            size_t lc=4,lit=0,refbytes=0,wire=0,pairs=0,ascii=0,zero=0,distinct=0,nh=0,score=0;
            if(k==2){
                unsigned first=unsigned(peek(prev,1)),fmt=(first>>2)&3;
                lc=first&3;
                if(lc<2){
                    size_t len=fmt==1?2:fmt==3?3:1;
                    lit=peek(prev,len)>>(len==1?3:4);
                    refbytes=len+(lc?1:lit);
                }else{
                    size_t len=fmt<2?3:fmt+2;
                    auto bits=peek(prev,len)>>4,width=len*4-2;
                    lit=bits&((N(1)<<width)-1);refbytes=len+(bits>>width);
                }
                take(prev,refbytes);
            }
            if(w==2){
                size_t count=0;
                wire=dec.read<4>(literals,count,body.data(),body.size());
                check(wire<=body.size() && (k!=2 || count==lit));lit=count;
                if(!(body[2]&128))pairs=lit-(peek(body.subspan(3),3)&0x3fffff);
                take(body,wire);
                unsigned freq[256]{},sample[16]{};
                for(size_t a=0;a<lit;++a){
                    auto x=literals[a];++freq[x];ascii+=unsigned(x-32)<95;
                }
                for(auto c:freq)distinct+=c!=0;
                zero=freq[0];
                for(size_t a=0;a<std::min<size_t>(lit,256);++a){
                    auto x=literals[a];nh+=unsigned(x-32)<95;
                    ++sample[x>>4];
                }
                for(auto x:sample)score+=x*x;
            }
            auto same=prev.size()==body.size() && !memcmp(prev.data(),body.data(),body.size());
            printf("%c,%u,%u,%zu,%zu,%zu,%u,%u,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%u\n",
                   name[1],i,j,n,g,m,k,w,lc,lit,refbytes,wire,pairs,ascii,zero,distinct,nh,score,body.size(),unsigned(same));
        }
        check(src.empty() && data.empty());
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
