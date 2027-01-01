#define NOMINMAX
#include "../../AST/Gen2/src/ast/core.hpp"
#include <fstream>
#include <cstdio>
#ifdef PRICE_COUNT
#include <atomic>
extern "C" __declspec(dllimport) size_t origin(Byte*,size_t,const Byte**,size_t*);
#ifndef PRICE_FRAME
struct Count {std::atomic<size_t> calls{},bytes{},matched{},items{};};
static Count tally[5];
extern "C" void account(unsigned path,size_t n,size_t matched,size_t items){
    require(path<5 && matched<=n);
    auto& x=tally[path];
    ++x.calls;x.bytes+=n;x.matched+=matched;x.items+=items;
}
#endif
#endif
static unsigned getField(io::View v,int n){
    require(v.size()>=n);
    unsigned x=0;for(int j=0;j<n;++j)x|=unsigned(v[j])<<(j*8);return x;
}
#ifdef PRICE_FRAME
#include "hprice-frames.hpp"
#endif
#ifdef ORBIT_COVER
unsigned orbitMode;
#endif
int wmain(int argc,wchar_t** argv)try{
#ifdef ORBIT_COVER
    require(argc==3);
    orbitMode=std::stoul(argv[2]);
#ifdef GAP_FINAL
    require(orbitMode==16503 || orbitMode==16427);
#else
    require(orbitMode==0 || orbitMode==570);
#endif
#else
    require(argc==2);
#endif
#ifdef PRICE_FRAME
    puts("set,archive,group,route,calls,bytes,matched,items");
#elif defined(PRICE_COUNT)
    puts("set,archive,route,calls,bytes,matched,items");
#else
    puts("set,archive,record,frame,raw,refs,gap,filter,method,bytes");
#endif
    for(auto name:{"01-easy","02-medium","03-hard","04-random"}){
        std::vector<Vec> files(1000);Tree t;
        size_t total=0;
        for(unsigned i=0;i<1000;++i){
            char part[24];std::snprintf(part,sizeof(part),"%04u.bin",i);
            std::ifstream f(fs::path(argv[1])/name/part,std::ios::binary|std::ios::ate);
            require(bool(f));auto n=size_t(f.tellg());f.seekg(0);
            files[i].resize(n);total+=n;
            require(bool(f.read(reinterpret_cast<char*>(files[i].data()),n)));
            t.entries.push_back({std::to_string(i),n,io::Modified(std::chrono::seconds(1)),false});
        }
        require(total==610000000);
        Vec bytes(total+(2u<<20));io::MemoryOutput dst{bytes};
#if defined(PRICE_COUNT) && !defined(PRICE_FRAME)
        for(auto& x:tally){x.calls=0;x.bytes=0;x.matched=0;x.items=0;}
#endif
        auto len=t.encode(dst,1,[&](size_t i){return io::View(files.at(i));},nullptr);
        require(len<=bytes.size());io::View src=io::View(bytes).first(len);
#ifdef PRICE_COUNT
#ifdef ORBIT_COVER
        if(!orbitMode)
#endif
        {
            Vec ref(bytes.size());
            const Byte* ptr[1000];size_t sizes[1000];
            for(size_t i=0;i<1000;++i){ptr[i]=files[i].data();sizes[i]=files[i].size();}
            require(origin(ref.data(),ref.size(),ptr,sizes)==len && !std::memcmp(bytes.data(),ref.data(),len));
        }
#endif
        Tree tree;io::MemoryInput input{src};tree.read(input,1);
        std::vector<size_t> cursor(files.size());std::vector<Byte> done(files.size());
        io::restore(input,tree.payload,tree.index,limits,1,nullptr,
            []{return std::make_unique<TreeDecoder>();},nullptr,tree.large,nullptr,tree.ends,
            [&](size_t i,U pos,io::View data,bool last){
                auto id=tree.files.at(i);auto& file=files.at(id);
                require(!done[id] && pos==cursor[id] && pos<=file.size() && data.size()<=file.size()-pos);
                require(data.empty() || !std::memcmp(data.data(),file.data()+pos,data.size()));
                cursor[id]+=data.size();done[id]=last;
                require(last==(cursor[id]==file.size()));
            },true);
        for(auto d:done)require(d);
#if defined(PRICE_COUNT) && !defined(PRICE_FRAME)
        for(unsigned j=0;j<5;++j){
            auto& x=tally[j];
            printf("%s,%llu,%u,%zu,%zu,%zu,%zu\n",name,U(len),j,x.calls.load(),x.bytes.load(),x.matched.load(),x.items.load());
        }
#else
        for(size_t j=0;j<tree.index.size();++j){
            auto& r=tree.index[j];auto v=src.subspan(r.offset,r.stored);
            size_t left=r.original;unsigned ix=0;
            auto kind=ast::RecordKind(v.front());
            if(kind==ast::RecordKind::previous || kind==ast::RecordKind::tiny || kind==ast::RecordKind::uniform){
#ifdef PRICE_FRAME
                require(false);
#else
                printf("%s,%llu,%zu,0,%zu,%zu,0,%u,4,%zu\n",name,U(len),j,left,left,unsigned(v[0]),v.size());
#endif
                continue;
            }
            while(!v.empty()){
                auto before=v.size();require(before>=5);
                unsigned filter=v.front();auto n=getField(v.subspan(1),4);v=v.subspan(5);
                if(filter==128){
                    auto refBytes=2+getField(v,2)*ast::References::entry;
                    require(refBytes<=v.size());v=v.subspan(refBytes);
                }
                require(n>=eng::header && n<=v.size());
                auto raw=std::min(left,eng::limit);auto gap=getField(v.subspan(5),3);
                require(gap<=raw && v[4]<=3 && (filter==128 || raw==gap));
#ifdef PRICE_FRAME
#ifdef ORBIT_COVER
#ifdef ORBIT_LEDGER
                auto prev=grouped[4];
#endif
                grouped[3][v[4]].add({1,gap,0,n});
                grouped[3][4].add({1,raw-gap,0,before-v.size()});
#endif
                attribute(v.first(n));
#ifdef ORBIT_LEDGER
                ledger(name,j,ix++,v.first(n),prev);
#endif
#else
                printf("%s,%llu,%zu,%u,%zu,%zu,%u,%u,%u,%zu\n",name,U(len),j,ix++,raw,raw-gap,gap,filter,unsigned(v[4]),before-v.size()+n);
#endif
                left-=raw;v=v.subspan(n);
            }
            require(!left);
        }
#endif
#ifdef PRICE_FRAME
        summary(name,len);
#endif
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
