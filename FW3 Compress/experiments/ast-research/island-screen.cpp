// Reparse only the verbatim gaps of a verified sparse frame. This is
// an offline opportunity screen, not the shipping search loop.
#include "sequence-driver.hpp"
#include <immintrin.h>
using Output=std::span<Byte>;
constexpr size_t limit=block;
static void expect(bool valid){check(valid);}
#include "islands.hpp"
using namespace islands;
using Fn=void(*)(unsigned);
static void inspect(Input s,Input frame,Output dst,Output out,unsigned id){
    check(frame.size()>=13 && frame[0]==151 && frame[9]==139);
    auto p=s.data(),q=frame.data()+13;
    size_t pos=0,last=0,used=13,count=0,old=0,prev=0;
    size_t total=0,hits=0,before=0,after=0,same=0,zero=0,pair=0,ascii=0,localBytes=0,nearBytes=0;
    std::vector<uint32_t> slots(1u<<20);
    auto index=[&](size_t i){
        auto& slot=slots[word(p+i)*0x9e3779b185ebca87ULL>>44];
        auto v=slot;slot=uint32_t(i+1);return v;
    };
    std::memcpy(dst.data(),frame.data(),10);dst[9]=244;
    auto emit=[&](size_t a,size_t len,size_t d){
        check(a>=last && d>0 && d<=a && len>=12 && a+len<=s.size());
        auto gap=a-last;
        used+=mini::write<4>(dst.data()+used,gap,len,d,prev);
        std::memcpy(dst.data()+used,p+last,gap);
        used+=gap;last=a+len;prev=d;++count;
    };
    auto gap=[&](size_t end,size_t next){
        check(pos<=end && end<=s.size());
        size_t original=pos;
        while(pos<end){
            if(pos+8>s.size()){pos=end;break;}
            auto v=index(pos);
            if(!v || pos+12>end || word(p+pos)!=word(p+v-1)){++pos;continue;}
            size_t d=pos+1-v;
            auto len=rightMatch(p+pos,p+v-1,end-pos);
            if(len<12){++pos;continue;}
            bool z=false,r=false,t=false;
            for(size_t i=pos;i+7<pos+len;++i){
                z|=!p[i];r|=p[i]==p[i+1];t|=p[i]==' ' || p[i]=='\n' || p[i]=='/' || p[i]=='.';
            }
            ++hits;total+=len;
            if(old && pos-original<=256)after+=len;
            if(next && end-pos-len<=256)before+=len;
            if(old==d || next==d)same+=len;
            if(z)zero+=len;
            if(r)pair+=len;
            if(t)ascii+=len;
            if(d<65536)localBytes+=len;
            if((old && pos-original<=256) || (next && end-pos-len<=256))nearBytes+=len;
            emit(pos,len,d);
            for(size_t i=pos+1;i<pos+len && i+8<=s.size();++i)index(i);
            pos+=len;
        }
    };
    auto records=get(frame.data()+10);
    for(size_t j=0;j<records;++j){
        check(frame.data()+frame.size()-q>=9);
        auto g=get(q),len=get(q+3),src=get(q+6);
        check(src<pos+g && pos+g+len<=s.size() && size_t(frame.data()+frame.size()-q)>=9+g);
        auto d=pos+g-src;
        gap(pos+g,d);emit(pos,len,d);
        for(size_t i=pos;i<pos+len && i+8<=s.size();++i)index(i);
        old=d;pos+=len;q+=9+g;
    }
    check(size_t(frame.data()+frame.size()-q)==s.size()-pos);
    gap(s.size(),0);
    std::memcpy(dst.data()+used,p+last,s.size()-last);used+=s.size()-last;
    put(dst.data()+10,count);
    check(used<=s.size()+13 && count==hits+records);
    std::memset(out.data(),0xcd,s.size());
    decode<4>(dst.subspan(10,used-10),out.first(s.size()));
    check(!std::memcmp(out.data(),p,s.size()));
    printf("%u",id);
    for(auto k:{s.size(),frame.size(),used,records,hits,total,before,after,nearBytes,same,zero,pair,ascii,localBytes})printf(",%zu",k);
    puts("");
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==3);
    Adapter a(argv[2]);Context c(a);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(a.lib,name));check(f);f(4);
    }
    Bytes packed(capacity),out(block);
    std::vector<Byte> dst(capacity);
    puts("frame,raw,base,packed,records,hits,added,before,after,near,same,zero,pair,ascii,small");
    visitFrames(argv[1],[&](const char* name,unsigned id,char* p,size_t n){
        if(name[1]!='3')return;
        auto z=c.pack(p,n,packed.data());
        c.restore(packed.data(),z,p,out.data(),n);
        if(Byte(packed[0])!=151 || Byte(packed[9])!=139)return;
        inspect({reinterpret_cast<Byte*>(p),n},{reinterpret_cast<Byte*>(packed.data()),z},
                dst,{reinterpret_cast<Byte*>(out.data()),n},id);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
