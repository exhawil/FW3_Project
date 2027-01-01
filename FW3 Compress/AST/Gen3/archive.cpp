#include "stream_api.hpp"
#include "tree.hpp"
#include "dispatch.hpp"
#include "archive_paths.h"
#include "volumes.h"
#include "cpu.hpp"
#include <libdeflate.h>
#define XXH_INLINE_ALL
#include <xxhash.h>
#include <set>
#include <future>
#include <cstring>

namespace fw3::archive {
namespace {
namespace fs=std::filesystem;
namespace io=ast::io;
using Byte=unsigned char;
using Vec=std::vector<Byte>;
constexpr U magic=0x0003545341335746ull;
constexpr size_t maxEntries=1000000,maxMeta=256u<<20;
struct Header {
    U signature=magic,raw=0,offset=0,meta=0,stored=0,digest=0;
};
static_assert(sizeof(Header)==48);
void require(bool ok){
    if(!ok)throw std::runtime_error("Invalid or damaged AST Gen3 archive");
}
template<class T> Buffer bytes(T& v){return {reinterpret_cast<Byte*>(&v),sizeof(v)};}
U checksum(Header& h,View data){
    return XXH3_64bits_withSeed(data.data(),data.size(),XXH3_64bits(&h,offsetof(Header,digest)));
}
template<class T> void put(Vec& out,T v){
    auto field=bytes(v);
    out.insert(out.end(),field.begin(),field.end());
}
template<class T> T take(View& in){
    T v;
    require(in.size()>=sizeof(v));
    std::memcpy(&v,in.data(),sizeof(v));
    in=in.subspan(sizeof(v));
    return v;
}
struct Tree {
    std::vector<io::Entry> entries;
    U total=0;
    explicit Tree(const Catalog& rows){
        require(rows.size()<=maxEntries);
        entries.reserve(rows.size());
        auto less=[](const fs::path& a,const fs::path& b){
            return volumes::PathLess{}(a.native(),b.native());
        };
        std::set<fs::path,decltype(less)> names(less);
        for(auto& e:rows){
            require(e.modified<=INT64_MAX && e.size<=INT64_MAX-total && (!e.directory || !e.size));
            auto name=checked_archive_path(e.name.native());
            require(name.native()==e.name.native() && names.insert(name).second);
            total+=e.size;
            entries.push_back({std::move(name),e.size,io::Modified(io::Modified::duration(e.modified)),e.directory});
        }
    }
};

Vec serialize(const Catalog& rows){
    Vec data;
    for(auto& e:rows){
        auto text=e.name.generic_u8string();
        require(!text.empty() && text.size()<=4096);
        put(data,e.directory?UINT64_MAX:e.size);
        put(data,e.modified);
        put(data,e.packed);
        put(data,std::uint32_t(text.size()));
        data.insert(data.end(),text.begin(),text.end());
        require(data.size()<=maxMeta);
    }
    return data;
}
Catalog parse(View data,U payload){
    Catalog rows;
    while(!data.empty()){
        U n=take<U>(data),stamp=take<U>(data),packed=take<U>(data);
        auto len=take<std::uint32_t>(data);
        require(len && len<=4096 && len<=data.size() && rows.size()<maxEntries);
        require(packed<=payload && ((n!=UINT64_MAX && n) || !packed));
        payload-=packed;
        std::u8string s(len,u8' ');
        std::memcpy(s.data(),data.data(),len);
        data=data.subspan(len);
        for(auto c:s)require(c && c!=u8':' && c!=u8'\\');
        fs::path name(s);
        require(!name.has_root_path() && name.has_filename() && name.generic_u8string()==s);
        name.make_preferred();
        rows.push_back({std::move(name),n==UINT64_MAX?0:n,stamp,n==UINT64_MAX,packed});
    }
    return rows;
}
void writeCatalog(io::File& out,Header& h,const Catalog& rows){
    auto data=serialize(rows);
    h.meta=data.size();
    if(data.size()>=256){
        Vec packed(data.size()-1);
        auto c=libdeflate_alloc_compressor(1);
        if(!c)throw std::bad_alloc();
        auto n=libdeflate_deflate_compress(c,data.data(),data.size(),packed.data(),packed.size());
        libdeflate_free_compressor(c);
        if(n){packed.resize(n);data.swap(packed);}
    }
    h.stored=data.size();
    h.digest=checksum(h,data);
    if(!data.empty())out.write(h.offset,data);
    out.write(0,bytes(h));
    require(out.size()==h.offset+h.stored);
}
Catalog readCatalog(io::File& in,Header& h){
    auto size=in.size();
    require(size>=sizeof(h));
    in.read(0,bytes(h));
    if(h.signature!=magic)throw std::runtime_error("Expected FW3 AST Gen3 archive");
    require(h.raw<=INT64_MAX && h.meta<=maxMeta && h.stored<=h.meta && h.offset>=sizeof(h)+24 &&
            h.offset<=size && size-h.offset==h.stored);
    Vec data(h.stored);
    if(h.stored)in.read(h.offset,data);
    require(h.digest==checksum(h,data));
    if(h.stored<h.meta){
        require(h.stored && h.meta<=h.stored*1032);
        Vec decoded(h.meta);
        auto d=libdeflate_alloc_decompressor();
        if(!d)throw std::bad_alloc();
        size_t taken=0;
        auto rc=libdeflate_deflate_decompress_ex(d,data.data(),data.size(),decoded.data(),decoded.size(),&taken,nullptr);
        libdeflate_free_decompressor(d);
        require(rc==LIBDEFLATE_SUCCESS && taken==h.stored);
        data.swap(decoded);
    }
    return parse(data,h.offset-sizeof(h));
}

struct Slice {size_t id;U offset,start,length;bool last;};
// A single cursor owns file boundaries. Parallel lanes never share a file
// within a batch. The next batch starts after all current lanes have joined.
struct Cursor {
    const std::vector<io::Entry>& entries;
    size_t id=0;
    U offset=0;
    void split(U count,auto visit){
        U start=0;
        while(id<entries.size()){
            auto& e=entries[id];
            if(e.directory){++id;continue;}
            if(start==count && e.size)break;
            U n=std::min(count-start,e.size-offset);
            bool last=offset+n==e.size;
            visit(Slice{id,offset,start,n,last});
            start+=n;
            if(last){++id;offset=0;}
            else offset+=n;
        }
        require(start==count);
    }
    void batch(U count,unsigned workers,auto visit){
        std::vector<Slice> parts;
        split(count,[&](Slice s){parts.push_back(s);});
        io::dispatch(parts.size(),workers,1,32,[&]{
            return [&](size_t i){visit(parts[i]);};
        });
    }
    void complete(){require(id==entries.size() && !offset);}
};
unsigned lanes(unsigned workers,U total){
    if(!available())throw std::runtime_error("AST Gen3 requires an x86-64-v3 CPU (AVX2 and BMI2).");
    return unsigned(std::min<U>(std::clamp(workers,1u,32u),1+total/(4u<<20)));
}
}
void pack(Catalog rows,void* handle,unsigned workers,const Source& source,
          const std::function<void(U)>& progress){
    Tree tree(rows);
    io::DirectoryPlan{tree.entries};
    Header h;
    h.raw=tree.total;
    auto threads=lanes(workers,h.raw);
    io::File out(handle);
    Cursor input{tree.entries},account{tree.entries};
    std::unique_ptr<io::File> open;
    auto gather=[&](Buffer data){
        // The previous file can end while another lane opens the next
        // spanning file. Give them distinct owners until dispatch joins.
        auto previous=std::move(open);
        input.batch(data.size(),workers,[&](Slice s){
            auto file=s.offset?std::move(previous):std::make_unique<io::File>(source(s.id).get(),io::File::Mode::read);
            require(file && file->size()==tree.entries[s.id].size);
            if(s.length)file->read(s.offset,data.subspan(s.start,s.length));
            if(s.last)file->close();
            else open=std::move(file);
        });
        progress(data.size());
    };
    // Distribute each packet's stored bytes by intersecting raw ranges.
    auto charge=[&](U raw,U packed){
        account.split(raw,[&](Slice s){
            if(s.length)rows[s.id].packed+=packed*(s.start+s.length)/raw-packed*s.start/raw;
        });
    };
    if(!h.raw){gather({});charge(0,0);}
    h.offset=encode(out,sizeof(h),h.raw,threads,gather,charge);
    input.complete();
    account.complete();
    writeCatalog(out,h,rows);
    out.close();
}
void read(const fs::path& path,unsigned workers,const std::function<void(const Catalog&)>& prepare,
          const Sink& sink,const Extraction* extraction){
    io::File in(path,io::File::Mode::read);
    Header h;
    auto rows=readCatalog(in,h);
    Tree tree(rows);
    require(h.raw==tree.total);
    io::DirectoryPlan plan(tree.entries);
    auto threads=sink?lanes(workers,h.raw):1;
    prepare(rows);
    if(!sink)return;
    if(extraction && !extraction->selected.empty())require(extraction->selected.size()==rows.size());
    Cursor output{tree.entries};
    std::vector<size_t> ahead;
    U start=0;
    std::atomic<bool> caughtUp{false};
    // Destroy the future before the slot map and the validated plan, even
    // when decoding throws. Only the sequential scatter stream owns sent.
    std::future<void> opening;
    if(extraction && extraction->freshLocalNtfs && extraction->reserve &&
       workers>=4 && h.raw>=(64u<<20) && extraction->selected.empty()){
        U pos=0;
        for(size_t i=0;i<rows.size() && ahead.size()<1024;++i){
            auto& row=rows[i];
            if(row.directory)continue;
            if(pos>=(64u<<20) && row.size<=131072){
                if(ahead.empty())start=pos;
                ahead.push_back(i);
            }
            pos+=row.size;
        }
    }
    U sent=0;
    auto scatter=[&](View data){
        sent+=data.size();
        // Zero-length entries may be emitted at the preceding range end.
        if(opening.valid() && sent>=start){
            caughtUp.store(true,std::memory_order_relaxed);
            opening.get();
        }
        output.batch(data.size(),workers,[&](Slice s){
            if(extraction && !extraction->selected.empty() && !extraction->selected[s.id])return;
            sink(s.id,s.offset,data.subspan(s.start,s.length),s.last,plan);
        });
        if(sent==data.size() && sent<start && ahead.size()>=64){
            opening=std::async(std::launch::async,[&]{
                io::dispatch(ahead.size(),std::min(4u,workers/2),1,4,[&]{
                    return [&](size_t slot){
                        if(!caughtUp.load(std::memory_order_relaxed))
                            extraction->reserve(ahead[slot],plan);
                    };
                });
            });
        }
    };
    decode(in,sizeof(h),h.offset,h.raw,threads,scatter);
    if(!h.raw)scatter({});
    output.complete();
    if(extraction && extraction->finish)extraction->finish(plan);
}
}
