#include "internal.hpp"
#define XXH_INLINE_ALL
#include <xxhash.h>
#ifdef AST_MATCH_LAB
#include "finder.hpp"
#include <charconv>
#include <chrono>
#endif
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <random>
#include <vector>
#include <fstream>
#include <string_view>
using namespace fw3::ast::engine;
using Buffer=std::vector<Byte>;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"line %d: %s\n",__LINE__,#x); std::exit(1); } } while(false)

static void repeatTests() {
    using fw3::ast::Repeat;
    Engine encoder,decoder;
    Buffer raw(limit),frame(limit+header),out(limit);
    std::mt19937 rng(371);
    auto run=[&](Input data,std::span<const Repeat> spans,Recipe recipe) {
        auto result=encoder.encode(recipe,data,frame,nullptr,spans);
        CHECK(result && result.bytes<=data.size()+header);
        CHECK(decoder.decode(Input(frame).first(result.bytes),out));
        CHECK(std::equal(data.begin(),data.end(),out.begin()));
    };
    for(unsigned n:{384u,65536u,131071u,131072u,131073u,262144u,unsigned(limit)}) {
        for(auto& x:raw)x=Byte(rng());
        for(unsigned i=97;i<n;++i)raw[i]=raw[i-97];
        Repeat single{0,97,n-97};
        Input data=Input(raw).first(n);
        for(auto r:{Recipe::match,Recipe::fast_entropy,Recipe::entropy,Recipe::compact,
                    Recipe::balanced,Recipe::fast_code,Recipe::sparse_search}) {
            run(data,{&single,1},r);
            run(data,{},r);
        }
    }
    for(unsigned i=0;i<96;++i) {
        unsigned n=1024+rng()%(limit-1024);
        for(unsigned j=0;j<n;++j)raw[j]=Byte(rng());
        std::vector<Repeat> spans;
        for(unsigned pos=256;pos+64<n;) {
            unsigned length=std::min(n-pos,64u+unsigned(rng()%4096));
            unsigned from=rng()%pos;
            for(unsigned j=0;j<length;++j)raw[pos+j]=raw[from+j];
            spans.push_back({from,pos,length});
            pos+=length+rng()%3072;
        }
        run(Input(raw).first(n),spans,Recipe::compact);
        run(Input(raw).first(n),spans,Recipe::match);
    }
    std::fill(raw.begin(),raw.end(),Byte(1));
    auto reject=[&](std::initializer_list<Repeat> list) {
        CHECK(encoder.encode(Recipe::balanced,raw,frame,nullptr,{list.begin(),list.size()}).error==Error::invalid);
    };
    reject({{8,8,64}});
    reject({{12,8,64}});
    reject({{0,12,3}});
    reject({{0,UINT32_MAX,64}});
    reject({{0,32,UINT32_MAX}});
    reject({{0,32,64},{0,64,128}});
    raw[8]=0;
    reject({{0,8,64}});
    std::vector<Repeat> many;
    for(unsigned i=0;i<fw3::ast::repeatLimit;++i)many.push_back({16,256+i*64,64});
    run(raw,many,Recipe::fast_code);
    many.push_back({16,200000,64});
    CHECK(encoder.encode(Recipe::fast_code,raw,frame,nullptr,many).error==Error::invalid);
}

static void deferredStoreTests() {
    Engine engine;
    Buffer data(limit+3);
    std::mt19937 rng(843);
    for(auto& b:data)b=Byte(rng());
    for(std::size_t n:{0u,1u,262143u,262144u,262145u,786432u,1048575u,1048576u}) {
        auto input=Input(data).subspan(1,n);
        Buffer reference(n+header),packed(n+header+65,0xa5),out(n);
        CHECK(engine.encode(Recipe::store,input,reference));
        RecordDigest record(input);
        auto frame=Output(packed).subspan(17,n+header);
        CHECK(!Engine::prepareStored(input,frame.first(header-1),record));
        auto r=Engine::prepareStored(input,frame,record);
        CHECK(r && r.bytes==frame.size());
        CHECK(!Engine::finishStored(frame.first(frame.size()-1),input));
        frame[5]^=1;
        CHECK(!Engine::finishStored(frame,input));
        frame[5]^=1;
        if(n)CHECK(!Engine::finishStored(frame,frame.subspan(header)));
        CHECK(Engine::finishStored(frame,input));
        CHECK(std::equal(frame.begin(),frame.end(),reference.begin()));
        CHECK(packed[16]==0xa5 && packed[17+frame.size()]==0xa5);
        CHECK(engine.decode(frame,out));
        CHECK(std::equal(input.begin(),input.end(),out.begin()));
    }
}

int main(int argc,char** argv) {
    deferredStoreTests();
#ifdef AST_MATCH_LAB
    if(argc>=2 && std::string_view(argv[1]).starts_with("--finder=")) {
        auto arg=std::string_view(argv[1]).substr(9);
        unsigned mode=0;
        auto parsed=std::from_chars(arg.data(),arg.data()+arg.size(),mode);
        CHECK(parsed.ec==std::errc{} && parsed.ptr==arg.data()+arg.size() && mode<finder::variants);
        finder::select(mode);
        ++argv;
        --argc;
    }
#endif
    Engine encoder,decoder;
    constexpr Recipe recipes[]{Recipe::store,Recipe::match,Recipe::fast_entropy,Recipe::entropy,Recipe::lz4,
        Recipe::compact,Recipe::balanced,Recipe::fast_code,Recipe::sparse_search};
    std::mt19937 rng(1138);
    Buffer raw(limit+1),frame(limit+header+1),out(limit+header+1);
    if(argc==2 && std::string_view(argv[1])=="--frame-tags") {
        for(auto& x:raw)x=Byte(rng());
        unsigned cases=0;
        for(unsigned base:{65536u,66560u,131072u,524288u,786432u,787456u,unsigned(limit)})
        for(int delta:{-1025,-1024,-1023,-65,-64,-63,-1,0,1,63,64,65,1023,1024,1025}) {
            const auto n=size_t(int(base)+delta);
            if(n>limit)continue;
            // End the unaligned frame at the allocation boundary for ASan.
            Buffer bytes(1+header+n);
            auto target=Output(bytes).subspan(1);
            auto input=Input(raw).subspan(1,n);
            CHECK(encoder.encode(Recipe::store,input,target));
            const auto seed=XXH3_64bits(target.data(),16);
            const auto tag=XXH3_64bits_withSeed(input.data(),n,seed);
            for(unsigned i=0;i<8;++i)CHECK(target[16+i]==Byte(tag>>(8*i)));
            CHECK(decoder.decode(target,out));
            CHECK(std::equal(input.begin(),input.end(),out.begin()));
            for(size_t pos:{size_t(16),header,header+1023,header+n-1025,header+n-1}) {
                target[pos]^=1;
                std::fill_n(out.begin(),n,Byte(0xa5));
                CHECK(decoder.decode(target,out).error==Error::checksum);
                CHECK(std::all_of(out.begin(),out.begin()+n,[](Byte x){return x==0xa5;}));
                target[pos]^=1;
            }
            ++cases;
        }
        // Check each integrity layer independently on a complete stored record.
        Buffer record(2*limit);
        for(auto& x:record)x=Byte(rng());
        CHECK(encoder.encode(Recipe::store,Input(record).first(limit),frame));
        for(unsigned tail:{1,1023,1024,1025,1087,1088,1089,2047,2048,2049,
                           3072,3073,4095,4096,4097,1048575,1048576}) {
            Buffer last(1+header+tail);
            auto target=Output(last).subspan(1);
            auto input=Input(record).subspan(limit,tail);
            CHECK(encoder.encode(Recipe::store,input,target));
            Input frames[]={Input(frame).first(header+limit),target};
            const auto digest=XXH3_64bits(record.data(),limit+tail);
            CHECK(Engine::verifyStored(frames,digest));
            CHECK(!Engine::verifyStored(frames,digest^1));
            for(auto p:{size_t(16),header,header+tail-1}) {
                target[p]^=1;
                CHECK(!Engine::verifyStored(frames,digest));
                target[p]^=1;
            }
            // A valid tag over a wrong declared frame checksum must still fail.
            target[8]^=1;
            auto tag=XXH3_64bits_withSeed(input.data(),tail,XXH3_64bits(target.data(),16));
            for(unsigned i=0;i<8;++i)target[16+i]=Byte(tag>>(8*i));
            CHECK(!Engine::verifyStored(frames,digest));
        }
        std::printf("%u frame tags matched\n",cases);
        return 0;
    }
    if(argc==2 && std::string_view(argv[1])=="--record-digest") {
        Buffer src(4*limit+64),dst(src.size()),regular(limit+header);
        for(auto& b:src)b=Byte(rng());
        // Exercise every destination alignment on both sides of the
        // streaming threshold, with an exact output span and guard bytes.
        Buffer guarded(limit+header+128);
        for(unsigned shift=0;shift<64;++shift) {
            for(size_t len:{size_t(768*1024-1),size_t(768*1024+shift),limit-shift}) {
                auto input=Input(src).subspan(63-shift,limit+len);
                auto block=input.last(len);
                RecordDigest enc(input);
                enc.includeCompleted(input.first(limit));
                std::fill(guarded.begin(),guarded.end(),Byte(0x57));
                auto dstFrame=Output(guarded).subspan(1+shift,header+len);
                auto plain=encoder.encode(Recipe::store,block,regular);
                auto r=encoder.encode(shift%2?Recipe::lz4:Recipe::store,block,dstFrame,nullptr,{},&enc);
                CHECK(plain && r && r.method==Method::store && r.bytes==plain.bytes);
                CHECK(std::equal(dstFrame.begin(),dstFrame.end(),regular.begin()));
                CHECK(guarded[shift]==0x57 && guarded[1+shift+header+len]==0x57);
                CHECK(enc.finish()==Engine::digest(input));
            }
        }
        for(size_t i=limit;i<2*limit;++i)src[i]=src[i%337];
        for(unsigned tail:{1,2,31,63,64,65,127,1023,1024,1025,1087,1088,1089,
                           2047,2048,2049,8191,8192,8193,65535,65536,65537,524287,1048575,1048576}) {
            const auto n=3*limit+tail;
            const auto input=Input(src).subspan(tail%32,n);
            const auto output=Output(dst).subspan(1+tail%31,n);
            const auto expected=Engine::digest(input);
            for(unsigned skip=0;skip<21;++skip) {
                RecordDigest enc(input),dec(output);
                for(size_t i=0;i<n;i+=limit) {
                    auto block=input.subspan(i,std::min(limit,n-i));
                    auto target=output.subspan(i,block.size());
                    const auto recipe=i==limit?Recipe::fast_code:Recipe::store;
                    auto plain=encoder.encode(recipe,block,regular);
                    // 0..4 exercise unreported gaps. 5..20 cover every
                    // combination of reported and directly encoded blocks.
                    const bool report=skip>=5 && ((skip-5) & (1u<<(i/limit)));
                    const bool share=skip<5?i/limit!=skip:!report;
                    auto r=encoder.encode(recipe,block,frame,nullptr,{},share?&enc:nullptr);
                    CHECK(plain && r && plain.bytes==r.bytes && plain.digest==r.digest);
                    CHECK(std::equal(frame.begin(),frame.begin()+r.bytes,regular.begin()));
                    if(share && (skip==4 || skip==6) && r.method==Method::store) {
                        // Reject a damaged payload before copying or advancing
                        // the record, then retry with the same digest state.
                        std::fill(target.begin(),target.end(),Byte(0xc7));
                        frame[r.bytes-1]^=1;
                        CHECK(decoder.decode(Input(frame).first(r.bytes),target,&dec).error==Error::checksum);
                        CHECK(std::all_of(target.begin(),target.end(),[](Byte b){return b==0xc7;}));
                        frame[r.bytes-1]^=1;
                    }
                    auto d=decoder.decode(Input(frame).first(r.bytes),target,share?&dec:nullptr);
                    CHECK(d && d.digest==plain.digest && d.bytes==block.size());
                    if(report) {
                        enc.includeCompleted(block);
                        dec.includeCompleted(target);
                        enc.includeCompleted(block); // A repeated report must be ignored.
                        dec.includeCompleted(target);
                    }
                }
                CHECK(enc.finish()==expected && dec.finish()==expected);
                CHECK(enc.finish()==expected && dec.finish()==expected); // Non-consuming finalization.
                CHECK(std::equal(input.begin(),input.end(),output.begin()));
            }
        }
        return 0;
    }
#ifdef AST_MATCH_LAB
    if(finder::currentMode()>=finder::repeat128 && finder::currentMode()<=finder::local17) {
        using namespace finder;
        static_assert(balancedAdjustment(repeat128,131071,128)==0);
        static_assert(balancedAdjustment(repeat128,131072,63)==0);
        static_assert(balancedAdjustment(repeat128,131072,64)==-2);
        static_assert(balancedAdjustment(repeatTiered,131072,127)==-1);
        static_assert(balancedAdjustment(repeatTiered,131072,128)==-2);
        static_assert(balancedAdjustment(repeat64,limit,512)==-3);
        static_assert(gapHashLog(localHalf,limit,512,limit/2-1,0)==0);
        static_assert(gapHashLog(localHalf,limit,512,limit/2,128)==14);
        static_assert(gapHashLog(localQuarter,limit,512,limit/4,129)==0);
        static_assert(gapHashLog(localQuarter,limit,512,limit/4,128)==14);
        static_assert(gapHashLog(local15,limit,512,limit/4,128)==15);
        static_assert(gapHashLog(local16,limit,512,limit/4,128)==16);
        static_assert(gapHashLog(local17,limit,512,limit/4,128)==17);
        std::mt19937 gen(181);
        for(auto& b:raw)b=Byte(gen()%37);
        std::vector<fw3::ast::Repeat> spans;
        for(unsigned i=1;i<=fw3::ast::repeatLimit;++i) {
            std::copy_n(raw.begin()+(i-1)*500,320,raw.begin()+i*500);
            spans.push_back({500*(i-1),500*i,320});
        }
        Buffer fresh(limit+header);
        const auto data=Input(raw).first(limit);
        for(unsigned count:{0u,511u,512u,1024u,1023u,0u,2048u,1u}) {
            auto runs=std::span(spans).first(count);
            auto r=encoder.encode(Recipe::balanced,data,frame,nullptr,runs);
            auto f=Engine{}.encode(Recipe::balanced,data,fresh,nullptr,runs);
            CHECK(r && f && r.bytes==f.bytes && std::equal(frame.begin(),frame.begin()+r.bytes,fresh.begin()));
            auto d=decoder.decode(Input(frame).first(r.bytes),out);
            CHECK(d && d.bytes==limit && std::equal(data.begin(),data.end(),out.begin()));
            if(count==2048) {
                auto a=encoder.encode(Recipe::fast_code,data,frame);
                auto b=Engine{}.encode(Recipe::fast_code,data,fresh);
                CHECK(a && b && a.bytes==b.bytes && std::equal(frame.begin(),frame.begin()+a.bytes,fresh.begin()));
            }
        }
    }
    if(argc==2 && std::string_view(argv[1])=="--store-sizes") {
        // Rotate the decoder only. Use a working set larger than the last
        // level cache and compare all decoded bytes outside the timer.
        constexpr unsigned total=32u<<20;
        Buffer input(total),frames(total+header*512),decoded(total);
        for(auto& x:input)x=Byte(rng());
        std::puts("size,trial,mode,bytes,us");
        for(unsigned kib:{64,128,256,384,512,640,768,896,1024}) {
            const auto n=kib*1024u,count=total/n;
            finder::select(finder::extraBits);
            for(unsigned j=0;j<count;++j) {
                auto r=encoder.encode(Recipe::store,Input(input).subspan(n*j,n),
                                      Output(frames).subspan((n+header)*j,n+header));
                CHECK(r && r.bytes==n+header);
            }
            constexpr unsigned variants[]={finder::extraBits,finder::tile16,finder::tile64,finder::tile256};
            for(unsigned trial=0;trial<=12;++trial)for(unsigned k=0;k<4;++k) {
                const auto mode=variants[(trial+k)%4];
                finder::select(mode);
                const auto start=std::chrono::steady_clock::now();
                for(unsigned j=0;j<count;++j) {
                    auto r=decoder.decode(Input(frames).subspan((n+header)*j,n+header),
                                          Output(decoded).subspan(n*j,n));
                    CHECK(r && r.bytes==n);
                }
                const auto elapsed=std::chrono::steady_clock::now()-start;
                CHECK(std::equal(input.begin(),input.begin()+n*count,decoded.begin()));
                std::printf("%u,%u,%u,%u,%.3f\n",kib,trial,100+mode,n*count,
                            std::chrono::duration<double,std::micro>(elapsed).count());
            }
        }
        return 0;
    }
#endif
    if(argc==2 && std::string_view(argv[1])=="--store-tiles") {
        for(auto& x:raw)x=Byte(rng());
        Buffer reference(frame.size());
        for(unsigned groups:{1,3,4,7,8,20}) {
            Engine parallel(groups);
            Buffer guarded(limit+header+65);
            for(unsigned base:{256u*1024,512u*1024,unsigned(limit)})
            for(unsigned shift=0;shift<64;++shift) {
                size_t n=base==limit?limit-shift:base+shift-1;
                auto input=Input(raw).subspan(1,n);
                auto expected=encoder.encode(Recipe::store,input,reference);
                auto output=Output(guarded).subspan(1+shift,n+header);
                guarded[shift]=guarded[1+shift+output.size()]=0xb7;
                auto r=parallel.encode(shift%2?Recipe::lz4:Recipe::store,input,output);
                CHECK(expected && r && r.method==Method::store && r.bytes==expected.bytes);
                CHECK(std::equal(output.begin(),output.end(),reference.begin()));
                CHECK(guarded[shift]==0xb7 && guarded[1+shift+output.size()]==0xb7);
                CHECK(decoder.decode(output,out) && std::equal(input.begin(),input.end(),out.begin()));
            }
        }
        for(auto n:{65535u,65536u,65537u,81919u,131071u,131072u,262144u,262145u,
                    524287u,524288u,524289u,655359u,655360u,655361u,
                    786431u,786432u,786433u,unsigned(limit)}) {
            auto input=Input(raw).subspan(1,n);
#ifdef AST_MATCH_LAB
            finder::select(finder::extraBits);
#endif
            auto expected=encoder.encode(Recipe::store,input,reference);
            CHECK(expected);
#ifdef AST_MATCH_LAB
            for(auto mode:{finder::tile16,finder::tile64,finder::tile256,finder::restore64,
                           finder::largeRestore,finder::tieredRestore,finder::denseRestore}) {
                finder::select(mode);
#else
            {
#endif
                auto target=Output(frame).subspan(1,n+header);
                auto result=encoder.encode(Recipe::store,input,target);
                CHECK(result && result.bytes==expected.bytes && result.digest==expected.digest);
                CHECK(std::equal(target.begin(),target.end(),reference.begin()));
                auto restored=decoder.decode(target,Output(out).subspan(1,n));
                CHECK(restored && restored.bytes==n && std::equal(input.begin(),input.end(),out.begin()+1));
                target.back()^=1;
                std::fill(out.begin(),out.end(),Byte(0xa5));
                CHECK(decoder.decode(target,out).error==Error::checksum);
                CHECK(std::all_of(out.begin(),out.end(),[](Byte b){return b==0xa5;}));
            }
        }
        return 0;
    }
#ifdef AST_MATCH_LAB
    if(argc==2 && std::string_view(argv[1])=="--sequence-bits") {
        CHECK(finder::verifyBits());
        return 0;
    }
    if(argc==2 && std::string_view(argv[1])=="--symbol-codes") {
        CHECK(finder::verifySymbols());
        return 0;
    }
    if(argc==2 && std::string_view(argv[1])=="--emit-boundaries") {
        // Vary the incompressible prefix, long match and final block tail.
        // Exact-size buffers let ASan catch even a one-byte input overread.
        for(unsigned prefix:{1u,7u,8u,9u,15u,16u,17u,65534u,65535u,65536u,65537u})
        for(unsigned n:{65538u,65539u,65540u,131071u,131072u,131073u,131089u}) {
            Buffer data(n);
            for(unsigned i=0;i<prefix;++i)data[i]=Byte(rng());
            for(unsigned i=prefix;i<n;++i)data[i]=data[i-prefix];
            for(auto recipe:{Recipe::fast_code,Recipe::compact}) {
                Buffer expected;
                for(auto mode:{finder::skipProbe,finder::shortCopy,finder::packedSeq,finder::packedShort,
                               finder::symbolLookup,finder::countTwo,finder::countFour,
                               finder::nativeCount,finder::smallTable,finder::pairCount,
                               finder::extraBits,finder::splitBits,finder::pairedBits,
                               finder::boundedBits,finder::boundedPair,finder::boundedNative,
                               finder::sharedWord,finder::sharedCheck,finder::sharedIndex,
                               finder::reverseWord,finder::reverseGuard,finder::reverseClamp,
                               finder::validBranch,finder::validPair,finder::localFallback}) {
                    finder::select(mode);
                    auto r=encoder.encode(recipe,data,frame);
                    CHECK(r);
                    if(expected.empty())expected.assign(frame.begin(),frame.begin()+r.bytes);
                    CHECK(r.bytes==expected.size() && std::equal(expected.begin(),expected.end(),frame.begin()));
                    auto restored=decoder.decode(Input(frame).first(r.bytes),out);
                    CHECK(restored && restored.bytes==n && std::equal(data.begin(),data.end(),out.begin()));
                }
            }
        }
        return 0;
    }
    // Exercise the two target matchers without a file planner. Rotate
    // candidates through every position and verify the actual frame bytes.
    const std::string_view probe=argc==2?argv[1]:"";
    static_assert(finder::feedbackStride(finder::denseStride,8192,1000,1000)==2);
    static_assert(finder::feedbackStride(finder::sparseStride,8192,6200,40)==6);
    static_assert(finder::feedbackStride(finder::longStride,8192,100,100)==5);
    static_assert(!finder::allowWide(finder::fewShort,0,7));
    static_assert(finder::allowWide(finder::rareShort,8,64));
    static_assert(!finder::allowWide(finder::rareShort,9,64));
    static_assert(finder::allowWide(finder::fewShort,16,64));
    struct Probe {
        std::string_view name;
        unsigned ids[5];
        size_t count;
    };
    constexpr Probe probes[]={
        {"--probe-pairs",{finder::skipProbe,finder::lookahead,finder::parallelPair,finder::pipelinedPair,finder::delayedProbe},5},
        {"--probe-emit",{finder::skipProbe,finder::shortCopy,finder::packedSeq,finder::packedShort},4},
        {"--probe-symbols",{finder::packedSeq,finder::symbolLookup,finder::countTwo,finder::countFour},4},
        {"--probe-count",{finder::packedSeq,finder::countTwo,finder::nativeCount,finder::smallTable,finder::pairCount},5},
        {"--probe-bits",{finder::packedSeq,finder::extraBits,finder::splitBits,finder::pairedBits},4},
        {"--probe-bound",{finder::packedSeq,finder::extraBits,finder::boundedBits,finder::boundedPair,finder::boundedNative},5},
        {"--probe-reverse",{finder::extraBits,finder::reverseWord,finder::reverseGuard,finder::reverseClamp},4},
        {"--probe-valid",{finder::extraBits,finder::validBranch,finder::validPair,finder::localFallback},4},
        {"--probe-key",{finder::extraBits,finder::sharedWord,finder::sharedCheck,finder::sharedIndex},4},
        {"--probe-insert",{finder::extraBits,finder::onlyStart,finder::onlyEnd,finder::noInterior},4},
        {"--probe-table",{finder::extraBits,finder::twiceHash,finder::quadHash,finder::eightHash},4},
        {"--probe-half",{finder::extraBits,finder::halfHash,finder::halfShort,finder::halfFour},4},
        {"--probe-stride",{finder::extraBits,finder::earlySkip,finder::fourStep,finder::fourSkip},4},
        {"--probe-feedback",{finder::extraBits,finder::longStride,finder::sparseStride,finder::denseStride},4},
        {"--probe-once",{finder::extraBits,finder::onceStride,finder::onceTight,finder::onceWide},4},
        {"--probe-shorts",{finder::extraBits,finder::rareShort,finder::fewShort,finder::protectShort},4},
        {"--probe-tile",{finder::extraBits,finder::tile16,finder::tile64,finder::tile256},4},
        {"--probe-restore",{finder::extraBits,finder::largeRestore,finder::tieredRestore,finder::denseRestore},4},
        {"--probe-path",{finder::extraBits,finder::fastSeven,finder::compactEight,finder::fastEight},4},
        {"--probe-wide",{finder::extraBits,finder::longerKey,finder::longestKey,finder::longerTwice},4},
    };
    for(const auto& entry:probes)if(probe==entry.name) {
        const std::span<const unsigned> modes(entry.ids,entry.count);
        const bool variable=modes[1]>=finder::earlySkip;
        std::puts("recipe,pattern,trial,mode,bytes,us");
        for(auto recipe:{Recipe::fast_code,Recipe::compact})for(unsigned pattern:{0,1,2}) {
            for(unsigned i=0;i<limit;++i) {
                const unsigned period=pattern==0?127:pattern==1?8191:65521;
                raw[i]=i<period || (i%32)<(pattern==0?2u:pattern==1?12u:25u)
                       ?Byte(rng()):raw[i-period];
            }
            Buffer expected;
            for(unsigned trial=0;trial<=3*std::size(modes);++trial)for(unsigned j=0;j<std::size(modes);++j) {
                unsigned mode=modes[(trial+j)%std::size(modes)];
                finder::select(mode);
                const auto start=std::chrono::steady_clock::now();
                auto r=encoder.encode(recipe,Input(raw).first(limit),frame);
                auto elapsed=std::chrono::steady_clock::now()-start;
                CHECK(r);
                if(variable) {
                    auto restored=decoder.decode(Input(frame).first(r.bytes),out);
                    CHECK(restored && restored.bytes==limit && std::equal(raw.begin(),raw.begin()+limit,out.begin()));
                } else {
                    if(expected.empty())expected.assign(frame.begin(),frame.begin()+r.bytes);
                    CHECK(r.bytes==expected.size() && std::equal(expected.begin(),expected.end(),frame.begin()));
                }
                std::printf("%s,%u,%u,%u,%zu,%.3f\n",recipe==Recipe::compact?"compact":"fast",
                    pattern,trial,100+mode,r.bytes,std::chrono::duration<double,std::micro>(elapsed).count());
            }
        }
        return 0;
    }
#endif
    // Optional cross-build fixtures, including long overlapping copies.
    if (argc==3) {
        const bool write=std::string_view(argv[1])=="--write";
        CHECK(write || std::string_view(argv[1])=="--verify");
        std::fstream stream(argv[2],std::ios::binary |
            (write ? std::ios::out|std::ios::trunc : std::ios::in));
        CHECK(stream);
        for (unsigned i=0;i<limit;++i) raw[i]=i%16384<4096 ? Byte(rng()) : raw[i-4096];
        for (auto recipe : recipes) {
            Byte prefix[4]{};
            if (write) {
                auto result=encoder.encode(recipe,Input(raw).first(limit),frame);
                CHECK(result);
                CHECK(result.method==(recipe==Recipe::store ? Method::store :
                    recipe==Recipe::match ? Method::match : recipe==Recipe::lz4 ? Method::lz4 : Method::zstd));
                for (unsigned k=0;k<4;++k) prefix[k]=Byte(result.bytes>>(8*k));
                CHECK(stream.write(reinterpret_cast<char*>(prefix),4));
                CHECK(stream.write(reinterpret_cast<char*>(frame.data()),result.bytes));
            } else {
                CHECK(stream.read(reinterpret_cast<char*>(prefix),4));
                std::size_t n=0;
                for (unsigned k=0;k<4;++k) n|=std::size_t(prefix[k])<<(8*k);
                CHECK(n<=header+limit && stream.read(reinterpret_cast<char*>(frame.data()),n));
                auto r=decoder.decode(Input(frame).first(n),out);
                CHECK(r && r.bytes==limit && std::equal(raw.begin(),raw.begin()+limit,out.begin()));
            }
        }
        if (!write) CHECK(stream.peek()==std::char_traits<char>::eof());
        std::printf("%zu cross-build frames OK\n",std::size(recipes));
        return 0;
    }
    CHECK(argc==1);
    repeatTests();
    unsigned rounds=0,corrupt=0;
    auto roundTrip=[&](std::size_t n, Recipe recipe) {
        Input src=Input(raw).first(n);
        auto packed=encoder.encode(recipe,src,frame);
        CHECK(packed && packed.bytes<=header+n && packed.digest==Engine::digest(src));
        auto data=Input(frame).first(packed.bytes);
        if(recipe==Recipe::match) {
            fw3::ast::MatchSeed seed{};
            if(n>=4)std::memcpy(&seed.word,src.data(),4);
            auto other=encoder.encode(recipe,src,out,&seed);
            CHECK(other && other.bytes==packed.bytes && std::equal(data.begin(),data.end(),out.begin()));
            seed.word^=0x13579bdf;
            other=encoder.encode(recipe,src,out,&seed);
            Buffer recovered(n);
            CHECK(other && decoder.decode(Input(out).first(other.bytes),recovered));
            CHECK(std::equal(src.begin(),src.end(),recovered.begin()));
        }
        std::fill_n(out.begin(),n+1,Byte(0xaa));
        auto restored=decoder.decode(data,out);
        CHECK(restored && restored.bytes==n && restored.method==packed.method && restored.digest==packed.digest);
        CHECK(std::equal(src.begin(),src.end(),out.begin()) && out[n]==0xaa);
        if (n) CHECK(decoder.decode(data,Output(out).first(n-1)).error==Error::buffer);
        CHECK(!decoder.decode(data.first(data.size()-1),out));
        CHECK(!decoder.decode(Input(frame).first(data.size()+1),out));
        const auto i=rng()%packed.bytes;
        const Byte bit=Byte(1u<<(rng()%8));
        frame[i]^=bit;
        CHECK(!decoder.decode(data,out));
        frame[i]^=bit;
        ++rounds;
        return packed;
    };
#ifdef AST_MATCH_LAB
    static_assert(finder::distanceLimit(0)==16381 && finder::distanceLimit(1)==8189);
    // A four-byte copy followed by a mismatch, or by a fifth equal byte.
    for(unsigned distance : {8188,8189,8190,16380,16381,16382}) {
        for(unsigned n : {4,5}) {
            for(unsigned i=0;i<distance*2;++i)raw[i]=Byte(rng());
            for(unsigned i=0;i+8<distance;i+=12) {
                std::copy_n(raw.begin()+i,n,raw.begin()+i+distance);
                raw[i+distance+n]=Byte(raw[i+n]^1);
            }
            for(auto r : {Recipe::fast_code,Recipe::compact})roundTrip(distance*2,r);
        }
    }
    // Force long literals and matches across the 16-bit sequence fields,
    // with overlapping repeats and short tails at the block boundary.
    for(unsigned period : {1,3,4,5,8,31,4093,65537}) {
        for(unsigned i=0;i<period;++i)raw[i]=Byte(rng());
        for(unsigned i=period;i<131105;++i)raw[i]=raw[i-period];
        for(unsigned tail=0;tail<=32;++tail)
            for(auto r : {Recipe::fast_code,Recipe::compact,Recipe::balanced,Recipe::fast_entropy})
                roundTrip(131072+tail,r);
    }
#endif
    for (unsigned t=0;t<1500;++t) {
        const std::size_t n=t<512 ? t : t<520 ? limit-(t-512) : rng()%16384;
        unsigned period=1+rng()%4096;
        for (std::size_t i=0;i<n;++i) {
            raw[i]=Byte(rng());
            if (t%4==0) raw[i]=Byte(t);
            if (t%4==1 && i>=period) raw[i]=raw[i-period];
            if (t%4==2 && i>=16 && rng()%8) raw[i]=raw[i-16];
        }
        for (auto r : recipes)
            roundTrip(n,r);
    }
    // Switching profiles and reusing the same one must match a clean context.
    for(auto recipe:recipes) {
        for(unsigned j=0;j<4;++j) {
            auto n=std::size_t(32768)<<j;
            for(std::size_t i=0;i<n;++i)raw[i]=Byte(j%2 ? i%31 : rng());
            Engine fresh;
            auto a=encoder.encode(recipe,Input(raw).first(n),frame);
            auto b=fresh.encode(recipe,Input(raw).first(n),out);
            CHECK(a && b && a.bytes==b.bytes && a.digest==b.digest);
            CHECK(std::equal(frame.begin(),frame.begin()+a.bytes,out.begin()));
        }
    }
    for (unsigned d : {1,2,3,4,7,8,255,256,65535,65536,100001}) {
        for (unsigned i=0;i<d;++i) raw[i]=Byte(rng());
        for (std::size_t i=d;i<limit;++i) raw[i]=raw[i%d];
        CHECK(roundTrip(limit,Recipe::match).method==Method::match);
    }
    CHECK(encoder.encode(Recipe::match,raw,frame).error==Error::too_large);
    CHECK(encoder.encode(Recipe::match,Input(frame).first(8),frame).error==Error::overlap);
    CHECK(encoder.encode(Recipe::store,{},Output(out).first(header-1)).error==Error::buffer);
    CHECK(!encoder.encode(Recipe(255),{},frame));
    for (auto recipe : recipes) {
        std::fill_n(raw.begin(),2048,Byte(25));
        auto result=roundTrip(2048,recipe);
        Input data=Input(frame).first(result.bytes);
        CHECK(decoder.decode(data,frame).error==Error::overlap);
        for (std::size_t j=0;j<data.size();++j) {
            frame[j]^=1;
            CHECK(!decoder.decode(data,out));
            frame[j]^=1;
            CHECK(!decoder.decode(data.first(j),out));
            corrupt+=2;
        }
    }
    // Bypass the frame tag to exercise the token parser on malformed streams.
    // Independent token vectors: distance one, repeated offset, raw tail.
    const Byte good[]{0x21,'a',1,0,0x20,'b'};
    CHECK(detail::unpack(good,Output(out).first(10)));
    CHECK(std::all_of(out.begin(),out.begin()+9,[](Byte b){return b=='a';}) && out[9]=='b');
    const Byte badDistance[]{1,0}, overflow[]{0xe0,255,255,255,1};
    CHECK(!detail::unpack(badDistance,Output(out).first(32)));
    CHECK(!detail::unpack(overflow,Output(out).first(32)));
    for (unsigned k=0;k<50000;++k) {
        const auto n=rng()%128;
        for (unsigned i=0;i<n;++i) raw[i]=Byte(rng());
        auto size=1+rng()%512;
        // Exact allocations allow ASan to catch speculative overreads too.
        Buffer tiny(raw.begin(),raw.begin()+n),target(size);
        (void)detail::unpack(tiny,target);
    }
    std::printf("%u round trips, %u mutations/truncations, 50000 token probes OK\n",rounds,corrupt);
}
