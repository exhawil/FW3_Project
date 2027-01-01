#pragma once
// Bounded block codec shared by the CLI and local benchmarks.
#include "ast.hpp"
#include "references.hpp"
#include "engine.hpp"
#include "frame_jobs.hpp"
#ifdef AST_LOCAL_SCREEN
#include "../../experiments/ast-pipeline/local_screen.hpp"
#endif
#include "records.hpp"
#include <optional>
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
    ast::RepeatSession repeatSession;
    io::Ramp* startup=nullptr;
    template<std::size_t Unit=0,std::size_t Stride=0,bool ProbeFiltered=false,unsigned Level=0>
    auto encode(io::View window,std::size_t offset,io::Data output,std::span<const io::View> pages={},
                const ast::PreparedBlock* first=nullptr,ast::FrameJobs* jobs=nullptr,io::PayloadViews* views=nullptr) {
        if constexpr(Unit) {
            static_assert(Unit<=eng::limit);
            require(!offset && window.size()==Unit);
        }
        if(!offset && pages.empty())refs.reset();
        auto input=window.subspan(offset);
        eng::RecordDigest record(input);
        const auto initial=input.first(std::min(input.size(),eng::limit));
        if(first && first->length!=initial.size())first=nullptr;
        const bool collect=first && first->collectRepeats;
        auto hint=first?ast::Format(first->format):ast::Format::unknown;
        auto src=input;
        std::optional<std::uint64_t> finalDigest;
        std::array<io::View,16> runs;
        ast::References::Aligned<eng::limit> aligned(input);
        std::size_t pos=0;
        do {
            auto n=std::min(src.size(),eng::limit);
            auto block=src.first(n);
            require(output.size()-pos>=5+n+eng::header);
            ast::References::Match repeat{n,0};
            if constexpr(!Unit && !Level)if(!offset && !collect && !first && input.size()>=eng::limit &&
                                            n>=ast::referenceMinimum)
                repeat=aligned.split(input.size()-src.size(),output.subspan(pos+7),
                                     [&](io::View verified){record.includeCompleted(verified);});
            ast::Filter filter;
            ast::Recipe recipe;
            if(repeat.metadata) {
                filter=ast::Filter::none;
                block=block.first(repeat.literals);
                recipe=block.empty()?ast::Recipe::store:ast::analyze(block).recipe();
            } else if(first) {
                filter=first->filter;
                recipe=first->recipe;
            } else {
                auto plan=ast::analyze(block,hint);
                // Keep one landmark for the entire independent history.
                if constexpr(!Unit && !Level)if(!pos && !offset && input.size()>eng::limit)
                    refs.selectAnchor(plan);
                if(!pos)hint=plan.format;
                filter=plan.filter;
                recipe=plan.recipe();
            }
            const auto header=pos;
            Byte tag=Byte(filter);
            // The normal archive path has no prepared first-block plan.
            // Collect local candidates in the same pass as archive references.
            const bool local=!repeat.metadata && !Unit && !Level && !first && !collect && !tag &&
                             recipe==ast::Recipe::balanced && n>=Engine::localMinimum;
#ifdef AST_LOCAL_SCREEN
            const bool useLocal=local && eng::research::wantsLocalMatches(block);
#else
            const bool useLocal=local;
#endif
            std::span<const ast::Repeat> spans;
            bool assembled=false;
            std::span<io::View> parts;
            if(repeat.metadata) {
                tag=128;
                output[pos+5]=Byte(repeat.metadata/ast::References::entry);
                output[pos+6]=0;
                pos+=2+repeat.metadata;
            } else if((filter==ast::Filter::none || (ProbeFiltered && collect &&
                ast::RepeatSession::probeRaw<Level>(filter))) && n>=160) {
                auto literals=io::Data(scratch.get(),n);
                auto commands=output.subspan(pos+7);
                ast::References::Match match;
                if constexpr(Unit)match=refs.splitPages<Unit>(pages,block,literals,commands);
                else if(collect || useLocal)match=refs.split<Stride,Level>(window.first(window.size()-src.size()),block,
                                                 literals,commands,repeatSession.plan);
                else if(!tag && !Level && recipe==ast::Recipe::store) {
                    if(views || !engine.prefersDirectStore(n))parts=runs;
                    match=refs.splitStored(window.first(window.size()-src.size()),block,commands,eng::header,
                                           parts.empty()?nullptr:&parts);
                    assembled=match.metadata!=0;
                } else match=refs.split(window.first(window.size()-src.size()),block,literals,commands);
                if(match.metadata && (!tag || match.literals*4<=n*3)) {
                    const auto count=match.metadata/ast::References::entry;
                    require(count<=65535);
                    tag=128;
                    output[pos+5]=Byte(count);
                    output[pos+6]=Byte(count>>8);
                    pos+=2+match.metadata;
                    block=assembled ? output.subspan(pos+5+eng::header,match.literals)
                                    : io::View(scratch.get(),match.literals);
                }
                if constexpr(!Unit)if(collect && (!tag || tag==128))spans=repeatSession.select<Level>(block.size(),recipe);
            }
            if(tag && tag!=128) {
                io::Data tmp(scratch.get(),n);
                require(ast::forward(filter,block,tmp));
                block=tmp;
            }
            if constexpr(Level==7)if((!tag || tag==128) && spans.empty())
                recipe=ast::RepeatSession::literalRecipe(block,recipe);
            auto seed=first && !tag && recipe==ast::Recipe::match?&first->seed:nullptr;
            auto dest=output.subspan(pos+5);
            // Hand off transformed data by swapping scratch buffers. Local
            // match plans stay with the owner, as does the final block.
            if(jobs && !first && !collect && !useLocal && src.size()>n && block.size()>=128*1024 &&
               recipe!=ast::Recipe::store && recipe!=ast::Recipe::lz4 &&
               jobs->offer(recipe,block,output,pos,header,tag,scratch)) {
                // Compaction can move everything after the first handoff.
                views=nullptr;
                record.includeCompleted(src.first(n));
                pos+=5+block.size()+eng::header;
                src=src.subspan(n);
                continue;
            }
            // The filter or reference scan just read the original bytes.
            // Hash them before the encoder touches a different working set.
            if(tag) {
                if(src.size()>n)record.includeCompleted(src.first(n));
                else finalDigest=record.finish();
            }
            auto* shared=!tag && input.size()>eng::limit?&record:nullptr;
            const auto frameBytes=eng::header+block.size();
            const bool direct=views && block.size()>=256*1024 && recipe==ast::Recipe::store;
            // A split payload consists of immutable gaps between references.
            // Publish its header and literals together after reserving space.
            const bool deferred=direct && assembled && !parts.empty() &&
                views->add(pos+5,frameBytes,0,parts,[](io::Data dst,std::span<const io::View> runs) noexcept {
                    return bool(Engine::sealStored(dst,runs));
                });
            const bool borrow=direct && shared &&
                views->add(pos+5,frameBytes,eng::header,std::span(&block,1),
                    [](io::Data dst,std::span<const io::View> runs) noexcept {
                        return Engine::finishStored(dst,runs.front());
                    });
            std::size_t written=frameBytes;
            std::uint64_t singleDigest=0;
            if(!deferred) {
                auto result=borrow ? Engine::prepareStored(block,dest,record)
                                  : assembled ? Engine::sealStored(dest.first(frameBytes),parts)
                                  : useLocal ? engine.encodeBalanced(block,dest,repeatSession.plan.runs(),repeatSession.plan.covered(),shared)
                                  : engine.encode(recipe,block,dest,seed,spans,shared);
                require(bool(result));
                written=result.bytes;
                singleDigest=result.digest;
            }
            first=nullptr;
            output[header]=tag;
            for(unsigned j=0;j<4;++j)output[header+1+j]=Byte(written>>(8*j));
            pos+=5+written;
            if(startup && !offset)
                startup->encoded(recipe!=ast::Recipe::store && recipe!=ast::Recipe::lz4,
                                 input.size()-src.size()+n,pos);
            // Only this shape has identical engine and whole-file bytes.
            if(n==input.size() && tag==Byte(ast::Filter::none))
                return std::pair{pos,singleDigest};
            src=src.subspan(n);
        } while(!src.empty());
        if(jobs)pos=jobs->finish(output,pos);
        return std::pair{pos,finalDigest?*finalDigest:record.finish()};
    }
    auto operator()(io::View window,std::size_t offset,io::Data output) {
        return encode(window,offset,output);
    }
};
struct Decoder {
    Engine engine;
    std::unique_ptr<Byte[]> scratch=std::make_unique_for_overwrite<Byte[]>(eng::limit);
    void operator()(io::Data window,std::size_t offset,io::View src,std::uint64_t expected) {
        decode<false>(window,offset,src,expected,{});
    }
    template<bool segmented>
    bool decode(io::Data window,std::size_t offset,io::View src,std::uint64_t expected,
                std::span<io::View> parts) {
        auto output=window.subspan(offset);
        eng::RecordDigest record(output);
        if constexpr(segmented) {
            if(offset || !record.supportsViews())return false;
            require(parts.size()==(output.size()+eng::limit-1)/eng::limit);
        }
        std::size_t page=0;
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
            // Segmented history can point at a verified, unfiltered payload.
            // Filtered literals must be reconstructed before becoming history.
            io::View decoded=target;
            auto result=segmented && filter==ast::Filter::none ?
                engine.decodeView(src.first(n),block,decoded,&record)
                : direct ? engine.decode(src.first(n),target,
                filter==ast::Filter::none && output.size()>eng::limit?&record:nullptr)
                : engine.decodeView(src.first(n),target,decoded);
            require(bool(result));
            if(!refs.empty()) {
                // Never expose the current block or future bytes as a copy source.
                auto history=window.first(window.size()-dst.size());
                if constexpr(segmented)
                    require(ast::References::join<eng::limit>(history,decoded,refs,block,parts.first(page)));
                else require(ast::References::join(history,decoded,refs,block));
            }
            else {
                require(result.bytes==block.size());
                if(filter!=ast::Filter::none)require(ast::inverse(filter,decoded,block));
                else if(block.size()==output.size()) {
                    require(src.size()==n && result.digest==expected);
                    return true;
                }
            }
            // The original block exists only after joining or undoing its filter.
            if(filter!=ast::Filter::none && dst.size()>block.size())record.includeCompleted(block);
            if constexpr(segmented)parts[page++]=filter==ast::Filter::none?decoded:io::View(block);
            dst=dst.subspan(block.size());
            src=src.subspan(n);
        } while(!dst.empty());
        require(src.empty() && record.finish()==expected);
        return true;
    }
};
