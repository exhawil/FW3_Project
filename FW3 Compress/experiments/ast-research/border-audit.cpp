#define wmain unusedTranscoderMain
#include "budget-runs.cpp"
#undef wmain
struct Info{unsigned kind;size_t bytes;};
static std::vector<Info> blocks(Input src,size_t n){
    take(src,outer(src,n));
    size_t h=0;auto ctx=context(src,h);take(src,h);
    std::vector<Info> v;
    while(true){
        auto marker=get(src);
        unsigned type=unsigned(marker>>1)&3;
        auto bytes=type==1?1:marker>>3;
        check(type<3);take(src,bytes);
        v.push_back({type,bytes+3});if(marker&1)break;
    }
    check(src.empty());return v;
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);Context old(a),lab(b);
    auto select=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(b.lib,"setBorder"));check(select!=nullptr);
    Bytes gold(capacity),packed(capacity),out(block);Buffer norm(block);
    puts("frame,id,kind0,kind1,predicted,actual");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        if(name[1]!='2')return;
        auto base=old.pack(p,n,gold.data());
        Input g{reinterpret_cast<Byte*>(gold.data()),base};
        auto z=g.subspan(outer(g,n));
        check(budgetRaw(norm.data(),n,z.data(),z.size())==n);
        auto recoded=encode(g,Input(norm).first(n),8);
        decode(recoded,Output(reinterpret_cast<Byte*>(out.data()),n));
        check(!std::memcmp(out.data(),p,n));
        select(1);auto bytes=lab.pack(p,n,packed.data());
        lab.restore(packed.data(),bytes,p,out.data(),n);
        auto u=blocks(recoded,n),v=blocks({reinterpret_cast<Byte*>(packed.data()),bytes},n);
        check(u.size()==v.size());
        for(size_t j=0;j<u.size();++j)printf("%u,%zu,%u,%u,%zu,%zu\n",frame,j,u[j].kind,v[j].kind,u[j].bytes,v[j].bytes);
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
