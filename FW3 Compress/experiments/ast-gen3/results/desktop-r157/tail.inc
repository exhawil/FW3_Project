// A private early decode never authorizes publication. The ordinary
// decoder still verifies the entire stream in order. Its final bytes must
// compare exactly before the reserved handles can be committed.
bool tailPreview(ast::io::File& file,uint64_t start,uint64_t end,uint64_t raw,Buffer dst){
    using namespace ast3;
    need(dst.size() && dst.size()<=groupBytes && raw>dst.size() && start<=end);
    uint64_t pos=start;
    auto getBytes=[&](Buffer v){
        need(v.size()<=end-pos);file.read(pos,v);pos+=v.size();
    };
    B lead[16];getBytes(lead);need(key(lead)==fileMagic && key(lead+8)==raw);
    uint64_t prior=raw^fileMagic;
    for(uint64_t left=raw;left>groupBytes;left-=groupBytes){
        B info[4+slots*4+8];getBytes({info,4});
        size_t count=load(info);need(count && count<=slots);
        getBytes({info+4,count*4+8});
        prior=key(info+4+count*4);
        size_t fresh=0;
        for(size_t i=0;i<count;++i){
            auto code=load(info+4+4*i);
            if(code&alias){need((code^alias)<fresh);continue;}
            need(code>=header && code<=header+room && code<=end-pos);
            pos+=code;++fresh;
        }
    }
    if(end-pos>dst.size()*2+4096)return false;
    size_t z=size_t(end-pos);
    auto storage=std::make_unique_for_overwrite<B[]>(z+16);
    put(storage.get(),fileMagic);put(storage.get()+8,uint64_t(dst.size()));
    getBytes({storage.get()+16,z});
    resident::Borrowed src{View{storage.get(),z+16}};
    resident::Reserved out(dst);
    RouteApi api(library().c_str(),false,true);
    Pool<RouteBase> pool(2,api);
    unpack(src,out,pool,&prior);
    need(!src.left() && out.data.empty());
    return true;
}
