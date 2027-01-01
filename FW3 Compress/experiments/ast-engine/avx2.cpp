// Isolated ISA target. Called only after CPU and OS support are checked.
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <span>
#define XXH_INLINE_ALL
#include <xxhash.h>

namespace fw3::ast::engine {
// The tag seed needs the complete content digest. Make two passes over
// the original views, copying only during the second one. Never stream
// across a view boundary or mix cached and streaming stores on one line.
std::uint64_t parts256(std::span<const std::span<const unsigned char>> parts,
                       unsigned char* dst,std::uint64_t seed) noexcept {
    XXH3_state_t state;
    XXH3_INITSTATE(&state);
    XXH3_64bits_reset_withSeed(&state,seed);
    for(auto part:parts) {
        if(part.empty())continue;
        if(!dst) {
            XXH3_64bits_update(&state,part.data(),part.size());
            continue;
        }
        const size_t skew=(-reinterpret_cast<std::uintptr_t>(dst))&63;
        const size_t lead=part.size()<skew?part.size():skew;
        std::memcpy(dst,part.data(),lead);
        auto src=part.data()+lead;
        dst+=lead;
        size_t left=part.size()-lead,pending=lead;
        while(left>=64) {
            const size_t tile=left>=8192?8192:left&~size_t(63);
            XXH3_64bits_update(&state,src-pending,tile+pending);
            pending=0;
            for(size_t i=0;i<tile;i+=32) {
                auto v=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(src+i));
                _mm256_stream_si256(reinterpret_cast<__m256i*>(dst+i),v);
            }
            src+=tile;
            dst+=tile;
            left-=tile;
        }
        if(left+pending)XXH3_64bits_update(&state,src-pending,left+pending);
        if(left)std::memcpy(dst,src,left);
        dst+=left;
    }
    if(dst)_mm_sfence();
    return XXH3_64bits_digest(&state);
}

// Keep the original checksum domains: input on encode, restored bytes on
// decode. Both buffers are disjoint and the frame tag is checked separately.
template<bool decode>
static std::uint64_t copyDigest(unsigned char* dst,const unsigned char* src,std::size_t n,
                                std::size_t chunk) noexcept {
    XXH3_state_t state;
    XXH3_INITSTATE(&state);
    XXH3_64bits_reset(&state);
    while(n) {
        const auto len=n<chunk?n:chunk;
        if constexpr(!decode)XXH3_64bits_update(&state,src,len);
        std::memcpy(dst,src,len);
        if constexpr(decode)XXH3_64bits_update(&state,dst,len);
        dst+=len;src+=len;n-=len;
    }
    return XXH3_64bits_digest(&state);
}
std::uint64_t restoreDigest256(unsigned char* dst,const unsigned char* src,
                               std::size_t n,std::size_t chunk) noexcept {
    return copyDigest<true>(dst,src,n,chunk);
}
#ifdef AST_MATCH_LAB
std::uint64_t encodeDigest256(unsigned char* dst,const unsigned char* src,
                              std::size_t n,std::size_t chunk) noexcept {
    return copyDigest<false>(dst,src,n,chunk);
}
#endif
template<bool stream>
static std::uint64_t frameHash(const void* p,std::size_t n,std::uint64_t seed,
                               unsigned char* dst) noexcept {
    // A seeded, large checksum is a frame tag. Prefetch each 1 KiB
    // unit two units ahead without issuing hints beyond the current payload.
    if(stream || (seed && n>=768*1024)) {
        constexpr size_t step=XXH_STRIPE_LEN;
        constexpr size_t keyEnd=XXH_SECRET_DEFAULT_SIZE-step;
        constexpr size_t lanes=keyEnd/XXH_SECRET_CONSUME_RATE;
        constexpr size_t block=lanes*step;
        static_assert(block==1024);
        XXH_ALIGN(XXH_SEC_ALIGN) xxh_u8 key[XXH_SECRET_DEFAULT_SIZE];
        XXH3_initCustomSecret(key,seed);
        XXH_ALIGN(XXH_ACC_ALIGN) xxh_u64 acc[XXH_ACC_NB]=XXH3_INIT_ACC;
        auto src=static_cast<const unsigned char*>(p);
        // For a stored frame, source and payload are identical. Use the
        // immutable source for both operations, leaving full destination
        // cache lines for streaming stores. Hash stripes stay unshifted.
        size_t lead=0;
        if constexpr(stream) {
            lead=(-reinterpret_cast<std::uintptr_t>(dst))&63;
            std::memcpy(dst,src,lead);
            dst+=lead;
        }
        size_t left=n;
        for(;left>3*block;left-=block,src+=block) {
            for(size_t j=0;j<lanes;++j)
                _mm_prefetch(reinterpret_cast<const char*>(src+2*block+j*step),_MM_HINT_T0);
            for(size_t i=0;i<lanes;++i) {
                XXH3_accumulate_512(acc,src+i*step,key+i*XXH_SECRET_CONSUME_RATE);
            }
            XXH3_scrambleAcc(acc,key+keyEnd);
            if constexpr(stream) {
                // More than three units remain, including the alignment skew.
                for(size_t j=0;j<block;j+=32) {
                    const auto data=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(src+lead+j));
                    _mm256_stream_si256(reinterpret_cast<__m256i*>(dst+j),data);
                }
                dst+=block;
            }
        }
        // Keep the final stripe with the library, even for exact multiples.
        XXH3_hashLong_internal_loop(acc,src,left,key,sizeof(key),XXH3_accumulate,XXH3_scrambleAcc);
        if constexpr(stream) {
            std::memcpy(dst,src+lead,left-lead);
            _mm_sfence(); // Publish the payload before the caller writes its tag.
        }
        return XXH3_finalizeLong_64b(acc,key,n);
    }
    return XXH3_64bits_withSeed(p,n,seed);
}
std::uint64_t hash256(const void* p,std::size_t n,std::uint64_t seed) noexcept {
    return frameHash<false>(p,n,seed,nullptr);
}
std::uint64_t storeFrame256(unsigned char* dst,const unsigned char* src,
                            std::size_t n,std::uint64_t seed) noexcept {
    return frameHash<true>(src,n,seed,dst);
}
}

// Non-final AST blocks contain an integer number of XXH3 units. The
// last frame and the record end together, so they share a final stripe.
namespace fw3::ast::engine {
namespace {
constexpr size_t stripe=XXH_STRIPE_LEN;
constexpr size_t secretEnd=XXH_SECRET_DEFAULT_SIZE-stripe;
constexpr size_t stripes=secretEnd/XXH_SECRET_CONSUME_RATE;
constexpr size_t unit=stripe*stripes;
static_assert(unit==1024 && XXH_ACC_NB==8);
struct alignas(64) Acc {
    xxh_u64 v[XXH_ACC_NB]=XXH3_INIT_ACC;
    void add(const Acc& part) noexcept {
        for(unsigned i=0;i<XXH_ACC_NB;++i)v[i]+=part.v[i];
    }
    void scramble() noexcept { XXH3_scrambleAcc(v,XXH3_kSecret+secretEnd); }
    void last(const unsigned char* p) noexcept {
        XXH3_accumulate_512(v,p,XXH3_kSecret+secretEnd-XXH_SECRET_LASTACC_START);
    }
};
std::uint64_t finishPair(Acc& whole,Acc& frame,std::uint64_t* state,const unsigned char* stop,
                         const unsigned char* end,size_t size,bool final) noexcept {
    Acc tail;
    std::memset(tail.v,0,sizeof tail.v);
    XXH3_accumulate(tail.v,stop,XXH3_kSecret,(end-stop-1)/stripe);
    whole.add(tail);
    frame.add(tail);
    frame.last(end-stripe);
    if(final) {
        whole.last(end-stripe);
    } else {
        // A full internal unit uses the regular key for its last stripe.
        XXH3_accumulate_512(whole.v,end-stripe,XXH3_kSecret+(stripes-1)*XXH_SECRET_CONSUME_RATE);
        whole.scramble();
    }
    std::memcpy(state,whole.v,sizeof whole.v);
    return XXH3_finalizeLong_64b(frame.v,XXH3_kSecret,size);
}
template<bool restore,bool copy>
std::uint64_t digestPair(std::uint64_t* state,const unsigned char* input,size_t size,
                         bool first,bool final,unsigned char* dst) noexcept {
    Acc whole,frame;
    if(!first)std::memcpy(whole.v,state,sizeof whole.v);
    // Copy stored data in cache-sized tiles. Hash the original input on
    // encode, and the bytes actually written to the destination on decode.
    const unsigned char* src=restore?dst:input;
    const auto stop=src+((size-1)/unit)*unit;
    const auto end=src+size;
    constexpr size_t tile=restore?64*1024:8*1024;
    static_assert(tile%unit==0);
    for(;;) {
        const auto left=size_t(end-src);
        const auto length=copy && left>tile?tile:left;
        if constexpr(copy) {
            std::memcpy(dst,input,length);
            input+=length;
            dst+=length;
        }
        const auto until=length==left?stop:src+length;
        for(;src<until;src+=unit) {
            Acc part{};
            std::memset(part.v,0,sizeof part.v);
            XXH3_accumulate(part.v,src,XXH3_kSecret,stripes);
            whole.add(part);
            frame.add(part);
            whole.scramble();
            frame.scramble();
        }
        if(length==left)break;
    }
    return finishPair(whole,frame,state,stop,end,size,final);
}
}
// Stored frames expose the same bytes to all three checks. Keep the seeded
// tag independent, but feed it from the same cache lines as the other two.
bool verifyStored256(std::uint64_t* state,const unsigned char* input,size_t size,
                     bool first,bool final,std::uint64_t seed,std::uint64_t expectedTag,
                     std::uint64_t expectedFrame) noexcept {
    Acc whole,frame,tag;
    if(!first)std::memcpy(whole.v,state,sizeof whole.v);
    XXH_ALIGN(XXH_SEC_ALIGN) xxh_u8 key[XXH_SECRET_DEFAULT_SIZE];
    XXH3_initCustomSecret(key,seed);
    const auto end=input+size;
    const auto stop=input+((size-1)/unit)*unit;
    for(auto src=input;src<stop;src+=unit) {
        if(stop-src>2*unit)for(size_t i=0;i<unit;i+=stripe)
            _mm_prefetch(reinterpret_cast<const char*>(src+2*unit+i),_MM_HINT_T0);
        Acc part;
        std::memset(part.v,0,sizeof part.v);
        for(size_t i=0;i<stripes;++i) {
            XXH3_accumulate_512(part.v,src+i*stripe,XXH3_kSecret+i*XXH_SECRET_CONSUME_RATE);
            XXH3_accumulate_512(tag.v,src+i*stripe,key+i*XXH_SECRET_CONSUME_RATE);
        }
        whole.add(part);
        frame.add(part);
        whole.scramble();
        frame.scramble();
        XXH3_scrambleAcc(tag.v,key+secretEnd);
    }
    XXH3_hashLong_internal_loop(tag.v,stop,end-stop,key,sizeof(key),XXH3_accumulate,XXH3_scrambleAcc);
    return XXH3_finalizeLong_64b(tag.v,key,size)==expectedTag &&
           finishPair(whole,frame,state,stop,end,size,final)==expectedFrame;
}
// A non-final block contributes only regular units. The final stripe is
// handled once by digestPair or digestTail256 at the end of the record.
void digestUnits256(std::uint64_t* state,const unsigned char* src,size_t size,bool first) noexcept {
    Acc whole;
    if(!first)std::memcpy(whole.v,state,sizeof whole.v);
    for(size_t i=0;i<size;i+=unit) {
        XXH3_accumulate(whole.v,src+i,XXH3_kSecret,stripes);
        whole.scramble();
    }
    std::memcpy(state,whole.v,sizeof whole.v);
}
std::uint64_t digestPair256(std::uint64_t* state,const unsigned char* src,size_t size,
                            bool first,bool final,unsigned char* dst,bool restore) noexcept {
    if(restore)return digestPair<true,true>(state,src,size,first,final,dst);
    if(dst)return digestPair<false,true>(state,src,size,first,final,dst);
    return digestPair<false,false>(state,src,size,first,final,nullptr);
}
std::uint64_t digestTail256(const std::uint64_t* state,const unsigned char* data,size_t size,size_t done) noexcept {
    Acc whole;
    std::memcpy(whole.v,state,sizeof whole.v);
    if(size==done)return XXH3_finalizeLong_64b(whole.v,XXH3_kSecret,size);
    if(size-done<=stripe)whole.last(data+size-stripe);
    else XXH3_hashLong_internal_loop(whole.v,data+done,size-done,XXH3_kSecret,
                                    XXH_SECRET_DEFAULT_SIZE,XXH3_accumulate,XXH3_scrambleAcc);
    return XXH3_finalizeLong_64b(whole.v,XXH3_kSecret,size);
}
}
