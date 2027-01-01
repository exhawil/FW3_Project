#include "sequence-driver.hpp"
#include <immintrin.h>
using Output=std::span<Byte>;
constexpr size_t limit=block;
static void expect(bool ok){check(ok);}
#include "islands.hpp"
using Fn=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check(argc==3); Adapter a(argv[2]);Context ctx(a);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(a.lib,name));check(f);f(4);
    }
    auto select=Fn(GetProcAddress(a.lib,"setCluster"));check(select);
    Bytes buf(capacity),out(block);
    puts("frame,mode,bytes,packed,threshold,records,literals,gaps,budget,nt,hit,history,lag,detector");
    visitFrames(argv[1],[&](const char* group,unsigned id,char* raw,size_t n){
        if(group[1]!='3')return;
        auto p=reinterpret_cast<const Byte*>(raw);
        for(unsigned m:{13,18}){
            select(m);
            auto y=ctx.pack(raw,n,buf.data());
            ctx.restore(buf.data(),y,raw,out.data(),n);
            if(Byte(buf[0])!=151 || Byte(buf[9])!=244)continue;
            auto frame=reinterpret_cast<const Byte*>(buf.data());
            uint32_t table[16384]={};
            size_t first=n;
            for(size_t i=0;i+39<=n && first==n;i+=32){
                auto b=islands::landmarks<255>(p+i);
                for(;b;b&=b-1){
                    auto pos=i+std::countr_zero(b);
                    auto key=islands::word(p+pos);
                    auto& index=table[(key*0x9e3779b185ebca87ULL)>>50];
                    if(index && islands::word(p+index-1)==key){first=pos;break;}
                    index=uint32_t(pos+1);
                }
            }
            auto count=islands::get(frame+10);
            std::vector<unsigned char> sent(n);
            for(unsigned threshold:{2048,4096,8192,16384,32768}){
                std::fill(sent.begin(),sent.end(),0);
                Input s{frame+13,y-13};
                size_t pos=0,prev=0,gaps=0,literals=0,budget=0,stream=0,hit=0,history=0,lag=0,next=0;
                auto gap=[&](size_t len){
                    check(len<=s.size() && len<=n-pos && !std::memcmp(s.data(),p+pos,len));
                    literals+=len;
                    auto start=(pos+1023)&~size_t(1023);
                    auto end=std::min(pos+len,n-1)&~size_t(1023);
                    if(len>=2048){lag=std::max(lag,start-next);next=end;}
                    if(len>=threshold){
                        ++gaps;budget+=len;stream+=end-start;
                        std::fill(sent.begin()+start,sent.begin()+end,1);
                    }
                    s=s.subspan(len);pos+=len;
                };
                for(size_t j=0;j<count;++j){
                    auto r=islands::mini::read<4>(s,prev);
                    gap(r.gap);
                    prev=r.distance;check(prev && prev<=pos && r.length<=n-pos);
                    size_t used=std::min(prev,r.length);
                    auto a=sent.begin()+pos-prev;
                    if(std::find(a,a+used,1)!=a+used){++hit;history+=used;}
                    check(!std::memcmp(p+pos-prev,p+pos,r.length));
                    pos+=r.length;
                }
                gap(s.size());check(pos==n);lag=std::max(lag,n-next);
                printf("%u,%u,%zu,%zu,%u",id,m,n,y,threshold);
                for(auto v:{count,literals,gaps,budget,stream,hit,history,lag,first})printf(",%zu",v);
                puts("");
            }
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
