// Disjoint output byte accounting. The input count refers to the
// intermediate representation after reversible transforms, not originals.
#include "budget-parse.hpp"
#include "duo-wide.hpp"
#ifdef ROUTE_LEDGER
#include "phrase.hpp"
#endif
using namespace wire;
static wide::Decoder dec;
static Byte literals[wide::limit*2+1];
using Fn=void(*)(unsigned);
struct Inventory {
    size_t outer=0,zhead=0,plain=0,rle=0,sparse=0,records=0,stock=0,seq=0;
    size_t dict=0,raw=0,coded=0,tables=0,parts=0,stored=0,opened=0,pairs=0;
    size_t gain[4]{};
    size_t stockPlain=0,stockHead=0,stockRle=0,sparseCopy=0;
    unsigned type=0;
    void inspect(Input body){
        size_t len=0;
#ifdef ROUTE_LEDGER
        auto z=dec.read<4,5>(literals,len,body.data(),body.size());
#else
        auto z=dec.read<4>(literals,len,body.data(),body.size());
#endif
        check(z<body.size());
        ++parts;seq+=body.size()-z;
        if(wide::load24(body.data())&WIDE_RAW){
            raw+=z;++stored;check(z==len+3);return;
        }
        coded+=z;opened+=len;
        auto v=wide::load24(body.data()+3);
        pairs+=len-(v&0x3fffff);
        Byte lengths[160],scratch[168];
        auto src=body.data()+6;
        unsigned bytes=160;
        if(auto sel=v>>22){
            bytes=wide::widths::unpack(lengths,src,z-6,sel);check(bytes);
        }else std::memcpy(lengths,src,160);
        unsigned selector=0;
        check(wide::widths::pack(scratch,lengths,selector)==bytes && selector==v>>22 && !memcmp(src,scratch,bytes));
        tables+=bytes;
        for(unsigned k=0;k<4;++k){
            unsigned group=4<<k,bits=0;
            for(unsigned i=0;i<160;i+=group){
                unsigned a=0,b=0;
                for(unsigned j=i;j<i+group;++j){
                    a+=wide::widths::sparse.enc[lengths[j]].n;
                    b+=wide::widths::dense.enc[lengths[j]].n;
                }
                bits+=1+std::min(a,b);
            }
            gain[k]+=bytes-std::min(bytes,(bits+7)/8);
        }
    }
    void parse(Input data,size_t n){
        outer=10+(data[0]==243?(n+131071)/131072:0);
        type=take(data,outer).back();
        if(type==139){
            outer+=3;
            auto count=peek(take(data,3),3);records=9*count;
            for(size_t j=0;j<count;++j){
                auto desc=take(data,9);
                auto skip=peek(desc,3);take(data,skip);sparse+=skip;
                auto len=peek(desc.subspan(3),3),pos=peek(desc.subspan(6),3);
                check(len && pos<sparse+sparseCopy);sparseCopy+=len;
            }
            sparse+=data.size();check(sparse+sparseCopy==n);return;
        }
        bool hasBook=type==218;
#ifdef ROUTE_LEDGER
        check(type==175 || type==238 || type==239);
        hasBook=type==238;
#elif defined(LADDER_LEDGER)
        check(type==175 || type==236 || type==237);
        hasBook=type==236;
#elif defined(FOLD_LEDGER)
        check(type==175 || type==232 || type==233);
        hasBook=type==232;
#elif defined(CMD_LEDGER)
        check(type==175 || type==224 || type==225);
        hasBook=type==224;
#else
        check(type==175 || hasBook);
#endif
        if(hasBook){
#ifdef ROUTE_LEDGER
            check(data.size()>=136);
            uint64_t mask;memcpy(&mask,data.data()+data.size()-8,8);
            dict=136+std::popcount(mask);
            check(data.size()>=dict && phrase::Book::open(dec,data.last(dict).data(),unsigned(dict)));
            data=data.first(data.size()-dict);
#else
            dict=128;check(data.size()>=dict);
            dec.open(data.last(dict).data());data=data.first(data.size()-dict);
#endif
        }
        size_t crc=0;
        auto dc=beginBudget(data.data(),data.size(),&zhead,&crc);check(dc && !crc);endBudget(dc);take(data,zhead);
        for(bool last=false;!last;){
            auto code=peek(take(data,3),3);last=code&1;zhead+=3;
            unsigned k=(code>>1)&3;check(k<3);
            auto body=take(data,k==1?1:code>>3);
            if(k==0)plain+=body.size();
            else if(k==1)rle+=body.size();
            else if(hasBook && body.size()>=3 && (wide::load24(body.data())&WIDE_MARK)==WIDE_MARK)inspect(body);
            else{
                unsigned tag=unsigned(peek(body,1)),mode=tag&3,fmt=(tag>>2)&3;
                size_t h=mode<2?(fmt==1?2:fmt==3?3:1):(fmt<2?3:fmt+2);
                auto field=peek(body,h);
                size_t z=h+(mode==0?field>>(h==1?3:4):mode==1?1:field>>(h*4+2));
                check(z<body.size());
                if(mode==0){stockPlain+=z-h;stockHead+=h;}
                else if(mode==1)stockRle+=z;
                stock+=z;seq+=body.size()-z;
            }
        }
        check(data.empty() && hasBook==bool(parts));
    }
};
int wmain(int argc,wchar_t** argv)try{
    check(argc==3);Adapter lib(argv[2]);Context ctx(lib);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(lib.lib,name));check(f!=nullptr);f(4);
    }
    Bytes packet(capacity),out(block);
    puts("set,frame,raw,packed,type,outer,zhead,plain,rle,sparse,records,stock,seq,dict,storedWire,coded,tables,parts,stored,opened,pairs,g8,g16,g32,g64,stockPlain,stockHead,stockRle,sparseCopy");
    visitFrames(argv[1],[&](const char* name,unsigned i,char* p,size_t n){
        size_t bytes=ctx.pack(p,n,packet.data());
        ctx.restore(packet.data(),bytes,p,out.data(),n);
        Input data{(const Byte*)packet.data(),bytes};
        Inventory a;a.parse(data,n);
        check(a.outer+a.zhead+a.plain+a.rle+a.sparse+a.records+a.stock+a.seq+a.dict+a.raw+a.coded==bytes);
        printf("%c,%u,%zu,%zu,%u",name[1],i,n,bytes,a.type);
        for(auto v:{a.outer,a.zhead,a.plain,a.rle,a.sparse,a.records,a.stock,a.seq,a.dict,a.raw,a.coded,
                    a.tables,a.parts,a.stored,a.opened,a.pairs,a.gain[0],a.gain[1],a.gain[2],a.gain[3],
                    a.stockPlain,a.stockHead,a.stockRle,a.sparseCopy})printf(",%zu",v);
        puts("");
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
