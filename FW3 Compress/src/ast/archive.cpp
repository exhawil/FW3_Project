#include "archive.hpp"
#include "core.hpp"
#include "../archive_paths.h"
#include "../volumes.h"
#include <set>

namespace fw3::archive {
static void validate(const Tree& t) {
    std::set<std::wstring,volumes::PathLess> names;
    for(auto& entry:t.entries) {
        auto name=checked_archive_path(entry.relative.native());
        require(name==entry.relative && names.insert(name.native()).second);
    }
}
void pack(const Catalog& rows,void* handle,unsigned workers,
          const std::function<fs::path(std::size_t)>& source,
          const std::function<void(std::uint64_t)>& progress) {
    Tree t;
    t.entries.reserve(rows.size());
    for(auto& r:rows) {
        require(r.modified<=INT64_MAX);
        t.entries.push_back({r.name,r.size,io::Modified(io::Modified::duration(r.modified)),r.directory});
    }
    validate(t);
    io::DirectoryPlan plan(t.entries);
    io::File out(handle);
    auto length=t.encode(out,workers,source,progress);
    require(out.size()==length);
    out.close();
}

void read(const fs::path& path,unsigned workers,
          const std::function<void(const Catalog&)>& prepare,const Sink& sink) {
    Tree t;
    io::File input(path,workers>1?io::File::Mode::parallel_read:io::File::Mode::read);
    t.read(input);
    validate(t);
    io::DirectoryPlan plan(t.entries);
    Catalog rows;
    rows.reserve(t.entries.size());
    for(auto& e:t.entries)
        rows.push_back({e.relative,e.size,U(e.modified.time_since_epoch().count()),e.directory});
    std::size_t k=0;
    for(auto id:t.files) {
        auto& r=rows[id];
        auto count=r.size?1+(r.size-1)/limits.raw:1;
        while(count--)r.packed+=t.index.at(k++).stored;
    }
    require(k==t.index.size());
    prepare(rows);
    if(!sink)return;
    io::restore(input,t.payload,t.index,limits,workers,nullptr,[]{return std::make_unique<TreeDecoder>();},
        nullptr,t.large,[&](auto i){return plan.parentId(t.files[i]);},t.ends,
        [&](auto i,U pos,io::View data,bool last){sink(t.files[i],pos,data,last);});
}
}
