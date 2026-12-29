#include "internal.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
#include <fstream>
#include <string_view>
using namespace fw3::ast::engine;
using Buffer=std::vector<Byte>;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"line %d: %s\n",__LINE__,#x); std::exit(1); } } while(false)

int main(int argc,char** argv) {
    Engine encoder,decoder;
    constexpr Recipe recipes[]{Recipe::store,Recipe::match,Recipe::fast_entropy,Recipe::entropy,Recipe::lz4,
        Recipe::compact,Recipe::balanced,Recipe::fast_code,Recipe::sparse_search};
    std::mt19937 rng(1138);
    Buffer raw(limit+1),frame(limit+header+1),out(limit+1);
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
    unsigned rounds=0,corrupt=0;
    auto roundTrip=[&](std::size_t n, Recipe recipe) {
        Input src=Input(raw).first(n);
        auto packed=encoder.encode(recipe,src,frame);
        CHECK(packed && packed.bytes<=header+n && packed.digest==Engine::digest(src));
        auto data=Input(frame).first(packed.bytes);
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
