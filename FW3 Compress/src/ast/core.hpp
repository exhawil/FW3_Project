#pragma once
// Shared AST archive layout and record codec.
#include "codec.hpp"
#include "record_plan.hpp"
#include "tree.hpp"
#include "replicas.hpp"
#include <bit>
#include <chrono>
#include <iostream>
#include <vector>
#ifdef FW3_AST_DUO
#include "duo.hpp"
namespace duoCodec=fw3::archive::duo;
#endif

namespace {
using U=std::uint64_t;
using Vec=std::vector<Byte>;
using Clock=std::chrono::steady_clock;
constexpr io::Limits limits{8*eng::limit,8*eng::limit+4096,5*eng::limit,448ull<<20,ast::historyRecords};
constexpr U signature=0x0001545341335746ull;
#ifdef FW3_AST_DUO
constexpr U duoSignature=0x0002545341335746ull;
#endif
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
#ifdef FW3_AST_DUO
    duoCodec::Worker duo;
    std::atomic<bool>* written=nullptr;
#endif
    Encoder enc;
    ast::RecordHistory history;
    ast::FrameHelpers* helpers;
    explicit TreeEncoder(unsigned parallelGroups=1,ast::FrameHelpers* team=nullptr)
        :enc{.engine=Engine(parallelGroups)},helpers(team) {
        if(helpers)helpers->join();
    }
    ~TreeEncoder() {
        if(helpers)helpers->retire({enc.engine,enc.scratch},!std::uncaught_exceptions());
    }
    auto encodeDelta(io::View data,io::Data dest,ast::RecordDelta delta) {
        const auto [from,before,after,suffixFrom,middle,first]=delta;
        require(data.size()<=eng::limit && before<data.size() && after<=data.size()-before &&
                middle<=data.size()-before-after);
        const auto literalSize=data.size()-before-after-middle;
        const auto count=unsigned(before!=0)+unsigned(after!=0)+unsigned(middle!=0);
        const auto pos=7+count*ast::References::entry;
        require(dest.size()>=pos+eng::header+literalSize);
        dest[0]=128;
        dest[5]=Byte(count);
        dest[6]=0;
        auto commands=dest.subspan(7);
        if(before) {
            ast::References::command(commands,0,from,before);
            commands=commands.subspan(ast::References::entry);
        }
        io::View literals=data.subspan(before,literalSize);
        std::array<Byte,2*ast::fieldLimit> joined;
        if(middle) {
            require(first<=literalSize && literalSize<=joined.size() && suffixFrom>=middle+literalSize-first);
            const auto second=literalSize-first;
            ast::References::command(commands,first,suffixFrom-second-middle,middle);
            commands=commands.subspan(ast::References::entry);
            std::memcpy(joined.data(),data.data()+before,first);
            std::memcpy(joined.data()+first,data.data()+before+first+middle,second);
            literals=io::View(joined).first(literalSize);
        }
        if(after)ast::References::command(commands,literalSize-first,suffixFrom,after);
        auto result=enc.engine.encode(ast::Recipe::store,literals,dest.subspan(pos));
        require(bool(result));
        for(unsigned j=0;j<4;++j)dest[1+j]=Byte(result.bytes>>(8*j));
        return std::pair{pos+result.bytes,Engine::digest(data)};
    }
    template<std::size_t Stride=0,bool ProbeFiltered=false,unsigned Level=0>
    auto operator()(io::View window,std::size_t offset,io::Data dest,
                    const ast::PreparedBlock* first=nullptr,io::PayloadViews* views=nullptr) {
        auto data=window.subspan(offset);
        auto plan=history.plan(window.first(offset),data);
        if(plan.delta.before || plan.delta.after || plan.delta.middle)return encodeDelta(data,dest,plan.delta);
#ifdef FW3_AST_DUO
        if(plan.kind==ast::RecordKind::normal && data.size()>=duoCodec::minimum && duoCodec::available()){
            if(!offset)enc.refs.reset();
            const auto size=duo.encode(data,dest);
            if(written)written->store(true,std::memory_order_relaxed);
            return std::pair{size,Engine::digest(data)};
        }
#endif
        if(helpers && !offset && !first && data.size()>eng::limit && plan.kind==ast::RecordKind::normal) {
            ast::FrameJobs jobs(*helpers);
            return enc.encode<0,Stride,ProbeFiltered,Level>(window,offset,dest,{},first,&jobs,views);
        }
        if(plan.kind==ast::RecordKind::normal)return enc.encode<0,Stride,ProbeFiltered,Level>(window,offset,dest,{},first,nullptr,views);
        if(!offset)enc.refs.reset();
        std::size_t n=plan.kind==ast::RecordKind::tiny?data.size():plan.kind==ast::RecordKind::uniform?1:4;
        require(dest.size()>=1+n);
        dest.front()=Byte(plan.kind);
        if(plan.kind==ast::RecordKind::previous)std::memcpy(dest.data()+1,&plan.offset,4);
        else if(n)std::memcpy(dest.data()+1,data.data(),n);
        return std::pair{1+n,Engine::digest(data)};
    }
    auto piece(io::View input,io::Data output,io::PayloadViews* views) {
        return (*this)(input,0,output,nullptr,views);
    }
};
struct TreeDecoder {
#ifdef FW3_AST_DUO
    duoCodec::Worker duo;
    bool allowDuo=false;
#endif
    Decoder dec;
    std::array<io::View,limits.raw/eng::limit> parts{};
    // Every file must be a single independent stored frame. A mixed
    // window needs the ordinary contiguous history for back references.
    static std::size_t storedGroup(io::View data,std::span<const io::Record> records,
                                   std::size_t raw) {
        constexpr auto overhead=5+eng::header;
        if(records.size()>ast::historyRecords || data.size()<raw ||
           data.size()-raw!=records.size()*overhead)return 0;
        for(const auto& r:records) {
            if(!r.original || r.original>eng::limit || r.stored!=r.original+overhead)return 0;
            require(r.stored<=data.size());
            auto frame=data.first(r.stored);
            if(take<Byte>(frame)!=Byte(ast::Filter::none))return 0;
            const auto length=take<std::uint32_t>(frame);
            require(length==frame.size());
            require(Engine::verifyStored({&frame,1},r.digest));
            data=data.subspan(r.stored);
        }
        require(data.empty());
        return overhead;
    }
    std::span<const io::View> borrow(io::View data,io::Data raw,U digest,bool mixed) {
#ifdef FW3_AST_DUO
        if(!data.empty() && data.front()==duoCodec::marker)return {};
#endif
        const auto count=(raw.size()+eng::limit-1)/eng::limit;
        if(!mixed || count<=1 || count>parts.size() || data.size()<raw.size()-raw.size()/8 ||
           data.size()>=raw.size()+count*(5+eng::header))
            return borrow(data,raw.size(),digest);
        auto views=std::span(parts).first(count);
        if(!dec.decode<true>(raw,0,data,digest,views))return {};
        // Combine adjacent materialized pages. Borrowed payloads are separated
        // by frame headers and must stay independent until the sink returns.
        std::size_t used=0,at=0,buffered=0;
        for(auto view:views) {
            if(view.data()==raw.data()+at)buffered+=view.size();
            else {
                if(buffered)views[used++]=raw.subspan(at-buffered,buffered);
                buffered=0;
                views[used++]=view;
            }
            at+=view.size();
        }
        if(buffered)views[used++]=raw.subspan(at-buffered,buffered);
        return views.first(used);
    }
    std::span<const io::View> borrow(io::View data,std::size_t raw,U digest) {
        const auto count=(raw+eng::limit-1)/eng::limit;
        if(!count || count>parts.size() || data.size()!=raw+count*(5+eng::header))return {};
        auto frames=std::span(parts).first(count);
        for(auto& frame:frames) {
            const auto n=std::min(raw,eng::limit);
            if(take<Byte>(data)!=Byte(ast::Filter::none) ||
               take<std::uint32_t>(data)!=n+eng::header)return {};
            frame=data.first(n+eng::header);
            data=data.subspan(frame.size());
            raw-=n;
        }
        require(Engine::verifyStored(frames,digest));
        for(auto& frame:frames)frame=frame.subspan(eng::header);
        return frames;
    }
    void operator()(io::Data window,std::size_t offset,io::View data,U digest) {
        require(!data.empty());
        auto field=data.subspan(1);
        auto output=window.subspan(offset);
#ifdef FW3_AST_DUO
        if(data.front()==duoCodec::marker){
            require(allowDuo);
            duo.decode(data,output);
            require(Engine::digest(output)==digest);
            return;
        }
#endif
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
#ifdef FW3_AST_DUO
    bool allowDuo=false;
#endif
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
    Vec serialize(std::span<const std::size_t> order={}) {
        Vec data;
        data.reserve(entries.size()*48);
        for(std::size_t i=0;i<entries.size();++i) {
            const auto& e=entries[order.empty()?i:order[i]];
            auto text=fs::path::preferred_separator=='\\' ?
                e.relative.u8string():e.relative.generic_u8string();
            require(!text.empty() && text.size()<=4096);
            // Normalize separators after conversion to avoid an intermediate
            // native path copy. A literal backslash is forbidden on POSIX.
            for(auto& c:text) {
                if constexpr(fs::path::preferred_separator=='\\') {
                    if(c==u8'\\')c=u8'/';
                } else require(c!=u8'\\');
                require(c!=u8':');
            }
            put(data,e.directory?UINT64_MAX:e.size);
            putTime(data,e.modified);
            put(data,std::uint32_t(text.size()));
            data.insert(data.end(),text.begin(),text.end());
            require(data.size()<=maxMeta);
        }
        return data;
    }
    void parse(io::View data) {
        std::u8string s;
        while(!data.empty()) {
            auto n=take<U>(data);
            auto stamp=takeTime(data);
            auto len=take<std::uint32_t>(data);
            require(len && len<=4096 && len<=data.size() && entries.size()<maxEntries);
            // Separators and dots are single bytes in UTF-8. Check components
            // without constructing and transcoding a path for each ancestor.
            std::size_t first=0;
            for(std::size_t i=0;i<=len;++i) {
                if(i!=len) {
                    auto ch=data[i];
                    require(ch && ch!=':' && ch!='\\');
                    if(ch!='/')continue;
                }
                auto size=i-first;
                require(size && !(size==1 && data[first]=='.') &&
                        !(size==2 && data[first]=='.' && data[first+1]=='.'));
                first=i+1;
            }
            s.resize(len);
            std::memcpy(s.data(),data.data(),len);
            data=data.subspan(len);
            fs::path name(s);
            require(!name.has_root_path() && name.has_filename());
            entries.push_back({std::move(name),n==UINT64_MAX?0:n,stamp,n==UINT64_MAX});
        }
    }
    template<class Emit>
    static U writeMeta(io::View src,unsigned workers,Emit emit) {
        const auto count=(src.size()+eng::limit-1)/eng::limit;
        // For one or two frames, reuse the scratch buffer without starting a pool.
        if(count<=2)workers=1;
        const bool parallel=workers>1;
        std::vector<Vec> pieces(parallel?count:0);
        U written=0;
        auto append=[&](io::View bytes) {
            emit(written,bytes);
            written+=bytes.size();
        };
        // Independent frames have no shared history. Keep only their encoded
        // bytes until the caller can publish them in original block order.
        const auto capacity=4+std::min(eng::limit,src.size())+eng::header;
        io::dispatch(count,workers,1,8,[&] {
            return [&,engine=std::make_unique<Engine>(),
                    buf=std::make_unique_for_overwrite<Byte[]>(capacity)](std::size_t i) {
                auto block=src.subspan(i*eng::limit);
                block=block.first(std::min(block.size(),eng::limit));
                auto r=engine->encode(ast::analyze(block).recipe(),block,
                                      {buf.get()+4,block.size()+eng::header});
                require(bool(r));
                auto len=std::uint32_t(r.bytes);
                std::memcpy(buf.get(),&len,4);
                if(parallel)pieces[i].assign(buf.get(),buf.get()+4+r.bytes);
                else append({buf.get(),4+r.bytes});
            };
        });
        for(auto& piece:pieces)append(piece);
        return written;
    }
    static std::size_t metaFrames(std::size_t raw,std::size_t packed) {
        require(raw<=maxMeta);
        const auto count=(raw+eng::limit-1)/eng::limit;
        constexpr auto overhead=sizeof(std::uint32_t)+eng::header;
        require(packed>=count*(overhead+1) && packed<=raw+count*overhead);
        return count;
    }
    static std::unique_ptr<Byte[]> expandMeta(io::View src,std::size_t raw,unsigned workers) {
        const auto count=metaFrames(raw,src.size());
        // Validate every boundary before allocating the output or dispatching.
        std::vector<io::View> frames;
        frames.reserve(count);
        for(std::size_t i=0;i<count;++i) {
            auto len=take<std::uint32_t>(src);
            require(len>eng::header && len<=src.size() &&
                    len<=eng::header+std::min(eng::limit,raw-i*eng::limit));
            frames.push_back(src.first(len));
            src=src.subspan(len);
        }
        require(src.empty());
        const bool parallel=count>2 && workers>1;
        auto result=parallel?std::make_unique_for_overwrite<Byte[]>(raw):std::make_unique<Byte[]>(raw);
        auto decode=[&](Engine& engine,std::size_t i) {
            const auto pos=i*eng::limit;
            auto block=io::Data(result.get()+pos,std::min(eng::limit,raw-pos));
            auto r=engine.decode(frames[i],block);
            require(bool(r) && r.bytes==block.size());
        };
        if(!parallel) {
            Engine engine;
            for(std::size_t i=0;i<count;++i)decode(engine,i);
        } else io::dispatch(count,workers,1,8,[&] {
            return [&,engine=std::make_unique<Engine>()](std::size_t i) {decode(*engine,i);};
        });
        return result;
    }
    template<class Input,class Progress>
    U encode(auto& archive,unsigned workers,Input input,Progress progress) {
        auto t=Clock::now();
        layout();
        Header h;
        io::ReplicaSamples samples;
        {
            const auto small=std::span(files).subspan(large.size());
            auto accept=[&](auto row,auto columns,auto copies,auto size,
                            std::span<const std::size_t> source={}) {
                if(!source.empty())return samples.mapped(small,source,columns,size,input,ast::similarReplica,workers);
                return samples.plan(small,row,columns,copies,size,input,ast::similarReplica,workers);
            };
            auto data=entries.size()-files.size()<2 ? serialize() :
                serialize(io::groupReplicas(entries,small,limits.raw,limits.group,accept,samples));
            h.raw=data.size();
            h.metaHash=Engine::digest(data);
            h.packed=writeMeta(data,workers,[&](U offset,io::View bytes) {
                archive.write(sizeof(h)+offset,bytes);
            });
        }
        h.records=index.size();
        if(diagnostics)std::cout<<"metadata "<<h.raw<<" packed "<<h.packed<<std::endl;
        phase("scan_meta",t);
        auto start=sizeof(h)+h.packed+table().size();
        const auto parallelGroups=std::min(workers,unsigned(ends.size()));
        std::optional<ast::FrameHelpers> helpers;
        if(large.size()==1 && ends.empty() && workers>1) {
            const auto lanes=std::min<std::size_t>(workers,limits.budget/limits.lane());
            helpers.emplace(ast::spareWorkers(index.size(),lanes));
        } else if(large.size()>1 && workers>=2*io::Ramp::initial) {
            // Unequal stripe lengths leave some lanes idle at the end.
            // Reuse those contexts only. Never launch extra threads here.
            helpers.emplace();
        }
        auto* team=helpers?&*helpers:nullptr;
        std::atomic<bool> written{false};
        U tail=io::collect(archive,start,index,limits,workers,
            [&](auto i){return input(files[i]);},
            [parallelGroups,team,multiple=large.size()>1,&written](io::Ramp* startup) {
                auto worker=std::make_unique<TreeEncoder>(parallelGroups,
                    multiple && !startup ? nullptr : team);
                worker->enc.startup=startup;
#ifdef FW3_AST_DUO
                worker->written=&written;
#endif
                return worker;
            },large,ends,progress,samples.views());
        checkSizes();
        h.indexHash=Engine::digest(table());
#ifdef FW3_AST_DUO
        if(written.load(std::memory_order_relaxed))h.magic=duoSignature;
#endif
        archive.write(0,bytes(h));
        archive.write(sizeof(h)+h.packed,table());
        return tail;
    }
    void read(auto& archive,unsigned workers=1) {
        Header h;
        archive.read(0,bytes(h));
#ifdef FW3_AST_DUO
        allowDuo=h.magic==duoSignature;
        if(allowDuo)h.magic=signature;
#endif
        require(h.magic==signature && h.raw<=maxMeta && h.packed<=maxMeta+4096*4 && h.records<=maxEntries);
        metaFrames(h.raw,h.packed);
        require(archive.size()>=sizeof(h)+h.packed+h.records*sizeof(io::Record));
        {
            auto packed=std::make_unique_for_overwrite<Byte[]>(h.packed);
            archive.read(sizeof(h),{packed.get(),h.packed});
            auto decoded=expandMeta({packed.get(),h.packed},h.raw,workers);
            packed.reset();
            const io::View data(decoded.get(),h.raw);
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
