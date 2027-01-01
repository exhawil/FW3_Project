#include "internal.hpp"
#ifdef AST_MATCH_LAB
#include "finder.hpp"
#endif
#include <zstd.h>
#include <lz4.h>
#include <new>
#include <zstd_errors.h>
#define XXH_INLINE_ALL
#include <xxhash.h>
#include <algorithm>
#include <cstring>
#include <functional>
#ifdef AST_ENGINE_DIAGNOSTICS
#include "probe.hpp"
extern "C" unsigned long long ast_tick() {return astprobe::now();}
extern "C" void ast_elapsed(unsigned k,unsigned long long start) {astprobe::add(k,start,0);}
#define AST_START(t) const auto t=astprobe::now()
#define AST_END(k,t,n) astprobe::add(astprobe::k,t,n)
#else
#define AST_START(t)
#define AST_END(k,t,n)
#endif

#ifdef FW3_XXH_AVX2
#include "../ast-contract/avx2.hpp"
#endif
namespace fw3::ast::engine {
namespace detail {
size_t compressGaps(ZSTD_CCtx*,void*,size_t,const void*,size_t,const Repeat*,size_t) noexcept;
}
#ifdef FW3_XXH_AVX2
std::uint64_t hash256(const void*,std::size_t,std::uint64_t) noexcept;
bool verifyStored256(std::uint64_t*,const Byte*,std::size_t,bool,bool,std::uint64_t,
                     std::uint64_t,std::uint64_t) noexcept;
std::uint64_t storeFrame256(Byte*,const Byte*,std::size_t,std::uint64_t) noexcept;
std::uint64_t parts256(std::span<const Input>,Byte*,std::uint64_t) noexcept;
void digestUnits256(std::uint64_t*,const Byte*,std::size_t,bool) noexcept;
std::uint64_t digestPair256(std::uint64_t*,const Byte*,std::size_t,bool,bool,Byte*,bool) noexcept;
std::uint64_t digestTail256(const std::uint64_t*,const Byte*,std::size_t,std::size_t) noexcept;
std::uint64_t restoreDigest256(Byte*,const Byte*,std::size_t,std::size_t) noexcept;
#ifdef AST_MATCH_LAB
std::uint64_t encodeDigest256(Byte*,const Byte*,std::size_t,std::size_t) noexcept;
#endif
#endif
namespace {
using Size=std::size_t;
using U=std::uint64_t;
constexpr Byte magic[]{'A','S','T',1};
void put(Byte* p, U value, unsigned count) noexcept {
    for (unsigned k=0;k<count;++k) p[k]=Byte(value>>(8*k));
}
U get(const Byte* p, unsigned count) noexcept {
    U value=0;
    for (unsigned k=0;k<count;++k) value|=U(p[k])<<(8*k);
    return value;
}
bool overlap(Input a, Output b) noexcept {
    std::less<const Byte*> less;
    return !a.empty() && !b.empty() && less(a.data(),b.data()+b.size())
        && less(b.data(),a.data()+a.size());
}
#ifdef FW3_XXH_AVX2
using cpu::supportsAVX2;
#endif
#ifdef FW3_XXH_AVX2
Size storeChunk(Size n,bool decode) noexcept {
    if(n<65536)return 0;
    static const bool enabled=supportsAVX2();
#ifdef AST_MATCH_LAB
    auto mode=finder::currentMode();
    if(decode && (mode==finder::largeRestore || mode==finder::denseRestore ||
                  (mode>=finder::balanced256 && mode<=finder::local17)) && n>=768*1024)
        mode=finder::tile64;
    if(decode && mode==finder::tieredRestore && n>=512*1024)
        mode=n<640*1024?finder::tile256:finder::tile64;
    if(decode && mode==finder::restore64)mode=finder::tile64;
    if(mode<finder::tile16 || mode>finder::tile256)return 0;
    return enabled ? Size(16384)<<(2*(mode-finder::tile16)) : 0;
#else
    // For large stored blocks, verify the destination in cache-sized
    // slices. Small blocks are faster with the existing one-shot digest.
    return enabled && decode && n>=768*1024 ? 64*1024 : 0;
#endif
}
#endif
U checksum(Input b,U seed=0) noexcept {
#ifdef FW3_XXH_AVX2
    if(b.size()>=1024) {
        static const bool enabled=supportsAVX2();
        if(enabled)return hash256(b.data(),b.size(),seed);
    }
#endif
    return XXH3_64bits_withSeed(b.data(),b.size(),seed);
}
U frameTag(Input frame) noexcept {
    // Cover the method, declared size, content checksum and entire payload.
    return checksum(frame.subspan(header),checksum(frame.first(16)));
}
} // namespace

struct Engine::State {
    Size streamFrom=limit+1;
    std::unique_ptr<detail::Table> positions;
    std::unique_ptr<LZ4_stream_t> lz4;
    ZSTD_CCtx* encoder=nullptr;
    Recipe configured=Recipe::store;
#ifdef AST_MATCH_LAB
    int hashAdjustment=0;
#endif
    ZSTD_DCtx* decoder=nullptr;
    ~State() {
        ZSTD_freeCCtx(encoder);
        ZSTD_freeDCtx(decoder);
    }
};

std::uint64_t Engine::digest(Input bytes) noexcept {
#ifdef AST_ENGINE_DIAGNOSTICS
    astprobe::Scope timer{astprobe::outerDigest,bytes.size()};
#endif
    return checksum(bytes);
}

Engine::Engine(unsigned parallelGroups) : state(new State) {
#if defined(FW3_XXH_AVX2) && !defined(AST_MATCH_LAB)
    // A lone worker benefits from reusing the cached output at commit.
    // With several groups in flight, avoid filling the cache with it.
    if(parallelGroups>=4) {
        static const bool enabled=supportsAVX2();
        if(enabled)state->streamFrom=parallelGroups>=8?256*1024:512*1024;
    }
#else
    (void)parallelGroups;
#endif
}
Engine::~Engine() = default;

bool Engine::prefersDirectStore(Size blockSize) const noexcept {
    return blockSize<state->streamFrom;
}

bool RecordDigest::accepts(Input block) const noexcept {
#ifdef FW3_XXH_AVX2
    static const bool enabled=supportsAVX2();
    const auto remaining=record.size()-done;
    return enabled && record.size()>limit && block.size()>=1024 &&
           block.size()==std::min(remaining,limit) &&
           record.data()+done==block.data();
#else
    return false;
#endif
}
bool RecordDigest::supportsViews() const noexcept {
    const auto tail=record.size()%limit;
    return (!tail || tail>=1024) && record.size()>limit && accepts(record.first(limit));
}
void RecordDigest::includeCompleted(Input block) noexcept {
#ifdef FW3_XXH_AVX2
    static_assert(limit%1024==0);
    if(record.size()-done<=limit || !accepts(block))return;
    digestUnits256(state,block.data(),block.size(),done==0);
    done+=block.size();
#else
    (void)block;
#endif
}
U RecordDigest::append(Input block,Output target,bool restore) noexcept {
#ifdef FW3_XXH_AVX2
    const U digest=digestPair256(state,block.data(),block.size(),done==0,
                                 block.size()==record.size()-done,target.data(),restore);
    done+=block.size();
    return digest;
#else
    return checksum(block);
#endif
}
U RecordDigest::finish() const noexcept {
#ifdef FW3_XXH_AVX2
    if(done) {
        AST_START(start);
        const U digest=digestTail256(state,record.data(),record.size(),done);
        AST_END(outerDigest,start,record.size()-done);
        return digest;
    }
#endif
    return Engine::digest(record);
}

Result Engine::encodeBalanced(Input src,Output dst,std::span<const Repeat> runs,
                              Size covered,RecordDigest* record) noexcept {
    // Coverage only guides selection. encode() still verifies every used
    // command before emitting tokens or passing gaps to the backend.
    if(src.size()>=localMinimum && src.size()<=limit && !runs.empty() &&
       runs.size()<=repeatLimit && covered<=src.size()) {
        const auto& first=runs.front();
        if(runs.size()==1 && !first.source && first.destination<1024 &&
           first.length==src.size()-first.destination)
            return encode(Recipe::match,src,dst,nullptr,runs,record);
        // A few long runs or nearly gap-free input are already cheap for
        // the regular matcher. Keep its two tables for distant references.
        if(runs.size()*2048>=src.size() && covered*4>=src.size() && covered*3<=src.size()*2) {
            Size distant=0;
            for(auto r:runs)distant+=r.destination-r.source>65536;
            if(distant*4<=runs.size())return encode(Recipe::fast_code,src,dst,nullptr,runs,record);
        }
    }
    return encode(Recipe::balanced,src,dst,nullptr,{},record);
}

Result Engine::encode(Recipe recipe, Input src, Output dst,const MatchSeed* seed,
                      std::span<const Repeat> repeats,RecordDigest* record) noexcept {
    AST_START(beginEngine);
    if (src.size()>limit) return {Error::too_large};
    if (dst.size()<src.size()+header) return {Error::buffer};
    if (overlap(src,dst)) return {Error::overlap};
    if (Byte(recipe)>Byte(Recipe::sparse_search)) return {Error::invalid};
#ifdef AST_MATCH_LAB
    int localAdjustment=0;
#endif
    if(!repeats.empty()) {
        if(repeats.size()>repeatLimit || recipe==Recipe::store || recipe==Recipe::lz4 ||
           overlap({reinterpret_cast<const Byte*>(repeats.data()),repeats.size_bytes()},dst))
            return {Error::invalid};
        Size cursor=0;
#ifdef AST_MATCH_LAB
        unsigned covered=0,distant=0;
#endif
        for(auto r:repeats) {
            if(r.source>=r.destination || r.destination<cursor || r.destination>src.size() ||
               r.length<8 || r.length>src.size()-r.destination ||
               std::memcmp(src.data()+r.source,src.data()+r.destination,r.length))
                return {Error::invalid};
            cursor=r.destination+r.length;
#ifdef AST_MATCH_LAB
            covered+=r.length;
            distant+=r.destination-r.source>65536;
#endif
        }
#ifdef AST_MATCH_LAB
        const auto log=finder::gapHashLog(finder::currentMode(),unsigned(src.size()),
                                          unsigned(repeats.size()),covered,distant);
        if(recipe==Recipe::balanced && log) {
            recipe=Recipe::fast_code;
            localAdjustment=int(log)-14;
        }
#endif
    }

    AST_END(check,beginEngine,src.size());
    AST_START(beginCodec);
    // Cap payload at the source size. An expansion is represented literally,
    // never by trying a second compressor or guessing a different recipe.
    Output payload=dst.subspan(header,src.size());
    Method method=Method::store;
    Size n=0;
    if (!repeats.empty() && recipe==Recipe::match) {
        n=detail::emitRuns(src,payload,repeats);
        method=Method::match;
    } else if (!src.empty() && recipe==Recipe::match) {
        if (!state->positions) state->positions.reset(new(std::nothrow) detail::Table);
        if (!state->positions) return {Error::codec};
        n=detail::pack(src,payload,*state->positions,seed);
        method=Method::match;
    } else if (!src.empty() && recipe==Recipe::lz4) {
        if (!state->lz4) state->lz4.reset(new(std::nothrow) LZ4_stream_t);
        if (!state->lz4) return {Error::codec};
        n=Size(LZ4_compress_fast_extState(state->lz4.get(),
            reinterpret_cast<const char*>(src.data()),reinterpret_cast<char*>(payload.data()),
            int(src.size()),int(payload.size()),1));
        method=Method::lz4;
    } else if (!src.empty() && recipe!=Recipe::store) {
        if (!state->encoder) state->encoder=ZSTD_createCCtx();
        if (!state->encoder) return {Error::codec};
        auto* c=state->encoder;
#ifdef AST_MATCH_LAB
        constexpr int fastKey=5, fastLog=14; // Historical finder experiments.
        const auto mode=finder::currentMode();
        const int adjustment=recipe==Recipe::balanced ?
            finder::balancedAdjustment(mode,unsigned(src.size()),unsigned(repeats.size())) :
            finder::hashAdjustment(mode)+localAdjustment;
        if(state->hashAdjustment!=adjustment) {
            state->configured=Recipe::store;
            state->hashAdjustment=adjustment;
        }
#else
        constexpr int adjustment=0, fastKey=6, fastLog=15;
#endif
        if(state->configured!=recipe) {
            AST_START(config);
            state->configured=Recipe::store;
            // Reset sticky parameters when the planner switches between profiles.
            if (ZSTD_isError(ZSTD_CCtx_reset(c,ZSTD_reset_session_and_parameters)))
                return {Error::codec};
            auto set=[&](ZSTD_cParameter key,int value) {
                return !ZSTD_isError(ZSTD_CCtx_setParameter(c,key,value));
            };
            if (!set(ZSTD_c_compressionLevel,recipe==Recipe::entropy ? 3 : 1))
                return {Error::codec};
            if (recipe==Recipe::fast_code || recipe==Recipe::sparse_search) {
                // The sparse profile skips more candidates but keeps short
                // matches in repeated headers. No format detection here.
                const bool sparse=recipe==Recipe::sparse_search;
                if (!set(ZSTD_c_strategy,ZSTD_fast) ||
                    !set(ZSTD_c_minMatch,sparse ? 4 : fastKey) ||
                    !set(ZSTD_c_hashLog,sparse ? 13 : fastLog+adjustment) ||
                    !set(ZSTD_c_targetLength,sparse ? 2 : 0))return {Error::codec};
            } else if (recipe==Recipe::balanced || recipe==Recipe::compact) {
                if (!set(ZSTD_c_strategy,ZSTD_dfast) ||
                    !set(ZSTD_c_minMatch,recipe==Recipe::compact ? 6 : 5) ||
                    !set(ZSTD_c_hashLog,(recipe==Recipe::balanced ? 17 : 15)+adjustment) ||
                    !set(ZSTD_c_chainLog,13))return {Error::codec};
            }
            state->configured=recipe;
            AST_END(configure,config,src.size());
        }
        if(repeats.empty())n=ZSTD_compress2(c,payload.data(),payload.size(),src.data(),src.size());
        else {
            n=detail::compressGaps(c,payload.data(),payload.size(),src.data(),src.size(),
                                   repeats.data(),repeats.size());
        }
        if (ZSTD_isError(n)) {
            if (ZSTD_getErrorCode(n)!=ZSTD_error_dstSize_tooSmall) return {Error::codec};
            n=0;
        }
        method=Method::zstd;
    }
    AST_END(codec,beginCodec,src.size());
#ifdef AST_ENGINE_DIAGNOSTICS
    astprobe::add(astprobe::recipe0+unsigned(recipe),beginCodec,src.size(),!n || n>=src.size()?src.size():n);
    astprobe::add(astprobe::bin(src.size()),beginCodec,src.size());
    if(!repeats.empty())AST_END(external,beginCodec,src.size());
    if(recipe!=Recipe::store && (!n || n>=src.size()))AST_END(fallback,beginCodec,src.size());
#endif
    AST_START(hashStart);
#if defined(AST_MATCH_LAB) && defined(FW3_XXH_AVX2)
    const auto chunk=(!n || n>=src.size())?storeChunk(src.size(),false):0;
    const U digest=chunk?encodeDigest256(payload.data(),src.data(),src.size(),chunk):checksum(src);
#else
    const bool paired=record && record->accepts(src);
    const bool stored=!n || n>=src.size();
    // Both thresholds are ISA gated. Keep the existing multi-block
    // record policy independent of the single-block workload.
    const bool stream=stored && (paired?src.size()>=768*1024:
                                 !record && src.size()>=state->streamFrom);
    const U digest=paired?record->append(src,stored && !stream?payload:Output{}):checksum(src);
#endif
    AST_END(digest,hashStart,src.size());
    if (!n || n>=src.size()) {
        AST_START(copyStart);
        method=Method::store;
        n=src.size();
#if defined(AST_MATCH_LAB) && defined(FW3_XXH_AVX2)
        if (!chunk && n) std::memcpy(payload.data(),src.data(),n);
#else
        if (!paired && !stream && n) std::memcpy(payload.data(),src.data(),n);
#endif
        AST_END(store,copyStart,n);
    }
    std::copy_n(magic,4,dst.data());
    dst[4]=Byte(method);
    put(dst.data()+5,src.size(),3);
    put(dst.data()+8,digest,8);
    AST_START(tagStart);
#if defined(FW3_XXH_AVX2) && !defined(AST_MATCH_LAB)
    if(stream)
        put(dst.data()+16,storeFrame256(payload.data(),src.data(),n,checksum(dst.first(16))),8);
    else
#endif
        put(dst.data()+16,frameTag(dst.first(header+n)),8);
    AST_END(tag,tagStart,n);
    AST_END(engine,beginEngine,src.size());
    return {Error::none,header+n,method,digest};
}

Result Engine::prepareStored(Input input,Output prefix,RecordDigest& record) noexcept {
    if(input.size()>limit)return {Error::too_large};
    if(prefix.size()<header)return {Error::buffer};
    prefix=prefix.first(header);
    if(overlap(input,prefix))return {Error::overlap};
    const U digest=record.accepts(input)?record.append(input):checksum(input);
    std::copy_n(magic,4,prefix.data());
    prefix[4]=Byte(Method::store);
    put(prefix.data()+5,input.size(),3);
    put(prefix.data()+8,digest,8);
    put(prefix.data()+16,0,8);
    return {Error::none,header+input.size(),Method::store,digest};
}

bool Engine::finishStored(Output frame,Input input) noexcept {
    if(input.size()>limit || frame.size()!=header+input.size() || overlap(input,frame) ||
       !std::equal(std::begin(magic),std::end(magic),frame.begin()) ||
       frame[4]!=Byte(Method::store) || get(frame.data()+5,3)!=input.size())return false;
    auto payload=frame.subspan(header);
    const auto seed=checksum(frame.first(16));
#ifdef FW3_XXH_AVX2
    static const bool enabled=supportsAVX2();
    if(enabled && input.size()>=256*1024) {
        put(frame.data()+16,storeFrame256(payload.data(),input.data(),input.size(),seed),8);
        return true;
    }
#endif
    if(!input.empty())std::memcpy(payload.data(),input.data(),input.size());
    put(frame.data()+16,checksum(input,seed),8);
    return true;
}

Result Engine::sealStored(Output frame,std::span<const Input> parts) noexcept {
    if(frame.size()<header)return {Error::buffer};
    const auto payload=frame.subspan(header);
    if(payload.size()>limit)return {Error::too_large};
    bool stream=false;
    if(!parts.empty()) {
        if(overlap({reinterpret_cast<const Byte*>(parts.data()),parts.size_bytes()},frame))
            return {Error::overlap};
        Size left=payload.size();
        for(auto part:parts) {
            if(part.size()>left)return {Error::buffer};
            if(overlap(part,frame))return {Error::overlap};
            left-=part.size();
        }
        if(left)return {Error::buffer};
#ifdef FW3_XXH_AVX2
        static const bool enabled=supportsAVX2();
        stream=enabled && payload.size()>=256*1024;
#endif
        if(!stream) {
            auto dst=payload.data();
            for(auto part:parts)if(!part.empty()) {
                std::memcpy(dst,part.data(),part.size());
                dst+=part.size();
            }
        }
    }
#ifdef FW3_XXH_AVX2
    const U digest=stream?parts256(parts,nullptr,0):checksum(payload);
#else
    const U digest=checksum(payload);
#endif
    std::copy_n(magic,4,frame.data());
    frame[4]=Byte(Method::store);
    put(frame.data()+5,payload.size(),3);
    put(frame.data()+8,digest,8);
#ifdef FW3_XXH_AVX2
    if(stream)put(frame.data()+16,parts256(parts,payload.data(),checksum(frame.first(16))),8);
    else
#endif
        put(frame.data()+16,frameTag(frame),8);
    return {Error::none,frame.size(),Method::store,digest};
}

bool Engine::verifyStored(std::span<const Input> frames,U expected) noexcept {
    if(frames.empty() || frames.size()>SIZE_MAX/limit)return false;
#ifdef FW3_XXH_AVX2
    static const bool enabled=supportsAVX2();
    const bool paired=enabled && frames.size()>1 && frames.back().size()>=header+1024;
    U state[8];
    Size total=0;
#endif
    XXH3_state_t stream;
    XXH3_INITSTATE(&stream);
    XXH3_64bits_reset(&stream);
    for(const auto& frame:frames) {
        const bool last=&frame==&frames.back();
        if(frame.size()<=header || frame.size()>header+limit ||
           (!last && frame.size()!=header+limit) ||
           std::memcmp(frame.data(),magic,4)!=0 || frame[4]!=Byte(Method::store) ||
           get(frame.data()+5,3)!=frame.size()-header)return false;
        auto bytes=frame.subspan(header);
#ifdef FW3_XXH_AVX2
        if(paired) {
            if(!verifyStored256(state,bytes.data(),bytes.size(),!total,last,
                    checksum(frame.first(16)),get(frame.data()+16,8),get(frame.data()+8,8)))return false;
            total+=bytes.size();
            continue;
        }
#endif
        if(frameTag(frame)!=get(frame.data()+16,8))return false;
        const auto hash=checksum(bytes);
        if(hash!=get(frame.data()+8,8))return false;
        if(frames.size()==1)return hash==expected;
        XXH3_64bits_update(&stream,bytes.data(),bytes.size());
    }
#ifdef FW3_XXH_AVX2
    if(paired)return digestTail256(state,nullptr,total,total)==expected;
#endif
    return XXH3_64bits_digest(&stream)==expected;
}

Result Engine::decode(Input frame, Output dst,RecordDigest* record) noexcept {
    return decodeImpl(frame,dst,record,nullptr);
}

Result Engine::decodeView(Input frame,Output scratch,Input& view,RecordDigest* record) noexcept {
    view={};
    return decodeImpl(frame,scratch,record,&view);
}

Result Engine::decodeImpl(Input frame,Output dst,RecordDigest* record,Input* view) noexcept {
    AST_START(beginEngine);
    if (frame.size()<header || frame.size()>header+limit ||
        std::memcmp(frame.data(),magic,4)!=0 || frame[4]>Byte(Method::lz4))
        return {Error::invalid};
    const Size n=Size(get(frame.data()+5,3));
    const auto method=Method(frame[4]);
    const Input payload=frame.subspan(header);
    if (n>limit || (method==Method::store ? payload.size()!=n :
        payload.empty() || payload.size()>=n)) return {Error::invalid};
    if (dst.size()<n) return {Error::buffer};
    dst=dst.first(n);
    if (overlap(frame,dst)) return {Error::overlap};
    AST_START(tagStart);
    if (frameTag(frame)!=get(frame.data()+16,8)) return {Error::checksum};
    AST_END(tag,tagStart,payload.size());
    AST_START(beginCodec);
    U digest=0;
    bool digested=false;
    const bool share=record && record->accepts(dst);
    if(view && record && (!share || (!record->done && !record->supportsViews())))
        return {Error::invalid};
    switch (method) {
    case Method::store:
        if(view) {
            digest=share?record->append(payload):checksum(payload);
            digested=true;
            break;
        }
#ifdef FW3_XXH_AVX2
        if(share) {
            digest=record->append(payload,dst,true);
            digested=true;
            break;
        }
        if(auto chunk=storeChunk(n,true)) {
            digest=restoreDigest256(dst.data(),payload.data(),n,chunk);
            digested=true;
            break;
        }
#endif
        if (n) std::memcpy(dst.data(),payload.data(),n);
        break;
    case Method::match:
        if (!detail::unpack(payload,dst)) return {Error::invalid};
        break;
    case Method::lz4:
        if (LZ4_decompress_safe(reinterpret_cast<const char*>(payload.data()),
            reinterpret_cast<char*>(dst.data()),int(payload.size()),int(n))!=int(n))
            return {Error::invalid};
        break;
    case Method::zstd:
        if (ZSTD_getFrameContentSize(payload.data(),payload.size())!=n ||
            ZSTD_findFrameCompressedSize(payload.data(),payload.size())!=payload.size())
            return {Error::invalid};
        AST_END(frameScan,beginCodec,payload.size());
        if (!state->decoder) state->decoder=ZSTD_createDCtx();
        if (!state->decoder) return {Error::codec};
        if (ZSTD_decompressDCtx(state->decoder,dst.data(),n,payload.data(),payload.size())!=n)
            return {Error::invalid};
        break;
    }
    AST_END(codec,beginCodec,n);
#ifdef AST_ENGINE_DIAGNOSTICS
    astprobe::add(astprobe::method0+unsigned(method),beginCodec,n,payload.size());
    astprobe::add(astprobe::bin(n),beginCodec,n);
#endif
    AST_START(hashStart);
    if(!digested)digest=share?record->append(dst):checksum(dst);
    if (digest!=get(frame.data()+8,8)) {
        if(share)record->done=0;
        return {Error::checksum};
    }
    AST_END(digest,hashStart,n);
    AST_END(engine,beginEngine,n);
    if(view)*view=method==Method::store?payload:Input(dst);
    return {Error::none,n,method,digest};
}
} // namespace fw3::ast::engine
