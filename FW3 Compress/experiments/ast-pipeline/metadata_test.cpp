#include "../../AST/Gen2/src/ast/core.hpp"

static void append(Vec& data,std::u8string_view path) {
    put(data,U(0));
    put(data,U(unixEpoch));
    put(data,std::uint32_t(path.size()));
    data.insert(data.end(),path.begin(),path.end());
}

static void reject(const Vec& data) {
    Tree t;
    try { t.parse(data); }
    catch(const std::runtime_error&) { return; }
    throw std::runtime_error("invalid AST metadata accepted");
}

static Vec encode(io::View src,unsigned workers) {
    Vec packed;
    auto length=Tree::writeMeta(src,workers,[&](U offset,io::View piece) {
        require(offset==packed.size());
        packed.insert(packed.end(),piece.begin(),piece.end());
    });
    require(length==packed.size());
    return packed;
}

static void rejectFrames(io::View packed,std::size_t raw) {
    try { (void)Tree::expandMeta(packed,raw,20); }
    catch(const std::runtime_error&) {return;}
    throw std::runtime_error("bad metadata frames accepted");
}

static void frames() {
    require(encode({},20).empty());
    (void)Tree::expandMeta({},0,20);
    rejectFrames({},maxMeta);
    rejectFrames({},maxMeta+1);
    rejectFrames(Vec(32),0);
    Vec raw(3*eng::limit+17);
    std::uint32_t state=731;
    for(std::size_t i=0;i<raw.size();++i) {
        state=1664525u*state+1013904223u;
        raw[i]=i<eng::limit?Byte(i%13):Byte(state>>24);
    }
    for(auto length:{eng::limit,eng::limit+1,2*eng::limit,raw.size()}) {
        auto src=io::View(raw).first(length);
        auto single=encode(src,1);
        for(auto n:{2u,20u})require(encode(src,n)==single);
        for(auto n:{1u,2u,20u}) {
            auto restored=Tree::expandMeta(single,length,n);
            require(std::equal(src.begin(),src.end(),restored.get()));
        }
        rejectFrames(io::View(single).first(single.size()-1),length);
        single.push_back(0);
        rejectFrames(single,length);
        single.pop_back();
        single.back()^=1;
        rejectFrames(single,length);
        single.back()^=1;
        for(std::uint32_t len:{0u,std::uint32_t(eng::header),UINT32_MAX}) {
            std::memcpy(single.data(),&len,sizeof(len));
            rejectFrames(single,length);
        }
    }
    unsigned calls=0;
    try {
        Tree::writeMeta(raw,20,[&](U,io::View) {
            if(++calls==2)throw std::runtime_error("write failed");
        });
    } catch(const std::runtime_error&) { require(calls==2);return; }
    throw std::runtime_error("metadata write error lost");
}

static void replicas() {
    Tree source;
    for(unsigned v=0;v<3;++v) {
        fs::path parent("v"+std::to_string(v));
        source.entries.push_back({parent,0,{},true});
        for(unsigned i=0;i<48;++i)
            source.entries.push_back({parent/std::to_string(i),i%2?1024u:2048u,{},false});
    }
    source.layout();
    auto files=source.files;
    auto accept=[](auto...){return io::ReplicaLayout{true,{}};};
    io::ReplicaSamples samples;
    auto order=io::groupReplicas(source.entries,files,limits.raw,limits.group,accept,samples);
    require(order.size()==source.entries.size());
    require(files[0]==1 && files[1]==50 && files[2]==99 && files[72]==2);
    Tree decoded;
    decoded.parse(source.serialize(order));
    decoded.layout();
    require(decoded.ends==source.ends && decoded.files.size()==files.size());
    for(std::size_t i=0;i<files.size();++i) {
        const auto& a=source.entries.at(files[i]);
        const auto& b=decoded.entries.at(decoded.files[i]);
        require(a.size==b.size && a.relative==b.relative);
    }
    for(std::size_t i=0;i<3;++i)require(decoded.entries[i].directory);
    source.entries[50].relative=fs::path("v1")/"other";
    source.entries[51].relative=fs::path("v1")/"another";
    files=source.files;
    // Twenty-three names repeated three times span several windows.
    order=io::groupReplicas(source.entries,files,limits.raw,limits.group,accept,samples);
    require(!order.empty() && files[0]==3 && files[1]==52 && files[2]==101);
    Tree partial;
    partial.parse(source.serialize(order));
    partial.layout();
    for(std::size_t i=0;i<files.size();++i)
        require(partial.entries.at(partial.files.at(i)).relative==source.entries.at(files[i]).relative);
    for(unsigned j=0;j<16;++j)source.entries[50+j].relative=fs::path("v1")/("new"+std::to_string(j));
    files=source.files;
    require(io::groupReplicas(source.entries,files,limits.raw,limits.group,accept,samples).empty());
    require(files==source.files);
}

static void replicaBoundaries() {
    // Check every possible phase of the ordinary 24-file window, plus
    // smaller windows imposed by the byte limit. Each ID must be moved
    // once, with the same mapping as the prefetch cache.
    for(std::size_t width=2;width<=24;++width)for(std::size_t phase=0;phase<width;++phase) {
        io::ReplicaWindows plan;
        std::vector<std::size_t> ids,lengths;
        for(auto k:{8u,7u,5u}) {
            const auto count=k==8?64u:32u;
            plan.bands[k]={ids.size(),count};
            for(unsigned i=0;i<count;++i) {
                lengths.push_back(k);
                for(unsigned j=0;j<k;++j)ids.push_back(ids.size());
            }
        }
        constexpr std::size_t row=17;
        auto destinations=ids;
        for(auto& pos:destinations)pos+=row;
        destinations.push_back(SIZE_MAX);
        plan.pack(ids,destinations,row,width,phase);
        std::size_t before=0,after=0,i=0;
        for(auto n:lengths) {
            const auto dst=destinations[i]-row;
            before+=(phase+i)%width+n>width;
            after+=(phase+dst)%width+n>width;
            for(std::size_t j=0;j<n;++j)
                require(destinations[i+j]==row+dst+j && ids.at(dst+j)==i+j);
            i+=n;
        }
        require(destinations.back()==SIZE_MAX && after<=before);
        if(width==24 && !phase)require(before==14 && !after);
    }
}

int main() {
    replicaBoundaries();
    replicas();
    frames();
    using namespace std::literals;
    for(auto name:{u8""sv,u8"/"sv,u8"/a"sv,u8"a/"sv,u8"a//b"sv,u8"."sv,u8".."sv,
                   u8"./a"sv,u8"../a"sv,u8"a/."sv,u8"a/.."sv,u8"a/./b"sv,u8"a/../b"sv,
                   u8"C:/b"sv,u8"a:b"sv,u8"a\\b"sv,u8"a\0b"sv,u8"\0"sv,u8"a\0"sv}) {
        Vec bad;
        append(bad,u8"first");
        append(bad,name);
        append(bad,u8"last");
        reject(bad);
    }
    Vec data;
    std::u8string longName(4096,u8'x');
    append(data,longName);
    append(data,u8".a/..b/\uD55C\uAE00/c..d");
    append(data,u8"a");
    Tree t;
    t.parse(data);
    require(t.serialize()==data);
    require(t.entries.size()==3 && t.entries[0].relative.generic_u8string()==longName &&
            t.entries[1].relative.generic_u8string()==u8".a/..b/\uD55C\uAE00/c..d" &&
            t.entries[2].relative.generic_u8string()==u8"a");
    data.pop_back();
    reject(data);
    data.clear();
    append(data,longName+u8"x");
    reject(data);
    Vec siblings;
    for(auto name:{u8"\uD55C/x",u8"\uD55C/yy",u8"\uD55C/\uAE00",u8"\uD55C/z",
                   u8"\uD55C/sub/a",u8"\uD55C/sub/b",u8"\uD55C/c",u8"root",u8"other/d"})
        append(siblings,name);
    Tree paths;
    paths.parse(siblings);
    require(paths.serialize()==siblings);
    for(auto& entry:paths.entries)entry.relative.make_preferred();
    require(paths.serialize()==siblings);
    // A long ASCII leaf may fit the native path but exceed the UTF-8 limit.
    paths.entries.back().relative=fs::path(u8"\uD55C")/std::u8string(4093,u8'x');
    paths.entries[paths.entries.size()-2].relative=fs::path(u8"\uD55C/a").make_preferred();
    bool rejected=false;
    try { (void)paths.serialize(); }
    catch(const std::runtime_error&) {rejected=true;}
    require(rejected);
}
