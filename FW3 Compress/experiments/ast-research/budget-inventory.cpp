#include "budget-parse.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==3);
    Adapter old(argv[2]);Context base(old);
    Bytes packed(capacity),out(block);
    puts("set,frame,tag,raw,packed,id,from,len,bytes,kind,lc,commands,lit,copied,frameHead,map,blockHead,rawBytes,sparse,records,literalHead,tree,jumps,payload,cmdHead,ll,of,ml,llx,ofx,mlx,tail");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        auto len=base.pack(p,n,packed.data());
        base.restore(packed.data(),len,p,out.data(),n);
        unsigned id=0;
        wire::parse({reinterpret_cast<Byte*>(packed.data()),len},n,[&](const wire::Row& r,auto){
            printf("%s,%u,%u,%zu,%zu,%u",name,frame,unsigned(Byte(packed[0])),n,len,id++);
            for(auto x:{r.from,r.raw,r.packed,r.kind,r.lc,r.commands,r.lit,r.copied,
                        r.frame,r.map,r.blockHead,r.rawBytes,r.sparse,r.records,r.literalHead,r.tree,
                        r.jumps,r.literalPayload,r.cmdHead,r.state[0],r.state[1],r.state[2],
                        r.extra[0],r.extra[1],r.extra[2],r.tail})printf(",%llu",x);
            puts("");
        });
        std::fflush(stdout);
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
