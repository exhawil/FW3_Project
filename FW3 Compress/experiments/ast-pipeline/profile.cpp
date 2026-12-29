// Profile actual AST frames after filtering and reference removal.
#include "trial_codec.hpp"
#include <chrono>
#include <fstream>
#include <vector>

namespace {
using Buffer=std::vector<Byte>;
using Clock=std::chrono::steady_clock;
struct Frame { std::size_t offset,size; unsigned recipe; bool branch; std::uint64_t digest; };
struct Stats { unsigned count{}; std::size_t raw{},packed{}; double ms{}; };
constexpr const char* names[]={"store","match","fast_entropy","entropy","lz4","compact","balanced","fast_code","sparse_search"};
constexpr const char* methods[]={"store","match","zstd","lz4"};
unsigned little(io::View v,unsigned n) {
    require(n<=4 && n<=v.size());
    unsigned val=0;
    for(unsigned i=0;i<n;++i)val|=unsigned(v[i])<<(8*i);
    return val;
}
}
int main(int argc,char** argv) try {
    bool routes=argc==3 && std::string_view(argv[2])=="--routes";
    bool branch=argc==3 && std::string_view(argv[2])=="--branch";
    if((argc!=2 && !routes && !branch) || std::string_view(argv[1])=="--help") {
        std::puts("ast_profile all.dat [--routes|--branch]");
        return argc==2?0:2;
    }
    std::ifstream f(fs::path(argv[1]),std::ios::binary);
    Encoder enc;
    Decoder dec;
    Buffer raw(8*eng::limit),dst(raw.size()),tmp(raw.size()+4096),archive;
    std::vector<Frame> frames;
    std::size_t used=0,total=0;
    for(unsigned i=0;i<3112;++i) {
        Byte header[4];
        require(bool(f.read(reinterpret_cast<char*>(header),4)));
        auto n=little(header,4);
        require(n<=raw.size());
        if(i%24==0 || used+n>raw.size())used=0;
        require(bool(f.read(reinterpret_cast<char*>(raw.data()+used),n)));
        auto window=io::View(raw).first(used+n);
        auto [size,hash]=enc(window,used,tmp);
        auto src=io::View(tmp).first(size);
        dec(io::Data(dst).first(used+n),used,src,hash);
        require(std::equal(raw.begin()+used,raw.begin()+used+n,dst.begin()+used));
        auto input=window.subspan(used);
        auto hint=ast::identify(input.first(std::min(input.size(),eng::limit)));
        do {
            auto block=input.first(std::min(eng::limit,input.size()));
            auto plan=ast::analyze(block,hint);
            require(src.size()>=5);
            auto len=little(src.subspan(1),4);
            std::size_t skip=5;
            if(src[0]==128)skip+=2+ast::References::entry*little(src.subspan(5),2);
            require(skip<=src.size() && len<=src.size()-skip);
            bool relocated=plan.filter==ast::Filter::branch;
            frames.push_back({archive.size(),len,unsigned(plan.recipe()),relocated,
                branch&&relocated?Engine::digest(block):0});
            archive.insert(archive.end(),src.begin()+skip,src.begin()+skip+len);
            src=src.subspan(skip+len);
            input=input.subspan(block.size());
        } while(!input.empty());
        require(src.empty());
        used+=n;
        total+=n;
    }
    require(f.peek()==EOF && total==380915852);
    Engine engine;
    if(branch) {
        std::puts("trial,in_place,blocks,bytes,decode_inverse_ms");
        for(unsigned pass=0;pass<=12;++pass)for(unsigned k=0;k<2;++k) {
            bool direct=(pass+k)%2!=0;
            Stats stats;
            std::size_t cursor=0;
            for(auto frame:frames)if(frame.branch) {
                auto data=io::View(archive).subspan(frame.offset,frame.size);
                if(cursor+eng::limit>dst.size())cursor=0;
                auto output=io::Data(dst).subspan(cursor,eng::limit);
                auto target=direct?output:io::Data(tmp).first(eng::limit);
                auto t=Clock::now();
                auto r=engine.decode(data,target);
                require(bool(r));
                require(ast::inverse(ast::Filter::branch,target.first(r.bytes),output.first(r.bytes)));
                auto elapsed=Clock::now()-t;
                require(Engine::digest(output.first(r.bytes))==frame.digest);
                stats.count++;
                stats.raw+=r.bytes;
                stats.ms+=std::chrono::duration<double,std::milli>(elapsed).count();
                cursor+=r.bytes;
            }
            std::printf("%u,%d,%u,%zu,%.6f\n",pass,int(direct),stats.count,stats.raw,stats.ms);
        }
        return 0;
    }
    if(routes) {
        std::puts("trial,recipe,blocks,literals,frames,encode_ms,decode_ms");
        using R=ast::Recipe;
        constexpr R modes[]={R::fast_code,R::compact,R::balanced,R::fast_entropy,R::entropy,R::lz4};
        for(unsigned pass=0;pass<=5;++pass)for(unsigned k=0;k<6;++k){
            auto mode=modes[(k+pass)%6];
            Stats stats;
            double encode=0;
            for(auto frame:frames) {
                if(frame.recipe!=unsigned(R::fast_code))continue;
                auto data=io::View(archive).subspan(frame.offset,frame.size);
                auto orig=engine.decode(data,raw);
                require(bool(orig));
                auto t=Clock::now();
                auto r=engine.encode(mode,io::View(raw).first(orig.bytes),tmp);
                auto t2=Clock::now();
                require(bool(r));
                auto d=engine.decode(io::View(tmp).first(r.bytes),dst);
                auto t3=Clock::now();
                require(bool(d)&&d.bytes==orig.bytes&&std::equal(raw.begin(),raw.begin()+d.bytes,dst.begin()));
                stats.count++;
                stats.raw+=orig.bytes;
                stats.packed+=r.bytes;
                stats.ms+=std::chrono::duration<double,std::milli>(t3-t2).count();
                encode+=std::chrono::duration<double,std::milli>(t2-t).count();
            }
            std::printf("%u,%s,%u,%zu,%zu,%.6f,%.6f\n",pass,names[unsigned(mode)],stats.count,stats.raw,stats.packed,encode,stats.ms);
        }
        return 0;
    }
    std::puts("trial,recipe,method,blocks,literal_bytes,frame_bytes,decode_ms");
    for(unsigned pass=0;pass<=5;++pass) {
        Stats stats[std::size(names)][std::size(methods)]{};
        std::size_t cursor=0;
        for(auto frame:frames) {
            auto data=io::View(archive).subspan(frame.offset,frame.size);
            if(cursor+eng::limit>dst.size())cursor=0;
            auto target=io::Data(dst).subspan(cursor);
            auto t=Clock::now();
            auto r=engine.decode(data,target);
            auto elapsed=Clock::now()-t;
            require(bool(r));
            auto& s=stats[frame.recipe][unsigned(r.method)];
            s.count++;
            s.raw+=r.bytes;
            s.packed+=frame.size;
            s.ms+=std::chrono::duration<double,std::milli>(elapsed).count();
            cursor+=r.bytes;
        }
        for(unsigned i=0;i<std::size(names);++i)
            for(unsigned j=0;j<std::size(methods);++j) {
                const auto& s=stats[i][j];
                if(s.count)std::printf("%u,%s,%s,%u,%zu,%zu,%.6f\n",pass,names[i],methods[j],s.count,s.raw,s.packed,s.ms);
            }
    }
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
