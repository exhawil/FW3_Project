#include "adapter.hpp"
#include "phrase-scan.hpp"
#include <random>
using namespace phrase;
struct Edge{
    B* base;B* end;
    explicit Edge(U cap){
        cap=(cap+4095)&~4095u;
        base=(B*)VirtualAlloc(nullptr,cap+8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
        DWORD old;check(base && VirtualProtect(base,4096,PAGE_NOACCESS,&old));
        end=base+4096+cap;check(VirtualProtect(end,4096,PAGE_NOACCESS,&old));
    }
    ~Edge(){VirtualFree(base,0,MEM_RELEASE);}
};
static Book book;
static Fast fast;
static Encoder enc;
static Decoder dec;
static uint16_t scalar[limit];
static B ref[limit+3];
int main()try{
    Edge input(limit),output(3*limit+4),stream(limit+3),tokens(limit*2),dictionary(200);
    std::mt19937 rng(1738);
    U overlap=0,streams=0,rejected=0;
    auto compare=[&](B* p,U n){
        auto dst=reinterpret_cast<uint16_t*>(tokens.end-2*n);
        U a[alpha]{},b[alpha]{};
        U na=book.scanWords(p,n,scalar,a),nb=fast.scanWords(p,n,dst,b);
        check(na==nb && !memcmp(scalar,dst,na*2) && !memcmp(a,b,sizeof a));
    };
    auto add=[](U i,U word,U len,U suffix){
        book.prefix[i*2]=B(word);book.prefix[i*2+1]=B(word>>8);
        book.index[word]=B(1+i+(len==3?64:0));
        if(len==3){book.mask|=W(1)<<i;book.suffix[i+1]=B(suffix);}
    };
    // At offset 7 force zero, one or two bytes into the next group.
    // At every offset from 8 to 15 permit all three possible lengths.
    for(U k=0;k<19683;++k){
        auto p=input.end-18;
        for(U i=0;i<18;++i)p[i]=B(i+1);
        U v=k;
        for(U i=7;i<16;++i){
            U length=1+v%3;v/=3;
            if(length>1)add(i,scan::load(p+i),length,p[i+2]);
        }
        fast.set(book,true);compare(p,18);fast.set(book,false);
        for(U i=7;i<16;++i)book.index[scan::load(p+i)]=0;
        book.mask=0;++overlap;
    }
    for(U test=0;test<512;++test){
        book={};
        for(U i=0;i<64;++i)add(i,(i&7)+256*(i>>3),2+((i+test)&1),rng()%8);
        U n=test<200?test:test<232?limit-(test-200):rng()%(limit+1);
        auto p=input.end-n;
        for(U i=0;i<n;++i)p[i]=B(rng()%(test%3?8:256));
        fast.set(book,true);compare(p,n);
        U bytes=book.bytes();auto dict=dictionary.end-bytes;
        check(book.save(dict)==bytes && Book::open(dec,dict,bytes));
        check(!Book::open(dec,dict,135));++rejected;
        auto scan=[](auto... args){return fast.scanWords(args...);};
        auto basic=[](auto... args){return book.scanWords(args...);};
        auto z=enc.write<3>(ref,sizeof ref,p,n,nullptr,basic);
        check(z<=n+3);
        auto wire=stream.end-z;
        check(enc.write<3,false,5>(wire,z,p,n,nullptr,scan)==z && !memcmp(wire,ref,z));
        auto out=output.end-(3*limit+4);size_t got=0;
        check(dec.read<4,5>(out,got,wire,z)==z && got==n && !memcmp(p,out,n));
        check(dec.read<4,5>(out,got,wire,z-1)==fail);++rejected;
        check(enc.write<3,false,5>(wire,z-1,p,n,nullptr,scan)==fail);++rejected;
        fast.set(book,false);++streams;
    }
    printf("overlap,streams,rejected\n%u,%u,%u\n",overlap,streams,rejected);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
