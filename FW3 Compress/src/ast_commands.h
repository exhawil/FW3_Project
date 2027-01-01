#pragma once
#include <optional>
#include <archive.hpp>
#include "tree.hpp"

namespace ast_commands {
using fw3::archive::Catalog;
static bool is_ast(const fs::path& path) {return lower(path.extension().wstring())==L".ast";}
static uint64_t total(const Catalog& rows,bool selection=false) {
    uint64_t n=0;
    for(auto& row:rows) {
        if(selection && !included(row.name))continue;
        if(row.size>INT64_MAX-n)fail("AST size overflow");
        n+=row.size;
    }
    return n;
}
static vector<ListingRow> list(const fs::path& path,unsigned threads) {
    vector<ListingRow> result;
    fw3::archive::read(path,threads,[&](auto& rows){
        result.reserve(rows.size());
        for(auto& row:rows) {
            auto name=row.name.generic_wstring();
            if(row.directory)name+=L'/';
            result.push_back({move(name),row.size,row.directory,row.packed,unix_seconds(row.modified),row.modified});
        }
    });
    return result;
}
static size_t test(const fs::path& path,unsigned threads) {
    size_t count=0;
    fw3::archive::read(path,threads,[&](auto& rows){
        count=rows.size();
        set_total(total(rows));
        set_phase(OperationPhase::processing);
    },[](size_t,uint64_t,auto data,bool,const auto&){
        if(cancelled())fail("Cancelled");
        advance(data.size());
    });
    return count;
}

static void create(const vector<fs::path>& inputs,fs::path dest,unsigned threads,bool exclude) {
    dest=fs::absolute(dest).lexically_normal();
    const auto parent=fs::weakly_canonical(dest.parent_path());
    vector<CompressionInput> items;
    CommonInputs common;
    PathNames roots;
    for(auto& raw:inputs) {
        auto input=normalize_compression_input(raw);
        auto name=input.filename();
        if(name.empty() || !roots.insert(name.native()).second)fail("Invalid or duplicate AST input name");
        if(fs::is_directory(input) && output_inside_input(input,parent))fail("Output AST cannot be inside an input folder");
        if(!progress && !exclude && fs::is_directory(input)) {
            CompressionInput top{input,name};
            if(!GetFileAttributesExW(input.c_str(),GetFileExInfoStandard,&top.info))fail("Cannot access AST input");
            items.push_back(move(top));
            for(auto& e:fw3::ast::io::enumerateTree(input,threads)) {
                CompressionInput item{input/e.relative,name/e.relative};
                auto& info=item.info;
                info.dwFileAttributes=e.directory?FILE_ATTRIBUTE_DIRECTORY:FILE_ATTRIBUTE_NORMAL;
                info.nFileSizeHigh=DWORD(e.size>>32);
                info.nFileSizeLow=DWORD(e.size);
                auto ticks=uint64_t(e.modified.time_since_epoch().count());
                info.ftLastWriteTime={DWORD(ticks),DWORD(ticks>>32)};
                items.push_back(move(item));
            }
        } else collect_compression_inputs(input,name,items,common,exclude);
    }
    filter_compression_inputs(items,common,exclude);
    Catalog rows;
    rows.reserve(items.size());
    for(auto& item:items) {
        auto& info=item.info;
        bool dir=(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
        auto size=dir?0:((uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow);
        rows.push_back({move(item.relative),size,file_ticks(info.ftLastWriteTime),dir});
    }
    set_total(total(rows));
    set_phase(OperationPhase::processing);
    Handle file;
    TemporaryOutput tmp(dest,&file);
    fw3::archive::pack(move(rows),file.h,threads,[&](size_t i){return cref(items[i].source);},[](uint64_t n){
        if(cancelled())fail("Cancelled");
        advance(n);
    });
    set_phase(OperationPhase::finalizing);
    dest=tmp.commitNumbered(dest);
    results.emplace_back(dest,false);
    wcout<<L"Created: "<<dest.wstring()<<L"\n";
}

struct Pending {
    Handle file,existing;
    optional<TemporaryOutput> temp;
    uint64_t written=0;
    Pending(const fs::path& path,bool compare,uint64_t size) {
        if(compare) {
            existing.h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
                                   OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
            if(existing.h!=INVALID_HANDLE_VALUE) {
                BY_HANDLE_FILE_INFORMATION info{};
                if(!GetFileInformationByHandle(existing.h,&info) ||
                   (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))
                    fail("Cannot compare AST file");
                if(((uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow)==size)return;
                closeExisting();
            }
        }
        temp.emplace(path,&file);
    }
    void closeExisting() {
        CloseHandle(existing.h);
        existing.h=INVALID_HANDLE_VALUE;
    }
    // Keep one read handle across verified pieces. Readers may coexist,
    // but the matching prefix cannot be modified or replaced underneath us.
    bool matches(const fs::path& path,span<const unsigned char> bytes) {
        unsigned char buffer[65536];
        auto read=[&](DWORD n) {
            if(cancelled())fail("Cancelled");
            DWORD got=0;
            if(!ReadFile(existing.h,buffer,n,&got,nullptr) || got!=n)fail("Cannot compare AST file");
        };
        while(!bytes.empty()) {
            const auto n=DWORD(min(bytes.size(),sizeof(buffer)));
            read(n);
            if(memcmp(buffer,bytes.data(),n)) {
                // Only earlier, fully compared pieces need replay. The caller
                // still owns the complete current piece, including its prefix.
                temp.emplace(path,&file);
                if(written && !SetFilePointerEx(existing.h,{},nullptr,FILE_BEGIN))fail("Cannot compare AST file");
                for(auto left=written;left;) {
                    const auto chunk=DWORD(min<uint64_t>(left,sizeof(buffer)));
                    read(chunk);
                    if(!write_output(file.h,buffer,chunk,&path))fail("Cannot write AST output");
                    left-=chunk;
                }
                closeExisting();
                return false;
            }
            bytes=bytes.subspan(n);
        }
        return true;
    }
};
struct Target {
    fs::path path;
    uint64_t modified=0,size=0;
    bool overwrite=false;
    unique_ptr<Pending> pending;
    unique_ptr<Handle> reserved;
};
static void extract(const fs::path& path,fs::path output,unsigned threads,const ExtractionSources& sources,bool aggregate) {
    if(previewChanges)fail("Change preview is unavailable for AST");
    vector<Target> targets;
    bool lazy=false;
    mutex conflictLock;
    map<fs::path,uint64_t> times;
    atomic<bool> direct{false};
    PathNames roots;
    bool rootFile=false;
    fw3::archive::Extraction extraction;
    extraction.reserve=[&](size_t i,const auto& plan) {
        if(cancelled())fail("Cancelled");
        auto& t=targets.at(i);
        auto file=make_unique<Handle>();
        file->h=create_reserved_output(plan.output(output,i));
        if(file->h!=INVALID_HANDLE_VALUE)t.reserved=move(file);
    };
    extraction.finish=[&](const auto& plan) {
        if(!aggregate)set_phase(OperationPhase::finalizing);
        if(lazy)plan.finish(output,threads);
    };
    output=output.empty()?fs::absolute(path).parent_path():fs::absolute(output).lexically_normal();
    fw3::archive::read(path,threads,[&](const Catalog& rows){
        for(auto& e:rows) {
            if(roots.size()<2)roots.insert(e.name.begin()->wstring());
            if(!e.directory && !e.name.has_parent_path())rootFile=true;
        }
        output=extraction_root(output,path,rootFile,roots);
        ExtractionDirectories dirs;
        const bool fresh=dirs.ensure(output);
        lazy=fresh && includePaths.empty();
        direct=local_ntfs(output);
        extraction.freshLocalNtfs=lazy && direct.load(memory_order_relaxed);
        targets.resize(rows.size());
        if(!includePaths.empty())extraction.selected.resize(rows.size());
        uint64_t skipped=0;
        for(size_t i=0;i<rows.size();++i) {
            if(cancelled())fail("Cancelled");
            auto& e=rows[i];
            if(!included(e.name))continue;
            if(!extraction.selected.empty())extraction.selected[i]=1;
            if(lazy) {
                targets[i].modified=e.modified;
                targets[i].size=e.size;
                continue;
            }
            auto dest=output/e.name;
            if(e.directory) {
                if(dirs.ensure(dest) && e.modified)times.emplace(dest,e.modified);
                continue;
            }
            auto& t=targets[i];
            if(!dirs.ensure(dest.parent_path())) {
                auto attr=GetFileAttributesW(dest.c_str());
                if(attr!=INVALID_FILE_ATTRIBUTES) {
                    if(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT) || sources.contains(dest))
                        fail("Unsafe AST output conflict");
                    if((!changedOnly || conflictPolicy==Conflict::Skip) && !choose_overwrite(dest.wstring(),true)) {
                        if(extraction.selected.empty())extraction.selected.assign(rows.size(),1);
                        extraction.selected[i]=0;
                        skipped+=e.size;
                        continue;
                    }
                    t.overwrite=true;
                }
            }
            t.path=move(dest);
            t.modified=e.modified;
            t.size=e.size;
        }
        if(!aggregate)set_total(total(rows,!includePaths.empty())-skipped);
        else if(skipped)advance(skipped);
        set_phase(OperationPhase::processing);
    },[&](size_t i,uint64_t offset,span<const unsigned char> data,bool last,const auto& plan) {
        if(cancelled())fail("Cancelled");
        auto& t=targets.at(i);
        if(lazy && !t.pending)t.path=plan.output(output,i);
        if(t.path.empty()){advance(data.size());return;}
        // Split files still use the rename transaction.
        if(!last)t.reserved.reset();
        if(!offset && last && !t.pending && !t.overwrite && (t.reserved || direct.load(memory_order_relaxed))) {
            Entry info;
            info.modified=t.modified;
            if(publish_new_small_file(info,t.path,data,direct,t.reserved.get()))return;
        }
        if(!t.pending)t.pending=make_unique<Pending>(t.path,changedOnly && t.overwrite,t.size);
        if(offset!=t.pending->written || offset>t.size || data.size()>t.size-offset ||
           last!=(offset+data.size()==t.size))fail("Unexpected AST output offset");
        if(!t.pending->temp && t.pending->matches(t.path,data)) {
            t.pending->written+=data.size();
            if(last)t.pending.reset();
            advance(data.size());
            return;
        }
        auto h=t.pending->file.h;
        if(!data.empty() && !write_output(h,data.data(),DWORD(data.size()),&t.path))
            fail("Cannot write AST output");
        t.pending->written+=data.size();
        if(last) {
            if(changedOnly && t.overwrite) {
                lock_guard guard(conflictLock);
                if(!choose_overwrite(t.path.wstring(),true)) {
                    t.pending.reset();
                    advance(data.size());
                    return;
                }
            }
            restore_modified(h,t.modified);
            t.pending->temp->commit(t.path,t.overwrite);
            t.pending.reset();
        }
        advance(data.size());
    },&extraction);
    restore_directory_times(times);
    if(includePaths.size()==1) {
        auto path=output/fs::path(*includePaths.begin());
        if(fs::exists(path))results.emplace_back(path,fs::is_directory(path));
    } else if(roots.size()==1 && !rootFile)results.emplace_back(output/(*roots.begin()),true);
    else results.emplace_back(output,true);
}
}
