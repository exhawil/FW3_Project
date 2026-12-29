#include "dispatch.hpp"
#include "records.hpp"
#include <array>
#include <chrono>
using namespace fw3::ast::io;
namespace fs=std::filesystem;
int main() {
    for(unsigned width:{1u,2u,8u,20u}) {
        std::array<std::atomic<unsigned>,513> counts{};
        std::atomic<unsigned> contexts{};
        dispatch(counts.size(),width,1024,4096,[&] {
            ++contexts;
            return [&](std::size_t i){++counts.at(i);};
        });
        if(contexts>std::min(width,4u))return 1;
        for(auto& n:counts)if(n!=1)return 2;
        try {
            dispatch(513,width,1,64,[]{return [](std::size_t i){if(i==5)throw 42;};});
            return 3;
        }catch(int e){if(e!=42)return 4;}
    }
    auto path=fs::path("io-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    File out(path,File::Mode::create);
    dispatch(200,8,1,8,[&]{return [&](std::size_t i){
        std::array<std::uint8_t,513> b;
        b.fill(std::uint8_t(i));
        out.write(i*b.size(),b);
    };});
    out.close();
    try {File second(path,File::Mode::create);return 5;} catch(const std::system_error&) {}
    for(auto mode:{File::Mode::read,File::Mode::parallel_read}) {
        File in(path,mode);
        dispatch(200,8,1,8,[&]{return [&](std::size_t i){
            std::array<std::uint8_t,513> b;
            in.read(i*b.size(),b);
            for(auto c:b)if(c!=i)throw std::logic_error("offset");
        };});
        try {std::array<std::uint8_t,1> b;in.read(in.size(),b);return 6;}
        catch(const std::runtime_error&) {}
        in.close();
    }
    fs::remove(path);
    if(!fs::create_directory(path))return 7;
    auto src=[&](auto i){return path/("in-"+std::to_string(i));};
    auto dst=[&](auto i){return path/("out-"+std::to_string(i));};
    std::array<Record,146> index{};
    // Fill a window exactly, then force another split by one byte.
    auto length=[](std::size_t i)->std::size_t {
        switch(i) {
        case 1:return 4094;
        case 3:return 4093;
        case 145:return 4096;
        default:return i;
        }
    };
    for(std::size_t i=0;i<index.size();++i) {
        File input(src(i),File::Mode::create);
        std::vector<std::uint8_t> data(length(i),std::uint8_t(i));
        input.write(0,data);
        input.close();
    }
    auto encoder=[](View window,std::size_t offset,Data target) {
        auto history=window.first(offset);
        auto bytes=window.subspan(offset);
        target[0]=7;
        std::copy(bytes.begin(),bytes.end(),target.begin()+1);
        return std::pair{bytes.size()+1,(std::uint64_t(history.size())<<32)|bytes.size()};
    };
    auto decoder=[](Data window,std::size_t offset,View bytes,std::uint64_t expected) {
        auto history=window.first(offset);
        auto target=window.subspan(offset);
        if(history.size()!=(expected>>32) || bytes.size()!=target.size()+1 ||
           bytes[0]!=7 || std::uint32_t(expected)!=target.size())
            throw std::runtime_error("bad record");
        std::copy(bytes.begin()+1,bytes.end(),target.begin());
    };
    const Limits limits{4096,4120,0,1<<20,24};
    File archive(path/"archive",File::Mode::create);
    const auto end=collect(archive,0,index,limits,8,src,[&]{return &encoder;});
    if((index[2].digest>>32)!=4094 || (index[3].digest>>32)!=0 ||
       (index[4].digest>>32)!=0 || (index[24].digest>>32)!=0)return 16;
    archive.close();
    File reader(path/"archive",File::Mode::parallel_read);
    if(reader.size()!=end)return 8;
    auto run=[&] {restore(reader,0,index,limits,8,dst,[&]{return &decoder;});};
    ++index[1].offset;
    try {run();return 9;}catch(const std::runtime_error&) {}
    if(fs::exists(dst(0)))return 10;
    --index[1].offset;
    run();
    for(std::size_t i=0;i<index.size();++i) {
        File restored(dst(i),File::Mode::read);
        if(restored.size()!=length(i))return 11;
        std::vector<std::uint8_t> data(restored.size());
        restored.read(0,data);
        for(auto c:data)if(c!=i)return 12;
        restored.close();
        fs::remove(dst(i));
        fs::remove(src(i));
    }
    reader.close();
    fs::remove(path/"archive");
    // A later create collision must drain prior requests before the backing
    // memory goes out of scope, including when the ring has wrapped.
    const std::vector<std::uint8_t> payload(65537,0xa5);
    try {
        OutputBatch batch(true);
        for(unsigned i=0;i<25;++i)batch.submit(dst(i),payload);
        batch.submit(dst(0),std::span(payload).first(3));
        return 13;
    } catch(const std::system_error&) {}
    for(unsigned i=0;i<25;++i) {
        File f(dst(i),File::Mode::read);
        if(f.size()!=payload.size())return 14;
        std::vector<std::uint8_t> result(payload.size());
        f.read(0,result);
        if(result!=payload)return 15;
        f.close();
        fs::remove(dst(i));
    }
    // A create failure on the first ring wrap must drain all pending writes.
    {
        File existing(dst(4),File::Mode::create);
        existing.write(0,std::span(payload).first(1));
        existing.close();
    }
    try {
        OutputBatch batch(true);
        for(unsigned i=0;i<=4;++i)batch.submit(dst(i),payload);
        return 17;
    } catch(const std::system_error&) {}
    for(unsigned i=0;i<=4;++i) {
        File f(dst(i),File::Mode::read);
        if(f.size()!=(i==4?1:payload.size()))return 18;
        f.close();
        fs::remove(dst(i));
    }
    fs::remove(path);
}
