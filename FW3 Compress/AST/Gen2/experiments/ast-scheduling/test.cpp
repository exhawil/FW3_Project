#include "dispatch.hpp"
#include "records.hpp"
#include "resident_order.hpp"
#include "stream.hpp"
#include "tree.hpp"
#include <array>
#include <chrono>
#include <cstdio>
#include <string_view>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef far
#undef near
#endif
using namespace fw3::ast::io;
namespace fs=std::filesystem;
int main() {
#ifdef _WIN32
    {
        auto selected=[] {
            ULONG ids[64],n=0;
            if(!GetThreadSelectedCpuSets(GetCurrentThread(),ids,64,&n))throw 239;
            return std::vector<ULONG>(ids,ids+n);
        };
        const auto before=selected();
        try {
            dispatch(1,1,1,1,[&] {
                auto outer=selected();
                if(!before.empty() && outer!=before)throw 240;
                dispatch(1,1,1,1,[&] {
                    if(selected()!=outer)throw 241;
                    return [](std::size_t){};
                },nullptr,true);
                if(selected()!=outer)throw 242;
                return [](std::size_t){throw 243;};
            },nullptr,true);
            return 244;
        } catch(int e) {if(e!=243)return e;}
        if(selected()!=before)return 245;
    }
#endif
    {
        // Verify both the independent and history paths point into the
        // immutable archive, even when physical and logical order differ.
        const std::array<std::uint8_t,10> bytes{0,1,2,3,4,5,6,7,8,9};
        const MemoryInput archive{bytes};
        if(!archive.slice(bytes.size(),0).empty())return 231;
        try {archive.slice(UINT64_MAX,1);return 232;}catch(const std::length_error&) {}
        try {archive.slice(9,2);return 233;}catch(const std::length_error&) {}
        const Limits limits{4,5,0,128,2};
        const std::array<std::uint64_t,1> large{5};
        const std::array<Record,4> index{{{6,4,4,6},{1,1,1,1},{2,2,2,2},{4,2,2,4}}};
        const std::array<std::size_t,1> ends{2};
        for(unsigned workers:{1u,8u}) {
            std::atomic<unsigned> calls{};
            auto decode=[&](Data raw,std::size_t pos,View src,std::uint64_t offset) {
                if(src.data()!=bytes.data()+offset || src.size()!=raw.size()-pos)throw 234;
                if(offset==4 && (pos!=2 || raw[0]!=2 || raw[1]!=3))throw 235;
                std::copy(src.begin(),src.end(),raw.begin()+pos);
                ++calls;
            };
            restore(archive,1,index,limits,workers,nullptr,[&]{return &decode;},nullptr,
                    large,nullptr,ends);
            if(calls!=4)return 236;
            auto bad=index;
            bad[0].stored=5;
            try {
                restore(archive,1,bad,limits,workers,nullptr,[&]{return &decode;},nullptr,
                        large,nullptr,ends);
                return 237;
            } catch(const std::runtime_error&) {if(calls!=4)return 238;}
        }
    }
    {
        // Parallel reservations may complete out of order. The first offset
        // is zero, a full buffer falls back, and failure must not rebase it.
        DeferredGroups pending(128*4);
        std::array<Record,256> records{};
        dispatch(128,12,1,12,[&]{return [&](std::size_t i) {
            const auto value=std::uint8_t(i);
            const std::array<std::uint8_t,4> payload{value,1,value,3};
            auto pos=pending.append(payload,2*i,2*i+2);
            if(!pos)throw 205;
            records[2*i].offset=*pos;
            records[2*i+1].offset=*pos+2;
        };});
        if(pending.append(std::array<std::uint8_t,1>{42},0,1))return 206;
        try {
            pending.finish(records,[](View)->std::uint64_t {throw 207;});
            return 208;
        } catch(int err) {if(err!=207)throw;}
        pending.finish(records,[&](View bytes) {
            if(bytes.size()!=512)throw 209;
            for(std::size_t i=0;i<records.size();++i) {
                const auto pos=records[i].offset;
                if(pos>=511 || bytes[pos]!=i/2 || bytes[pos+1]!=(i%2?3:1))throw 210;
            }
            return std::uint64_t(1)<<34;
        });
        for(auto& record:records)if(record.offset<(std::uint64_t(1)<<34))return 211;
        DeferredGroups limited(3);
        std::array<std::uint8_t,4> four{};
        if(limited.append(four,0,1))return 212;
        if(limited.append(View(four).first(3),0,1)!=0)return 213;
        if(limited.append(View(four).first(1),1,2))return 214;
    }
    {
        std::array<std::uint8_t,1024> text{},binary{};
        text.fill('a');
        auto mixed=[&](std::size_t i){return i%2?View(text):View(binary);};
        const std::vector<std::size_t> expected{1,3,5,7,0,2,4,6};
        for(auto workers:{3u,4u,7u})
            if(waveOrder(8,workers,mixed)!=expected)return 246;
        for(auto workers:{0u,1u,2u,8u}) {
            auto never=[](std::size_t)->View{throw std::logic_error("unexpected sample");};
            if(!waveOrder(8,workers,never).empty())return 247;
        }
        for(auto data:{View(text),View(binary),View(text).first(1023)})
            if(!waveOrder(8,4,[&](auto){return data;}).empty())return 248;
        auto tail=waveOrder(8,4,[&](auto i){return i==3?View{}:mixed(i);});
        if(tail!=std::vector<std::size_t>{1,5,7,0,2,4,6,3})return 249;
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
    {
        Ramp feedback;
        constexpr auto raw=2u<<20;
        feedback.encoded(false,raw,1);
        feedback.encoded(true,raw-1,1);
        feedback.encoded(true,raw,raw*3/4);
        if(!feedback.pending())return 170;
        feedback.encoded(true,raw,raw*3/4-1);
        if(feedback.pending() || !feedback.wait())return 171;
        const std::array<std::uint64_t,6> files{25,17,17,16,12,9};
        auto pieces=planPieces(files,4,27);
        auto batches=stripes(files,4);
        spreadStarts(batches,pieces);
        const std::array<std::size_t,4> expected{0,1,3,4};
        for(std::size_t i=0;i<expected.size();++i) {
            auto p=pieces[batches[i].first];
            if(p.file!=expected[i] || p.position)return 172;
        }
        const auto original=batches;
        // No rescheduling once any worker has begun consuming the suffix.
        StripePriority late;
        late.sample(0,true);
        late.arrange(batches,pieces);
        late.sample(1,false);
        late.arrange(batches,pieces);
        for(std::size_t i=0;i<batches.size();++i)
            if(batches[i].first!=original[i].first)return 174;
        StripePriority mixed;
        mixed.sample(0,true);
        mixed.sample(1,false);
        dispatch(32,8,1,8,[&]{return [&](std::size_t) {
            mixed.arrange(batches,pieces);
            const auto& first=batches[Ramp::initial];
            if(pieces[first.first].file!=1 || first.count!=2)throw 175;
        };});
        for(std::size_t i=0;i<Ramp::initial;++i)
            if(batches[i].first!=original[i].first)return 176;
        std::vector<unsigned> hits(pieces.size());
        for(auto stripe:batches)for(std::size_t j=0;j<stripe.count;++j)
            ++hits.at(stripe.first+j*stripe.stride);
        for(auto n:hits)if(n!=1)return 173;
        // Keep part of a long search file in its original position.
        const std::array<std::uint64_t,2> pair{96,48};
        auto split=planPieces(pair,4,36);
        auto queue=stripes(pair,4);
        spreadStarts(queue,split);
        StripePriority limited;
        limited.sample(1,false);
        limited.sample(0,true);
        limited.arrange(queue,split);
        for(std::size_t i=4;i<12;++i)
            if(split[queue[i].first].file!=1)return 177;
        if(split[queue[12].first].file!=0)return 178;
        std::vector<unsigned> assigned(split.size());
        for(auto stripe:queue)++assigned.at(stripe.first);
        for(auto n:assigned)if(n!=1)return 179;
        // One sample from each family stays put. Promote only stripes
        // exceeding two full pieces, and only on an expanded launch.
        const std::array<std::uint64_t,6> lengths{32,16,16,10,10,10};
        auto blocks=planPieces(lengths,4,25);
        auto order=stripes(lengths,4);
        spreadStarts(order,blocks);
        const auto initial=order;
        Ramp launch;
        StripePriority quiet,expanded;
        quiet.promoteLong(order,blocks,4,launch);
        launch.expand();
        quiet.promoteLong(order,blocks,4,launch);
        for(std::size_t i=0;i<order.size();++i)
            if(order[i].first!=initial[i].first)return 201;
        expanded.promoteLong(order,blocks,4,launch);
        for(std::size_t i=0;i<Ramp::initial;++i)
            if(order[i].first!=initial[i].first)return 202;
        if(order[4].count!=3 || blocks[order[4].first].position!=4)return 203;
        std::vector<unsigned> visits(blocks.size());
        for(auto stripe:order)for(std::size_t j=0;j<stripe.count;++j)
            ++visits.at(stripe.first+j*stripe.stride);
        for(auto n:visits)if(n!=1)return 204;
    }
    // The launcher must wake on every exit path, including factory failure
    // before the first ticket and a failure during the small initial wave.
    for(int mode:{0,1,2,3}) {
        Ramp ramp;
        std::array<std::atomic<unsigned>,128> visits{};
        std::atomic<unsigned> factories{};
        try {
            dispatch(visits.size(),12,1,12,[&] {
                if(!factories.fetch_add(1) && mode==2)throw 102;
                return [&](std::size_t i) {
                    if(mode==3 && !i)throw 103;
                    if(mode==1 && i>=16)ramp.expand();
                    ++visits[i];
                };
            },&ramp);
            if(mode>=2)return 103;
            for(auto& v:visits)if(v!=1)return 104;
            if(mode==0 && (factories>Ramp::initial || ramp.wait()))return 105;
            if(mode==1 && !ramp.wait())return 106;
        } catch(int e) {
            if(mode<2 || e!=100+mode || ramp.pending())return 107;
        }
    }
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
            dispatch(513,width,1,64,[]{return [](std::size_t i){if(i==5)throw 42;};},nullptr,true);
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
    {
        // The text records move ahead of the binary records. Completion
        // order must not determine which logical record owns each payload.
        constexpr std::size_t unit=1<<20;
        std::vector<std::uint8_t> data(8*unit+1),packed(data.size()+9);
        for(unsigned i=0;i<8;++i)
            std::fill_n(data.begin()+i*unit,unit,i%2?'a'+i:i);
        data.back()=255;
        std::array<Record,9> index{};
        std::array<std::uint64_t,1> sizes{data.size()};
        MemoryOutput output{packed};
        const Limits config{unit,unit+1,0,16*unit};
        auto used=collect(output,0,index,config,4,[&](auto){return View(data);},
                          [&]{return &encoder;},sizes);
        if(used!=packed.size())return 250;
        for(std::size_t i=0;i<index.size();++i) {
            auto r=index[i];
            auto n=std::min(unit,data.size()-i*unit);
            if(r.original!=n || r.stored!=n+1 || r.offset>used-r.stored ||
               r.digest!=n || packed[r.offset]!=7 ||
               std::memcmp(data.data()+i*unit,packed.data()+r.offset+1,n))return 251;
        }
    }
    {
        // Matching samples cannot authorize sharing. A one-byte tail also
        // needs an independent decision from the full piece before it.
        std::array<std::array<std::uint8_t,4097>,5> data{};
        data[1][4095]=1;
        data[2]=data[1];
        data[3][2048]=1;
        data[4][0]=1;
        data[4][4096]=1;
        std::array<std::uint64_t,5> sizes{};
        sizes.fill(4097);
        auto input=[&](auto i){return View(data.at(i));};
        const auto pieces=planPieces(sizes,4096,10);
        auto jobs=residentStripes(sizes,4096,pieces,input);
        if(jobs.size()!=5 || jobs[0].count!=3 || jobs[3].count!=4)return 219;
        for(auto workers:{1u,8u}) {
            std::array<Record,10> records{};
            std::vector<std::uint8_t> out(5*4100);
            MemoryOutput target{out};
            const auto used=collect(target,0,records,limits,workers,input,[&]{return &encoder;},sizes);
            if(used!=4*4097+2*2 || records[0].offset==records[2].offset ||
               records[2].offset!=records[4].offset || records[1].offset!=records[7].offset ||
               records[7].offset==records[9].offset)return 220;
            for(std::size_t i=0;i<records.size();++i) {
                auto [id,at,n]=pieces[i];
                auto r=records[i];
                if(r.stored!=n+1 || r.offset+r.stored>used ||
                   std::memcmp(out.data()+r.offset+1,data[id].data()+at,n))return 221;
            }
        }
        auto shortInput=[&](auto i){return input(i).first(4096);};
        try {residentStripes(sizes,4096,pieces,shortInput);return 222;}
        catch(const std::runtime_error&) {}
    }
    {
        // Twelve stripes cannot occupy sixteen lanes. Files 0 and 1 are
        // identical. File 2 differs either inside or outside the first page.
        constexpr std::size_t raw=1u<<20, length=11*raw+4096;
        const Limits transfer{raw,raw+1,0,33*raw,1};
        const std::array<std::uint64_t,3> sizes{length,length,length};
        auto source=[&](std::size_t id){return path/("probe-"+std::to_string(id));};
        std::vector<std::uint8_t> block(raw);
        for(unsigned id=0;id<3;++id) {
            File file(source(id),File::Mode::create);
            for(unsigned j=0;j<12;++j) {
                const auto n=j==11?4096:raw;
                std::fill_n(block.data(),n,std::uint8_t(j));
                if(id==2)block[j%2 && j!=11?n-1:0]=99;
                file.write(j*raw,View(block).first(n));
            }
            file.close();
        }
        std::array<Record,36> records{};
        std::atomic<std::size_t> total{},calls{},opens{};
        auto counted=[&](View v,std::size_t off,Data dst){++calls;return encoder(v,off,dst);};
        auto get=[&](auto i){++opens;return source(i);};
        File target(path/"probe-output",File::Mode::create);
        auto make=[&](Ramp* ramp){if(!ramp)throw 223;return &counted;};
        auto size=collect(target,0,records,transfer,16,get,make,sizes,{},
                          [&](std::size_t n){total+=n;});
        target.close();
        if(size!=2*(length+12) || total!=3*length || calls!=24 || opens!=3)return 224;
        File reader(path/"probe-output",File::Mode::parallel_read);
        for(unsigned i=0;i<36;++i) {
            auto j=i%12;
            if(records[j].offset!=records[j+12].offset || records[j].offset==records[j+24].offset)
                return 225;
            auto n=j==11?4096:raw;
            if(records[i].stored!=n+1)return 226;
            reader.read(records[i].offset+1,Data(block).first(n));
            if(i>=24) {
                auto& changed=block[j%2 && j!=11?n-1:0];
                if(changed!=99)return 227;
                changed=std::uint8_t(j);
            }
            if(!std::all_of(block.begin(),block.begin()+n,[&](auto b){return b==j;}))return 228;
        }
        reader.close();
        fs::resize_file(source(2),length-1);
        File failed(path/"probe-failure",File::Mode::create);
        try {collect(failed,0,records,transfer,16,get,make,sizes);return 229;}
        catch(const std::runtime_error&) {if(failed.size()!=0 || calls!=24)return 230;}
        failed.close();
        for(unsigned i=0;i<3;++i)fs::remove(source(i));
        fs::remove(path/"probe-output");
        fs::remove(path/"probe-failure");
    }
    // Swapping a pathname between reads must never splice two same-sized
    // inputs together. Windows can deny the rename; POSIX keeps the old fd.
    for(unsigned workers:{1u,8u})for(bool cancel:{false,true}) {
        auto original=path/"identity",other=path/"replacement",moved=path/"renamed";
        constexpr std::size_t blocks=32;
        constexpr std::size_t bytes=blocks*4096;
        auto put=[&](const fs::path& name,std::uint8_t value) {
            File f(name,File::Mode::create);
            f.write(0,std::vector<std::uint8_t>(bytes,value));
            f.close();
        };
        put(original,37);
        put(other,86);
        std::array<Record,blocks> records{};
        std::array<std::uint64_t,1> sizes{bytes};
        std::atomic<unsigned> requests{},reads{};
        File sink(path/"identity-out",File::Mode::create);
        try {
            collect(sink,0,records,limits,workers,[&](std::size_t) {
                ++requests;
                return original;
            },[&]{return &encoder;},sizes,{},[&](auto) {
                if(reads.fetch_add(1))return;
                if(cancel)throw 215;
                std::error_code ec;
                fs::rename(original,moved,ec);
                if(!ec)fs::rename(other,original);
            });
            if(cancel || reads!=blocks)return 216;
        } catch(int err) {if(!cancel || err!=215)throw;}
        if(requests!=1)return 217;
        sink.close();
        // This rename also checks that exceptional exit released the input.
        fs::rename(original,path/"released");
        if(!cancel) {
            File check(path/"identity-out",File::Mode::read);
            std::array<std::uint8_t,4097> data;
            for(auto& r:records) {
                check.read(r.offset,data);
                if(data[0]!=7 || !std::all_of(data.begin()+1,data.end(),[](auto v){return v==37;}))return 218;
            }
        }
        fs::remove(path/"identity-out");
        fs::remove(path/"released");
        fs::remove(fs::exists(moved)?moved:other);
    }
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
    // Split reads must cover exactly one copy of each piece, including a
    // short final piece. Change the data halfway through the second run.
    {
        constexpr unsigned chunk=128*1024;
        const Limits transfer{chunk,chunk+1,0,8u<<20,1};
        std::vector<std::uint8_t> input(16*chunk+127);
        std::uint32_t seed=42;
        for(auto& b:input) {
            seed^=seed<<13;
            seed^=seed>>17;
            seed^=seed<<5;
            b=std::uint8_t(seed);
        }
        std::array<std::uint64_t,1> lengths{input.size()};
        for(bool mixed:{false,true}) {
            if(mixed)std::fill(input.begin()+8*chunk,input.end(),0x7f);
            File source(src(0),File::Mode::create);
            source.write(0,input);
            source.close();
            if(!mixed) {
                // An eight-lane request can stay at four for a long queue
                // of dense stripes. One stripe less keeps the short path.
                for(unsigned count:{31u,32u}) {
                    std::array<std::uint64_t,2> sizes{input.size(),(count-17)*chunk};
                    File other(src(1),File::Mode::create);
                    other.write(0,View(input).first(sizes[1]));
                    other.close();
                    std::vector<Record> pieces(count);
                    std::atomic<unsigned> started{},gated{};
                    File target(path/"waves",File::Mode::create);
                    const auto bytes=collect(target,0,pieces,transfer,8,src,[&](Ramp* ramp) {
                        ++started;
                        if(ramp)++gated;
                        return &encoder;
                    },sizes);
                    target.close();
                    if(bytes!=sizes[0]+sizes[1]+count || !started)return 183;
                    if(count==32 ? (gated!=started || started>Ramp::initial) : gated!=0)return 184;
                    File stored(path/"waves",File::Mode::parallel_read);
                    restore(stored,0,pieces,transfer,8,nullptr,[&]{return &decoder;},nullptr,sizes);
                    // Only the second file enters the ordered producer queue.
                    // Its logical first piece is not record zero.
                    std::array<std::uint8_t,2> choose{0,1};
                    std::size_t emitted=0;
                    auto selectedSink=[&](std::size_t id,std::uint64_t at,View v,bool last) {
                        if(id!=1 || at!=emitted || at+v.size()>sizes[1] ||
                           last!=(at+v.size()==sizes[1]) ||
                           std::memcmp(input.data()+at,v.data(),v.size()))throw 185;
                        emitted+=v.size();
                    };
                    restore(stored,0,pieces,transfer,8,nullptr,[&]{return &decoder;},nullptr,
                            sizes,nullptr,{},selectedSink,true,choose);
                    if(emitted!=sizes[1])return 186;
                    stored.close();
                    fs::remove(path/"waves");
                    fs::remove(src(1));
                }
            }
            std::array<Record,17> records{};
            std::atomic<std::size_t> progress{};
            File sink(path/"ramp",File::Mode::create);
            const auto total=collect(sink,0,records,transfer,16,src,[&]{return &encoder;},lengths,{},
                                     [&](std::size_t n){progress+=n;});
            sink.close();
            if(progress!=input.size() || total!=input.size()+records.size())return 108;
            File check(path/"ramp",File::Mode::parallel_read);
            // Delay the first piece and check that the sink still receives
            // logical order. Both producer and consumer exceptions must drain.
            for(int fault:{0,1,2}) {
                std::size_t written=0;
                bool final=false;
                auto send=[&](std::size_t id,std::uint64_t at,View block,bool last) {
                    if(id || written!=at || final || block.size()>input.size()-written ||
                       std::memcmp(input.data()+written,block.data(),block.size()))throw 110;
                    if(fault==2 && at==3*chunk)throw 112;
                    written+=block.size();
                    final=last;
                    if(final!=(written==input.size()))throw 113;
                };
                auto unpack=[&](Data data,std::size_t off,View packed,std::uint64_t digest) {
                    if(packed.size()>1 && packed[1]==input.front())
                        std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    if(fault==1 && packed.size()==128)throw 111;
                    decoder(data,off,packed,digest);
                };
                try {
                    restore(check,0,records,transfer,16,nullptr,[&]{return &unpack;},nullptr,
                            lengths,nullptr,{},send,true);
                    if(fault || !final || written!=input.size())return 114;
                } catch(int e) {
                    if(!fault || e!=110+fault || final)return 115;
                }
            }
            restore(check,0,records,transfer,16,dst,[&]{return &decoder;},stamp,lengths);
            check.close();
            File result(dst(0),File::Mode::read);
            std::vector<std::uint8_t> bytes(result.size());
            result.read(0,bytes);
            result.close();
            if(bytes!=input)return 109;
            fs::remove(path/"ramp");
            fs::remove(src(0));
            fs::remove(dst(0));
        }
    }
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
    // Distinct slices change buffer roles, duplicates retain the previous
    // source. A tight lane budget must still work without extra padding.
    for(bool pad:{false,true}) {
        auto config=limits;
        config.budget=limits.lane()+(pad?limits.packed-limits.raw:0);
        const std::array<std::uint64_t,5> sizes{4103,4103,4103,4103,4103};
        const std::array<unsigned,5> tags{1,2,2,3,4};
        for(unsigned i=0;i<sizes.size();++i) {
            File f(src(i),File::Mode::create);
            std::vector<std::uint8_t> data(sizes[i],std::uint8_t(tags[i]));
            f.write(0,data);
        }
        std::array<Record,10> records{};
        File sink(path/"swap",File::Mode::create);
        const std::uint8_t* previous=nullptr;
        unsigned calls=0;
        auto probe=[&](View data,std::size_t offset,Data out) {
            if(out.size()!=limits.packed || data.front()!=calls%4+1 ||
               (calls%4 && (data.data()==previous)!=pad))throw 180;
            previous=out.data();
            ++calls;
            return encoder(data,offset,out);
        };
        collect(sink,0,records,config,1,src,[&]{return &probe;},sizes);
        sink.close();
        if(calls!=8 || records[2].offset!=records[4].offset ||
           records[3].offset!=records[5].offset)return 181;
        File input(path/"swap",File::Mode::read);
        restore(input,0,records,config,1,dst,[&]{return &decoder;},stamp,sizes);
        input.close();
        for(unsigned i=0;i<sizes.size();++i) {
            File f(dst(i),File::Mode::read);
            std::vector<std::uint8_t> data(sizes[i]);
            f.read(0,data);
            for(auto b:data)if(b!=tags[i])return 182;
            f.close();
            fs::remove(src(i));
            fs::remove(dst(i));
        }
        fs::remove(path/"swap");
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
        const auto slices=planPieces(sizes,limits.raw,shared.size());
        auto tight=limits;
        tight.budget=3*8192+4*limits.packed;
        if(stageBytes(slices,2,0,tight,4)!=3*8192 || stageBytes(slices,2,0,tight,3))return 94;
        --tight.budget;
        if(stageBytes(slices,2,0,tight,8))return 95;
        std::atomic<unsigned> calls{},read{};
        auto counted=[&](View v,std::size_t off,Data out){++calls;return encoder(v,off,out);};
        auto size=collect(sink,0,shared,limits,8,src,[&]{return &counted;},sizes,{},
                          [&](std::size_t length){read+=unsigned(length);});
        sink.close();
        if(calls!=3 || read!=3*8192)return 96;
        if(size!=3*4097 || shared[0].offset!=shared[2].offset || shared[2].offset!=shared[4].offset ||
           shared[1].offset!=shared[3].offset || shared[3].offset==shared[5].offset)return 43;
        File reader(path/"shared",File::Mode::parallel_read);
        // Delay the first shared stripe so that later positions get to
        // the output first. Wake all waiters on read/decode or sink failure.
        for(unsigned fault:{0u,1u,2u}) {
            std::array<std::uint64_t,3> written{};
            std::atomic<unsigned> decoded{};
            auto unpack=[&](Data data,std::size_t off,View packed,std::uint64_t digest) {
                ++decoded;
                if(packed.back()==42)std::this_thread::sleep_for(std::chrono::milliseconds(3));
                if(fault==1 && packed.back()==42)throw 116;
                decoder(data,off,packed,digest);
            };
            auto consume=[&](std::size_t id,std::uint64_t pos,View block,bool last) {
                if(pos!=written.at(id) || last!=(pos+block.size()==sizes[id]))throw 118;
                if(fault==2 && id==1 && !pos)throw 117;
                if(block.size()!=4096 || block.back()!=(id==2 && last?41:42))throw 119;
                written[id]+=block.size();
            };
            try {
                restore(reader,0,shared,limits,8,nullptr,[&]{return &unpack;},nullptr,sizes,nullptr,{},consume,true);
                if(fault || written!=sizes || decoded!=3)return 120;
            } catch(int e) {
                if(!fault || e!=115+int(fault))return 121;
            }
        }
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
    // Mixed queue with uneven tails and two independent duplicate chains.
    // Exercise the staged path and the single-lane streaming path alike.
    {
        std::array<std::uint64_t,4> sizes{4097,4097,4097,4097};
        std::array<Record,10> mixed{};
        std::array<std::size_t,1> ends{2};
        for(unsigned i=0;i<6;++i) {
            File input(src(i),File::Mode::create);
            std::vector<std::uint8_t> data(i<4?4097:20,42);
            if(i>=2)data.back()=43;
            input.write(0,data);
            input.close();
        }
        if(stageBytes(planPieces(sizes,4096,10),2,1,limits,8)!=4*4097)return 97;
        // A failed read must stop before any payload is published. Encoder
        // failures must propagate even when other tasks have already committed.
        for(unsigned fault:{0u,1u}) {
            File sink(path/"interrupted",File::Mode::create);
            std::atomic<unsigned> encoded{};
            auto source=[&](std::size_t i){return src(!fault && i==2?4:i);};
            auto interrupted=[&](View v,std::size_t off,Data out) {
                ++encoded;
                if(fault && v.size()==1 && v.front()==43)throw std::runtime_error("encode failure");
                return encoder(v,off,out);
            };
            try {
                collect(sink,0,mixed,limits,8,source,[&]{return &interrupted;},sizes,ends);
                return 100;
            } catch(const std::runtime_error& e) {
                if(std::string_view(e.what())!=(fault?"encode failure":"input size changed"))return 101;
            }
            if(!fault && (encoded || sink.size()))return 102;
            sink.close();
            fs::remove(path/"interrupted");
        }
        for(unsigned workers:{1u,8u}) {
            File sink(path/"uneven",File::Mode::create);
            auto size=collect(sink,0,mixed,limits,workers,src,[&]{return &encoder;},sizes,ends);
            sink.close();
            if(size!=4097+2*2+2*21 || mixed[0].offset!=mixed[6].offset ||
               mixed[1].offset!=mixed[3].offset || mixed[3].offset==mixed[5].offset ||
               mixed[5].offset!=mixed[7].offset || mixed[9].offset!=mixed[8].offset+21)return 98;
            File reader(path/"uneven",File::Mode::parallel_read);
            // Select all subsets of two duplicate chains and one shared
            // history window. Even an unselected first member can own data.
            for(unsigned mask=0;mask<64;++mask) {
                std::array<std::uint8_t,6> choose{};
                for(unsigned i=0;i<6;++i)choose[i]=(mask>>i)&1;
                std::array<std::size_t,6> written{};
                std::atomic<unsigned> decoded{};
                auto unpack=[&](Data data,std::size_t offset,View content,std::uint64_t digest) {
                    ++decoded;
                    decoder(data,offset,content,digest);
                };
                auto consume=[&](std::size_t id,std::uint64_t at,View bytes,bool last) {
                    if(!choose.at(id) || written[id]!=at || bytes.empty() ||
                       last!=(at+bytes.size()==(id<4?4097:20)) ||
                       bytes.back()!=(last && id>=2?43:42))throw 187;
                    written[id]+=bytes.size();
                };
                restore(reader,0,mixed,limits,workers,nullptr,[&]{return &unpack;},nullptr,
                        sizes,nullptr,ends,consume,true,choose);
                const unsigned expected=bool(mask&15)+bool(mask&3)+bool(mask&12)+2*bool(mask&48);
                if(decoded!=expected)return 188;
                for(unsigned i=0;i<6;++i)if(written[i]!=choose[i]*(i<4?4097u:20u))return 189;
            }
            // Invalid physical ranges are rejected even for an empty selection.
            std::array<std::uint8_t,6> none{};
            auto unreachable=[](auto...){throw 190;};
            ++mixed[9].offset;
            try {
                restore(reader,0,mixed,limits,workers,nullptr,[&]{return &decoder;},nullptr,
                        sizes,nullptr,ends,unreachable,true,none);
                return 191;
            } catch(const std::runtime_error&) {}
            --mixed[9].offset;
            restore(reader,0,mixed,limits,workers,dst,[&]{return &decoder;},stamp,sizes,nullptr,ends);
            reader.close();
            for(unsigned i=0;i<6;++i) {
                File f(dst(i),File::Mode::read);
                std::vector<std::uint8_t> data(i<4?4097:20);
                f.read(0,data);
                if(data.back()!=(i>=2?43:42))return 99;
                f.close();
                fs::remove(dst(i));
            }
            fs::remove(path/"uneven");
        }
        for(unsigned i=0;i<6;++i)fs::remove(src(i));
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
