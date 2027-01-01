#include "archive.hpp"
#include "core.hpp"
#include "../archive_paths.h"
#include "../volumes.h"
#include <set>

namespace fw3::archive {
static void validate(const Tree& t) {
    auto less=[](const fs::path& a,const fs::path& b) {
        return volumes::PathLess{}(a.native(),b.native());
    };
    std::set<fs::path,decltype(less)> names(less);
    auto hint=names.end();
    for(auto& entry:t.entries) {
        auto name=checked_archive_path(entry.relative.native());
        require(name==entry.relative);
        // NTFS usually enumerates siblings in order. The set still checks
        // the entire tree when the next name falls outside this interval.
        const auto count=names.size();
        hint=names.emplace_hint(hint,std::move(name));
        require(names.size()!=count);
        ++hint;
    }
}
void pack(Catalog rows,void* handle,unsigned workers,
          const Source& source,
          const std::function<void(std::uint64_t)>& progress) {
    Tree t;
    t.entries.reserve(rows.size());
    for(auto& r:rows) {
        require(r.modified<=INT64_MAX);
        t.entries.push_back({std::move(r.name),r.size,io::Modified(io::Modified::duration(r.modified)),r.directory});
    }
    validate(t);
    io::DirectoryPlan{t.entries}; // Validate parents before writing any data.
    io::File out(handle);
    auto length=t.encode(out,workers,source,progress);
    require(out.size()==length);
    out.close();
}

void read(const fs::path& path,unsigned workers,
          const std::function<void(const Catalog&)>& prepare,const Sink& sink,const Extraction* extraction) {
    Tree t;
    io::File input(path,sink && workers>1?io::File::Mode::parallel_read:io::File::Mode::read);
    t.read(input,workers);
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
    std::vector<std::uint8_t> selected;
    if(extraction && !extraction->selected.empty()) {
        require(extraction->selected.size()==rows.size());
        selected.reserve(t.files.size());
        for(auto id:t.files)selected.push_back(extraction->selected[id]);
    }
    // Limit competing CREATE_NEW calls for dense NTFS directories. Count
    // only parents receiving files, without allocating for large trees.
    if(extraction && extraction->freshLocalNtfs && workers>4 && t.files.size()>=512 && t.large.empty()) {
        std::size_t parents[8],count=0;
        for(auto id:t.files) {
            if(rows[id].size>4096) {count=0;break;}
            const auto parent=plan.parentId(id);
            if(std::find(parents,parents+count,parent)!=parents+count)continue;
            if(count==std::size(parents)) {count=0;break;}
            parents[count++]=parent;
        }
        if(count)workers=(std::min)(workers,count<=2?4u:12u);
    }
    io::restore(input,t.payload,t.index,limits,workers,nullptr,[&]{
        auto decoder=std::make_unique<TreeDecoder>();
#ifdef FW3_AST_DUO
        decoder->allowDuo=t.allowDuo;
#endif
        return decoder;
    },
        nullptr,t.large,[&](auto i){return plan.parentId(t.files[i]);},t.ends,
        [&](auto i,U pos,io::View data,bool last){sink(t.files[i],pos,data,last,plan);},
        extraction!=nullptr,selected);
    if(extraction && extraction->finish)extraction->finish(plan);
}
}
