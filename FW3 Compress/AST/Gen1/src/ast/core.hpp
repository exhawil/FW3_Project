#pragma once
// Shared AST archive layout and record codec.
#include "codec.hpp"
#include "record_plan.hpp"
#include "tree.hpp"
#include <bit>
#include <chrono>
#include <iostream>
#include <vector>

namespace {
using U=std::uint64_t;
using Vec=std::vector<Byte>;
using Clock=std::chrono::steady_clock;
constexpr io::Limits limits{8*eng::limit,8*eng::limit+4096,5*eng::limit,448ull<<20,24};
constexpr U signature=0x0001545341335746ull;
constexpr std::size_t maxEntries=1000000,maxMeta=256u<<20;
struct Header { U magic=signature,raw=0,packed=0,records=0,metaHash=0,indexHash=0; };
constexpr bool diagnostics=
#ifdef FW3_AST_DIAGNOSTICS
true;
#else
false;
#endif
void phase(const char* name,Clock::time_point start) {
    if(!diagnostics)return;
    std::cout<<name<<" "<<std::chrono::duration<double>(Clock::now()-start).count()<<std::endl;
}
template<class T> void put(Vec& out,T value) {
    auto b=bytes(value);
    out.insert(out.end(),b.begin(),b.end());
}
template<class T> T take(io::View& in) {
    T value;
    require(in.size()>=sizeof(value));
    std::memcpy(&value,in.data(),sizeof(value));
    in=in.subspan(sizeof(value));
    return value;
}
// 100 ns ticks since 1601. Bit 63 signals a trailing 1..99 ns remainder.
static_assert(std::endian::native==std::endian::little);
constexpr U extraNs=U(1)<<63;
constexpr std::int64_t unixEpoch=116444736000000000LL;
void putTime(Vec& data,io::Modified stamp) {
#ifdef _MSC_VER
    auto ticks=stamp.time_since_epoch().count();
    require(ticks>=0);
    put(data,U(ticks));
#else
    using namespace std::chrono;
    auto delta=io::Modified::clock::to_sys(stamp).time_since_epoch();
    auto s=floor<seconds>(delta).count();
    require(s>=-9223372036LL && s<9223372036LL);
    auto ns=duration_cast<nanoseconds>(delta).count();
    auto rem=Byte((ns%100+100)%100);
    put(data,U((ns-rem)/100+unixEpoch)|(rem?extraNs:0));
    if(rem)data.push_back(rem);
#endif
}
io::Modified takeTime(io::View& data) {
    auto field=take<U>(data);
    auto ticks=std::int64_t(field&~extraNs);
    auto rem=field&extraNs?take<Byte>(data):0;
    require(!(field&extraNs) || (rem>0 && rem<100));
#ifdef _MSC_VER
    return io::Modified(io::Modified::duration(ticks));
#else
    using namespace std::chrono;
    auto relative=ticks-unixEpoch;
    require(relative>=-92233720360000000LL && relative<92233720360000000LL);
    auto point=sys_time<nanoseconds>(nanoseconds(relative*100+rem));
    return io::Modified::clock::from_sys(point);
#endif
}
struct TreeEncoder {
    Encoder enc;
    explicit TreeEncoder(unsigned parallelGroups=1):enc{.engine=Engine(parallelGroups)} {}
    template<std::size_t Stride=0,bool ProbeFiltered=false,unsigned Level=0>
    auto operator()(io::View window,std::size_t offset,io::Data dest,
                    const ast::PreparedBlock* first=nullptr) {
        auto data=window.subspan(offset);
        auto plan=ast::recordPlan(window.first(offset),data);
        if(plan.kind==ast::RecordKind::normal)return enc.encode<0,Stride,ProbeFiltered,Level>(window,offset,dest,{},first);
        if(!offset)enc.refs.reset();
        std::size_t n=plan.kind==ast::RecordKind::tiny?data.size():plan.kind==ast::RecordKind::uniform?1:4;
        require(dest.size()>=1+n);
        dest.front()=Byte(plan.kind);
        if(plan.kind==ast::RecordKind::previous)std::memcpy(dest.data()+1,&plan.offset,4);
        else if(n)std::memcpy(dest.data()+1,data.data(),n);
        return std::pair{1+n,Engine::digest(data)};
    }
};
struct TreeDecoder {
    Decoder dec;
    void operator()(io::Data window,std::size_t offset,io::View data,U digest) {
        require(!data.empty());
        auto field=data.subspan(1);
        auto output=window.subspan(offset);
        switch(ast::RecordKind(data.front())) {
        case ast::RecordKind::previous:
            require(field.size()==4);
            require(ast::restoreRepeat(window.first(offset),take<std::uint32_t>(field),output));
            break;
        case ast::RecordKind::tiny:
            require(field.size()==output.size() && output.size()<=16);
            if(!output.empty())std::memcpy(output.data(),field.data(),field.size());
            break;
        case ast::RecordKind::uniform:
            require(field.size()==1 && output.size()>16);
            std::memset(output.data(),field.front(),output.size());
            break;
        default:
            return dec(window,offset,data,digest);
        }
        require(Engine::digest(output)==digest);
    }
};

struct Tree {
    U payload=0;
    static_assert(sizeof(Header)==48 && sizeof(io::Record)==24);
    std::vector<io::Entry> entries;
    std::vector<std::size_t> files;
    std::vector<U> large;
    std::vector<std::size_t> ends;
    std::vector<io::Record> index;
    std::size_t boundary=0;
    io::Data table(){return {reinterpret_cast<Byte*>(index.data()),index.size()*sizeof(io::Record)};}
    void layout() {
        require(entries.size()<=maxEntries);
        std::vector<U> sizes;
        std::vector<std::size_t> original;
        for(std::size_t i=0;i<entries.size();++i) {
            const auto& e=entries[i];
            if(!e.directory) {
                require(e.size<=(U(1)<<36));
                sizes.push_back(e.size);
                original.push_back(i);
            }
        }
        std::vector<U> small;
        for(auto i:ast::recordOrder(sizes)) {
            files.push_back(original[i]);
            if(ast::independentRecord(sizes[i],limits.raw)) {
                large.push_back(sizes[i]);
                auto count=1+(sizes[i]-1)/limits.raw;
                require(count<=maxEntries-boundary);
                boundary+=std::size_t(count);
            } else small.push_back(sizes[i]);
        }
        ends=ast::historyEnds(small,limits.raw,limits.group);
        require(files.size()-large.size()<=maxEntries-boundary);
        index.resize(boundary+files.size()-large.size());
        if(diagnostics)std::cout<<"files "<<files.size()<<" directories "<<entries.size()-files.size()
                 <<" large "<<large.size()<<" pieces "<<boundary<<std::endl;
    }
    void checkSizes() const {
        for(auto i=large.size();i<files.size();++i)
            require(index[boundary+i-large.size()].original==entries[files[i]].size);
    }
    Vec serialize() {
        Vec data;
        for(auto& e:entries) {
            auto text=e.relative.generic_u8string();
            require(!text.empty() && text.size()<=4096 && text.find_first_of(u8":\\")==text.npos);
            put(data,e.directory?UINT64_MAX:e.size);
            putTime(data,e.modified);
            put(data,std::uint32_t(text.size()));
            data.insert(data.end(),text.begin(),text.end());
            require(data.size()<=maxMeta);
        }
        return data;
    }
    void parse(io::View data) {
        while(!data.empty()) {
            auto n=take<U>(data);
            auto stamp=takeTime(data);
            auto len=take<std::uint32_t>(data);
            require(len && len<=4096 && len<=data.size() && entries.size()<maxEntries);
            std::u8string s(reinterpret_cast<const char8_t*>(data.data()),len);
            data=data.subspan(len);
            require(s.find_first_of(u8":\\")==s.npos && s.find(char8_t{})==s.npos);
            require(s.front()!=u8'/' && s.back()!=u8'/' && s.find(u8"//")==s.npos);
            fs::path name(s);
            require(!name.has_root_path() && name.has_filename());
            for(auto const& c:name)require(c!=".." && c!=".");
            entries.push_back({std::move(name),n==UINT64_MAX?0:n,stamp,n==UINT64_MAX});
        }
    }
    static Vec compressMeta(io::View src) {
        Engine engine;
        Vec result;
        while(!src.empty()) {
            auto block=src.first(std::min(eng::limit,src.size()));
            auto pos=result.size();
            result.resize(pos+4+block.size()+eng::header);
            auto r=engine.encode(ast::analyze(block).recipe(),block,io::Data(result).subspan(pos+4));
            require(bool(r));
            auto len=std::uint32_t(r.bytes);
            std::memcpy(result.data()+pos,&len,4);
            result.resize(pos+4+r.bytes);
            src=src.subspan(block.size());
        }
        return result;
    }
    static Vec expandMeta(io::View src,std::size_t raw) {
        Vec result(raw);
        Engine engine;
        auto out=io::Data(result);
        while(!out.empty()) {
            auto len=take<std::uint32_t>(src);
            require(len<=src.size());
            auto block=out.first(std::min(eng::limit,out.size()));
            auto r=engine.decode(src.first(len),block);
            require(bool(r) && r.bytes==block.size());
            src=src.subspan(len);
            out=out.subspan(r.bytes);
        }
        require(src.empty());
        return result;
    }
    template<class Input,class Progress>
    U encode(io::File& archive,unsigned workers,Input input,Progress progress) {
        auto t=Clock::now();
        layout();
        Header h;
        Vec packed;
        {
            auto data=serialize();
            h.raw=data.size();
            h.metaHash=Engine::digest(data);
            packed=compressMeta(data);
        }
        h.packed=packed.size();
        h.records=index.size();
        if(diagnostics)std::cout<<"metadata "<<h.raw<<" packed "<<h.packed<<std::endl;
        phase("scan_meta",t);
        auto start=sizeof(h)+packed.size()+table().size();
        const auto parallelGroups=std::min(workers,unsigned(ends.size()));
        U tail=io::collect(archive,start,index,limits,workers,
            [&](auto i){return input(files[i]);},
            [parallelGroups]{return std::make_unique<TreeEncoder>(parallelGroups);},large,ends,progress);
        checkSizes();
        h.indexHash=Engine::digest(table());
        archive.write(0,bytes(h));
        archive.write(sizeof(h),packed);
        archive.write(sizeof(h)+packed.size(),table());
        return tail;
    }
    void read(io::File& archive) {
        Header h;
        archive.read(0,bytes(h));
        require(h.magic==signature && h.raw<=maxMeta && h.packed<=maxMeta+4096*4 && h.records<=maxEntries);
        require(archive.size()>=sizeof(h)+h.packed+h.records*sizeof(io::Record));
        {
            Vec packed(h.packed);
            archive.read(sizeof(h),packed);
            auto data=expandMeta(packed,h.raw);
            require(Engine::digest(data)==h.metaHash);
            parse(data);
        }
        layout();
        require(index.size()==h.records);
        archive.read(sizeof(h)+h.packed,table());
        require(Engine::digest(table())==h.indexHash);
        checkSizes();
        payload=sizeof(h)+h.packed+table().size();
    }
};
}
