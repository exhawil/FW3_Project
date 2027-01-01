// Account for every private frame and inspect the 320 code lengths
// after outer block decisions. No sample or table material is omitted.
#include "budget-parse.hpp"
#ifdef WIDE_TABLES
#include "duo-wide.hpp"
#endif
using namespace wire;
using SetterFn=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);
    Context ref(a),wide(b);
    auto train=SetterFn(GetProcAddress(b.lib,"setDuo"));
    auto read=SetterFn(GetProcAddress(b.lib,"setDuoKernel"));
    check(train && read);train(4);read(4);
    Bytes gold(capacity),packed(capacity),out(block);
    puts("set,frame,raw,base,wide,tag,method,other,outside,uncoded,coded,commands,tables,symbols,lit,zero,one,two,three,four,five,six,seven,eight,nine,ten,eleven"
#ifdef WIDE_TABLES
        ",tableBytes,plain,sparse,dense"
#endif
    );
    visitFrames(argv[1],[&](const char* name,unsigned i,char* p,size_t n){
        size_t base=ref.pack(p,n,gold.data());
        ref.restore(gold.data(),base,p,out.data(),n);
        size_t bytes=wide.pack(p,n,packed.data());
        wide.restore(packed.data(),bytes,p,out.data(),n);
        Input all{(const Byte*)packed.data(),bytes};
        auto head=10+(all[0]==243?(n+131071)/131072:0);
        check(all.size()>head);
        size_t hist[12]{},outside=0,uncoded=0,coded=0,seq=0,count=0,sym=0,lit=0,other=0;
#ifdef WIDE_TABLES
        size_t tableBytes=0,modes[3]{};
#endif
        if(all[head-1]==139){
            check(base==bytes && !memcmp(gold.data(),packed.data(),bytes));other=bytes;
        }else{
#ifdef WIDE_TABLES
            check(all[head-1]==217 && bytes>head+128);
#else
            check(all[head-1]==216 && bytes>head+128);
#endif
            auto data=all.subspan(head,bytes-head-128);
            size_t h=0,crc=0;
            auto dc=beginBudget(data.data(),data.size(),&h,&crc);check(dc && !crc);endBudget(dc);
            other=head+h+128;take(data,h);
            for(bool last=false;!last;){
                auto code=peek(take(data,3),3);other+=3;
                unsigned kind=unsigned((code>>1)&3);
                check(kind<3);last=code&1;
                size_t size=kind==1?1:code>>3;
                auto body=take(data,size);
                if(kind!=2){outside+=size;continue;}
                size_t raw=peek(take(body,3),3);
                if(raw>>23){
                    size_t k=raw&0x7fffff;uncoded+=k+3;take(body,k);
                }else{
                    lit+=raw;++count;
                    auto t=peek(take(body,3),3);
                    size_t headerBytes=160;
                    Input lens;
#ifdef WIDE_TABLES
                    Byte lengths[160],repacked[168];
                    unsigned selector=unsigned(t>>22);t&=0x3fffff;check(selector<=2);
                    ++modes[selector];
                    if(selector){
                        headerBytes=::wide::widths::unpack(lengths,body.data(),body.size(),selector);
                        check(headerBytes && headerBytes<160);lens=Input(lengths);
                    }else lens=body.first(160);
                    unsigned policy=0;
                    auto checkBytes=::wide::widths::pack(repacked,lens.data(),policy);
                    check(checkBytes==headerBytes && policy==selector);
                    check(!memcmp(repacked,take(body,headerBytes).data(),headerBytes));
                    tableBytes+=headerBytes;
#else
                    lens=take(body,160);
#endif
                    check(t && t<=raw && raw<=2*t);sym+=t;
                    unsigned cells=0;
                    for(auto value:lens){
                        for(auto x:{value&15,value>>4}){
                            check(x<=11);++hist[x];if(x)cells+=2048>>x;
                        }
                    }
                    check(cells==2048);
                    size_t streams=0;
                    for(int j=0;j<4;++j)streams+=peek(take(body,2),2);
                    take(body,streams);coded+=14+headerBytes+streams;
                }
                check(!body.empty());seq+=body.size();
            }
            check(data.empty());
        }
        check(other+outside+uncoded+coded+seq==bytes);
        printf("%c,%u,%zu,%zu,%zu,%u,%u,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu",
            name[1],i,n,base,bytes,all[0],all[head-1],other,outside,uncoded,coded,seq,count,sym,lit);
        for(auto f:hist)printf(",%zu",f);
#ifdef WIDE_TABLES
        printf(",%zu,%zu,%zu,%zu",tableBytes,modes[0],modes[1],modes[2]);
#endif
        puts("");
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
