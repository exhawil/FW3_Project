// Private benchmark format. File IDs stand for predetermined numeric paths.
#include "ast.hpp"
#include "references.hpp"
#include "engine.hpp"
#include "records.hpp"
#include <array>
#include <cstdio>
#include <string>

namespace fs=std::filesystem;
namespace ast=fw3::ast;
namespace eng=ast::engine;
namespace io=ast::io;
using eng::Byte;
using eng::Engine;
constexpr unsigned files=3112;
constexpr io::Limits limits{8*eng::limit,8*eng::limit+4096,5*eng::limit,448ull<<20,24};
using Index=std::array<io::Record,files>;
constexpr auto start=sizeof(Index)+sizeof(std::uint64_t);
static fs::path path(std::size_t i) {
    return fs::path("corpus")/std::to_string(i%32)/std::to_string(i);
}
static void require(bool ok) { if(!ok)throw std::runtime_error("AST integrity error"); }
template<class T>
static auto bytes(T& value) {
    return io::Data(reinterpret_cast<Byte*>(&value),sizeof(value));
}

struct Encoder {
    Engine engine;
    std::unique_ptr<Byte[]> scratch=std::make_unique_for_overwrite<Byte[]>(eng::limit);
    ast::References refs;
    auto operator()(io::View window,std::size_t offset,io::Data output) {
        if(!offset)refs.reset();
        auto input=window.subspan(offset);
        const auto hint=ast::identify(input.first(std::min(input.size(),eng::limit)));
        auto src=input;
        std::size_t pos=0;
        do {
            auto n=std::min(src.size(),eng::limit);
            auto block=src.first(n);
            auto plan=ast::analyze(block,hint);
            const auto header=pos;
            require(output.size()-pos>=5+n+eng::header);
            Byte tag=Byte(plan.filter);
            if(plan.filter==ast::Filter::none && n>=160) {
                const auto match=refs.split(window.first(window.size()-src.size()),block,
                    io::Data(scratch.get(),n),output.subspan(pos+7));
                if(match.metadata) {
                    const auto count=match.metadata/ast::References::entry;
                    require(count<=65535);
                    tag=128;
                    output[pos+5]=Byte(count);
                    output[pos+6]=Byte(count>>8);
                    pos+=2+match.metadata;
                    block=io::View(scratch.get(),match.literals);
                }
            } else if(plan.filter!=ast::Filter::none) {
                io::Data tmp(scratch.get(),n);
                require(ast::forward(plan.filter,block,tmp));
                block=tmp;
            }
            auto result=engine.encode(plan.recipe(),block,output.subspan(pos+5));
            require(bool(result));
            output[header]=tag;
            for(unsigned j=0;j<4;++j)output[header+1+j]=Byte(result.bytes>>(8*j));
            pos+=5+result.bytes;
            // Only this shape has identical engine and whole-file bytes.
            if(n==input.size() && tag==Byte(ast::Filter::none))
                return std::pair{pos,result.digest};
            src=src.subspan(n);
        } while(!src.empty());
        return std::pair{pos,Engine::digest(input)};
    }
};
struct Decoder {
    Engine engine;
    std::unique_ptr<Byte[]> scratch=std::make_unique_for_overwrite<Byte[]>(eng::limit);
    void operator()(io::Data window,std::size_t offset,io::View src,std::uint64_t expected) {
        auto output=window.subspan(offset);
        auto dst=output;
        do {
            require(src.size()>=5 && (src[0]==128 || src[0]<=Byte(ast::Filter::last)));
            auto filter=ast::Filter(src[0]);
            std::size_t n=0;
            for(unsigned j=0;j<4;++j)n|=std::size_t(src[1+j])<<(8*j);
            src=src.subspan(5);
            io::View refs;
            if(Byte(filter)==128) {
                require(src.size()>=2);
                const auto count=unsigned(src[0])+(unsigned(src[1])<<8);
                src=src.subspan(2);
                require(count && count<=src.size()/ast::References::entry);
                refs=src.first(count*ast::References::entry);
                src=src.subspan(refs.size());
            }
            require(n<=src.size());
            auto block=dst.first(std::min(dst.size(),eng::limit));
            auto target=filter==ast::Filter::none?block:io::Data(scratch.get(),block.size());
            auto result=engine.decode(src.first(n),target);
            require(bool(result));
            if(!refs.empty()) {
                // Never expose the current block or future bytes as a copy source.
                auto history=window.first(window.size()-dst.size());
                require(ast::References::join(history,target.first(result.bytes),refs,block));
            }
            else {
                require(result.bytes==block.size());
                if(filter!=ast::Filter::none)require(ast::inverse(filter,target,block));
                else if(block.size()==output.size()) {
                    require(src.size()==n && result.digest==expected);
                    return;
                }
            }
            dst=dst.subspan(block.size());
            src=src.subspan(n);
        } while(!dst.empty());
        require(src.empty() && Engine::digest(output)==expected);
    }
};

static void pack(unsigned threads) {
    Index index{};
    io::File archive("trial.bin",io::File::Mode::create);
    io::collect(archive,start,index,limits,threads,path,[]{return std::make_unique<Encoder>();});
    auto tag=Engine::digest(bytes(index));
    archive.write(0,bytes(index));
    archive.write(sizeof(index),bytes(tag));
    archive.close();
}
static void unpack(unsigned threads,bool verifyOnly) {
    Index index{};
    io::File archive("trial.bin",threads>1?io::File::Mode::parallel_read:io::File::Mode::read);
    archive.read(0,bytes(index));
    std::uint64_t tag{};
    archive.read(sizeof(index),bytes(tag));
    require(tag==Engine::digest(bytes(index)));
    auto decoder=[]{return std::make_unique<Decoder>();};
    if(verifyOnly)return io::restore(archive,start,index,limits,threads,nullptr,decoder);
    require(fs::create_directory("out"));
    for(unsigned j=0;j<32;++j)fs::create_directories(fs::path("out/corpus")/std::to_string(j));
    io::restore(archive,start,index,limits,threads,[](auto i){return "out"/path(i);},decoder);
}
int main(int argc,char** argv) try {
    if(argc==2 && std::string_view(argv[1])=="--help") {
        std::puts("ast_trial pack|unpack|verify 1|20 ast");
        return 0;
    }
    if(argc!=4 || std::string_view(argv[3])!="ast")return 2;
    auto n=std::stoul(argv[2]);
    if(n!=1 && n!=20)return 2;
    if(std::string_view(argv[1])=="pack")pack(unsigned(n));
    else if(std::string_view(argv[1])=="unpack")unpack(unsigned(n),false);
    else if(std::string_view(argv[1])=="verify")unpack(unsigned(n),true);
    else return 2;
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
