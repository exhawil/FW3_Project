#include "dispatch.hpp"
#include "records.hpp"
#include "resident_order.hpp"
#include "stream.hpp"
#include "tree.hpp"
#include <array>
#include <chrono>
#include <cstdio>
using namespace fw3::ast::io;
namespace fs=std::filesystem;
int main() {
    {
        std::array<std::uint8_t,8192> block{};
        for(std::size_t workers=0;workers<=20;++workers) {
            for(std::size_t count=0;count<=41;++count) {
                std::size_t calls=0;
                auto order=research::residentOrder(count,workers,[&](std::size_t i) {
                    ++calls;
                    return View(block).first(i%4==0?4095:4096+i);
                });
                if(count<=workers || count>=2*workers) {
                    if(!order.empty() || calls)return 86;
                    continue;
                }
                if(order.size()!=count || calls!=count)return 87;
                std::sort(order.begin(),order.end());
                for(std::size_t i=0;i<count;++i)if(order[i]!=i)return 88;
            }
        }
        auto ranked=research::residentOrder(4,3,[&](std::size_t i) {
            return View(block).first(i==3?8192:4096);
        });
        if(ranked!=std::vector<std::size_t>{3,0,1,2})return 89;
        if(research::residentCost(View(block).first(4095))!=0 ||
           research::residentCost(View(block).first(4096))!=4096)return 90;
        // The final word of the fourth window must participate. A byte
        // immediately after it must not change the estimate.
        constexpr auto last=(4096-256)*4/5+255;
        block[last]=1;
        const auto changed=research::residentCost(View(block).first(4096));
        if(changed<=4096)return 91;
        block[last+1]=1;
        if(research::residentCost(View(block).first(4096))!=changed)return 92;
        for(unsigned i=0;i<4;++i)for(unsigned j=0;j<64;++j) {
            const auto p=(4096-256)*(i+1)/5+j*4;
            block[p]=std::uint8_t(i*64+j);
        }
        if(research::residentCost(View(block).first(4096))!=0)return 93;
    }
    checkEnds(std::array<std::size_t,3>{2,5,6},6,3);
    for(auto cuts:std::array<std::array<std::size_t,3>,5>{{
        {0,3,6},{2,2,6},{2,4,5},{2,4,7},{1,5,6}}}) {
        try {checkEnds(cuts,6,3);return 80;}catch(const std::invalid_argument&) {}
    }
    for(std::size_t pieces=0;pieces<=32;++pieces)for(std::size_t runs=0;runs<=320;++runs) {
        std::size_t p=0,r=0;
        for(std::size_t k=0;k<pieces+runs;++k) {
            auto t=mixWork(k,pieces,runs);
            if(t.index!=(t.piece?p++:r++))return 78;
        }
        if(p!=pieces || r!=runs)return 79;
    }
    for(int failure:{-1,0,1,2}) {
        std::array<unsigned,2> slots{};
        std::array<std::atomic<unsigned>,257> results{};
        auto stage=[&](int phase) {
            return std::pair{3u,[&,phase]{return [&,phase](auto slot,auto ticket) {
                if(phase==failure && ticket==19)throw 17;
                if(!phase)slots.at(slot)=unsigned(ticket);
                if(phase==1)slots.at(slot)+=300;
                if(phase==2)++results.at(slots.at(slot)-300);
            };}};
        };
        try {
            stream(results.size(),slots.size(),stage(0),stage(1),stage(2));
            if(failure!=-1)return 30;
            for(auto& n:results)if(n!=1)return 31;
        }catch(int e){if(e!=17 || failure==-1)return 32;}
    }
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
    {
        auto root=path/"empty-stage";
        {EmptyStageGuard stage(root);}
        if(fs::exists(root))return 82;
        {
            EmptyStageGuard stage(root);
            try {EmptyStageGuard collision(root);return 83;}catch(const std::runtime_error&) {}
            if(!fs::create_directory(root/"untouched"))return 84;
        }
        if(!fs::remove(root/"untouched") || !fs::remove(root))return 85;
    }
    for(bool directory:{false,true}) {
        auto target=path/"published";
        StagedOutput stage(target);
        if(directory) {
            if(!fs::create_directory(stage.path()) || !fs::create_directory(target))return 22;
        } else {
            File work(stage.path(),File::Mode::create);
            work.write(0,std::array<std::uint8_t,1>{31});
            work.close();
            File collision(target,File::Mode::create);
            collision.close();
        }
        // Simulate a destination appearing after the initial existence check.
        try {stage.publish();return 23;}catch(const std::system_error&) {}
        if(!fs::exists(stage.path()) || !fs::is_empty(target))return 24;
        if(!fs::remove(target))return 25;
        try {stage.publish();}
        catch(const std::system_error& e) {
            if(e.code()!=std::errc::operation_not_supported)throw;
            if(fs::exists(target) || !fs::remove(stage.path()))return 29;
            std::fprintf(stderr,"exclusive publication unsupported on test volume\n");
            continue;
        }
        if(fs::exists(stage.path()) || !fs::exists(target))return 26;
        if(!directory && fs::file_size(target)!=1)return 27;
        if(!fs::remove(target))return 28;
    }
    // One operation spans more parents than the cache can retain. Names
    // repeat across directories, and several workers race on each parent.
    auto parent=[&](std::size_t i){return path/std::to_string(i);};
    auto leaf=[&](std::size_t i){return parent(i)/u8"data-\u03b1.bin";};
    for(unsigned i=0;i<72;++i) {
        if(!fs::create_directory(parent(i)))return 19;
        File f(leaf(i),File::Mode::create);
        const std::array<std::uint8_t,1> value{std::uint8_t(i)};
        f.write(0,value);
        f.close();
    }
    for(bool fixed:{false,true}) {
        std::vector<fs::path> preferred;
        if(fixed)for(unsigned i=8;i<72;++i)preferred.push_back(parent(i));
        InputDirectories directories(preferred);
        dispatch(72*4,8,1,8,[&]{return [&](std::size_t j) {
            const auto i=j/4;
            File f(leaf(i),File::Mode::read,&directories);
            std::array<std::uint8_t,1> value{};
            f.read(0,value);
            if(value[0]!=i)throw std::logic_error("wrong parent");
        };});
        if(!fixed)continue;
        fs::remove(leaf(0));
        try {File f(leaf(0),File::Mode::read,&directories);return 20;}
        catch(const std::system_error&) {}
    }
    for(unsigned i=0;i<72;++i) {
        if(i)fs::remove(leaf(i));
        if(!fs::remove(parent(i)))return 21;
    }
    auto src=[&](auto i){return path/("in-"+std::to_string(i));};
    auto dst=[&](auto i){return path/("out-"+std::to_string(i));};
    {
        auto a=path/"src",b=path/"dst";
        fs::create_directories(a/"parent"/"child");
        fs::create_directories(a/"other");
        // Directory creation can leave the parent's timestamp in transition.
        // Compare the two enumerations against explicit, distinct timestamps.
        auto fixed=std::chrono::floor<std::chrono::seconds>(Modified::clock::now())-std::chrono::hours(24);
        fs::last_write_time(a/"parent"/"child",fixed);
        fs::last_write_time(a/"parent",fixed+std::chrono::seconds(1));
        fs::last_write_time(a/"other",fixed+std::chrono::seconds(2));
        auto entries=enumerateTree(a);
        if(entries.size()!=3)return 38;
        for(const auto& e:entries)if(e.modified!=fs::last_write_time(a/e.relative))return 81;
        auto parallel=enumerateTree(a,8);
        if(parallel.size()!=entries.size())return 70;
        for(std::size_t i=0;i<entries.size();++i)
            if(parallel[i].relative!=entries[i].relative || parallel[i].modified!=entries[i].modified ||
               parallel[i].directory!=entries[i].directory || parallel[i].size!=entries[i].size) {
                for(auto* entry:{&entries[i],&parallel[i]})
                    std::fprintf(stderr,"%s dir=%d bytes=%llu time=%lld\n",entry->relative.string().c_str(),
                        int(entry->directory),(unsigned long long)entry->size,
                        (long long)entry->modified.time_since_epoch().count());
                return 71;
            }
        std::reverse(entries.begin(),entries.end());
        DirectoryPlan plan(entries);
        fs::create_directory(b);
        auto child=std::find_if(entries.begin(),entries.end(),[](const Entry& e) {
            return e.relative.filename()=="child";
        });
        if(child==entries.end())return 72;
        {
            auto duplicate=entries;
            duplicate.push_back(*child);
            try {DirectoryPlan bad(duplicate);return 74;}catch(const std::runtime_error&) {}
            try {DirectoryPlan orphan(std::span<const Entry>(&*child,1));return 75;}
            catch(const std::runtime_error&) {}
            DirectoryPlan collision(entries);
            try {collision.output(a,child-entries.begin());return 76;}
            catch(const std::runtime_error&) {}
            if(!fs::is_directory(a/"parent"/"child"))return 77;
        }
        dispatch(64,8,1,8,[&]{return [&](std::size_t) {
            if(plan.output(b,child-entries.begin())!=b/"parent"/"child")
                throw std::runtime_error("unexpected path");
        };});
        if(!fs::is_directory(b/"parent") || fs::exists(b/"other"))return 73;
        plan.finish(b,4);
        for(auto& e:entries)
            if(!e.directory || fs::last_write_time(b/e.relative)!=e.modified)return 39;
        for(auto p:{a,b}) {
            fs::remove(p/"parent"/"child");
            fs::remove(p/"parent");
            fs::remove(p/"other");
            fs::remove(p);
        }
    }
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
    auto baseTime=std::chrono::floor<std::chrono::seconds>(Modified::clock::now())-std::chrono::hours(24);
    auto stamp=[&](std::size_t i)->Modified{return baseTime+std::chrono::microseconds(i*1234);};
    auto run=[&] {restore(reader,0,index,limits,8,dst,[&]{return &decoder;},stamp,{},
        [](std::size_t i){return i/40;});};
    ++index[1].offset;
    try {run();return 9;}catch(const std::runtime_error&) {}
    if(fs::exists(dst(0)))return 10;
    --index[1].offset;
    run();
    for(std::size_t i=0;i<index.size();++i) {
        if(fs::last_write_time(dst(i))!=stamp(i))return 33;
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
    // Reversed physical order, uneven tails and a group of two small files.
    {
        std::array<std::uint64_t,2> sizes{8193,8192};
        std::array<Record,7> pieces{};
        std::array<unsigned,7> lengths{4096,4096,1,4096,4096,12,31};
        File a(path/"pieces",File::Mode::create);
        std::size_t tail=0;
        for(auto j:{4,3,5,6,2,1,0}) {
            std::vector<std::uint8_t> body(lengths[j]+1,std::uint8_t(j));
            body[0]=7;
            a.write(tail,body);
            pieces[j]={tail,std::uint32_t(body.size()),lengths[j],lengths[j]+(j==6?(12ull<<32):0)};
            tail+=body.size();
        }
        a.close();
        File r(path/"pieces",File::Mode::parallel_read);
        auto apply=[&](unsigned workers) {
            restore(r,0,pieces,limits,workers,dst,[&]{return &decoder;},stamp,sizes);
        };
        for(auto invalid:std::array<std::uint64_t,3>{8192,8194,UINT64_MAX}) {
            sizes[0]=invalid;
            try {apply(8);return 34;}catch(const std::runtime_error&) {}
            if(fs::exists(dst(0)))return 35;
        }
        sizes[0]=8193;
        restore(r,0,pieces,limits,8,nullptr,[&]{return &decoder;},nullptr,sizes);
        for(auto threads:{1u,8u}) {
            apply(threads);
            for(unsigned id=0;id<4;++id) {
                File f(dst(id),File::Mode::read);
                if(f.size()!=(id<2?sizes[id]:lengths[id+3]) || fs::last_write_time(dst(id))!=stamp(id))return 36;
                std::vector<std::uint8_t> data(f.size());
                f.read(0,data);
                for(unsigned j=0;j<data.size();++j)
                    if(data[j]!=(id?3+(id==1?j/4096:id):j/4096))return 37;
                f.close();
                fs::remove(dst(id));
            }
        }
        r.close();
        fs::remove(path/"pieces");
        for(unsigned id=0;id<4;++id) {
            File f(src(id),File::Mode::create);
            std::vector<std::uint8_t> data(id<2?sizes[id]:lengths[id+3],std::uint8_t(id+50));
            f.write(0,data);
            f.close();
        }
        File sink(path/"mixed",File::Mode::create);
        auto written=collect(sink,0,pieces,limits,8,src,[&]{return &encoder;},sizes);
        sink.close();
        File check(path/"mixed",File::Mode::parallel_read);
        if(check.size()!=written)return 40;
        restore(check,0,pieces,limits,8,dst,[&]{return &decoder;},stamp,sizes);
        check.close();
        for(unsigned id=0;id<4;++id) {
            File f(dst(id),File::Mode::read);
            std::vector<std::uint8_t> data(id<2?sizes[id]:lengths[id+3]);
            if(f.size()!=data.size())return 41;
            f.read(0,data);
            for(auto b:data)if(b!=id+50)return 42;
            f.close();
            fs::remove(src(id));
            fs::remove(dst(id));
        }
        fs::remove(path/"mixed");
    }
    // Identical slices can share a range, but the entire record must agree.
    {
        std::array<std::uint64_t,3> sizes{8192,8192,8192};
        std::array<Record,6> shared{};
        for(unsigned i=0;i<3;++i) {
            File f(src(i),File::Mode::create);
            std::vector<std::uint8_t> data(8192,42);
            if(i==2)data.back()=41;
            f.write(0,data);
            f.close();
        }
        File sink(path/"shared",File::Mode::create);
        auto size=collect(sink,0,shared,limits,8,src,[&]{return &encoder;},sizes);
        sink.close();
        if(size!=3*4097 || shared[0].offset!=shared[2].offset || shared[2].offset!=shared[4].offset ||
           shared[1].offset!=shared[3].offset || shared[3].offset==shared[5].offset)return 43;
        File reader(path/"shared",File::Mode::parallel_read);
        auto runShared=[&]{restore(reader,0,shared,limits,8,dst,[&]{return &decoder;},stamp,sizes);};
        auto valid=shared;
        for(unsigned fault=0;fault<4;++fault) {
            if(fault==0)++shared[2].digest;
            if(fault==1)--shared[2].stored;
            if(fault==2)++shared[2].offset;
            if(fault==3)shared[5].offset=shared[0].offset;
            try {runShared();return 44;}catch(const std::runtime_error&) {}
            if(fs::exists(dst(0)))return 45;
            shared=valid;
        }
        runShared();
        for(unsigned id=0;id<3;++id) {
            File f(dst(id),File::Mode::read);
            std::vector<std::uint8_t> data(8192);
            f.read(0,data);
            if(data.back()!=(id==2?41:42) || fs::last_write_time(dst(id))!=stamp(id))return 46;
            f.close();
            fs::remove(src(id));
            fs::remove(dst(id));
        }
        reader.close();
        fs::remove(path/"shared");
    }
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
