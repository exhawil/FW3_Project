#pragma once
// Bounded block codec shared by the CLI and local benchmarks.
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
static void require(bool ok) { if(!ok)throw std::runtime_error("AST integrity error"); }
template<class T>
static auto bytes(T& value) {
    return io::Data(reinterpret_cast<Byte*>(&value),sizeof(value));
}

struct Encoder {
    Engine engine;
    std::unique_ptr<Byte[]> scratch=std::make_unique_for_overwrite<Byte[]>(eng::limit);
    ast::References refs;
    template<std::size_t Unit=0>
    auto encode(io::View window,std::size_t offset,io::Data output,std::span<const io::View> pages={}) {
        if constexpr(Unit) {
            static_assert(Unit<=eng::limit);
            require(!offset && window.size()==Unit);
        }
        if(!offset && pages.empty())refs.reset();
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
                auto literals=io::Data(scratch.get(),n);
                auto commands=output.subspan(pos+7);
                ast::References::Match match;
                if constexpr(Unit)match=refs.splitPages<Unit>(pages,block,literals,commands);
                else match=refs.split(window.first(window.size()-src.size()),block,literals,commands);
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
    auto operator()(io::View window,std::size_t offset,io::Data output) {
        return encode(window,offset,output);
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
            const bool direct=filter==ast::Filter::none || filter==ast::Filter::branch;
            auto target=direct?block:io::Data(scratch.get(),block.size());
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
