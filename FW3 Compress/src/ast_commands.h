#pragma once
#include "ast/archive.hpp"
#include "tree.hpp"

namespace ast_commands {
using fw3::archive::Catalog;
static bool is_ast(const fs::path& path) {return lower(path.extension().wstring())==L".ast";}
static uint64_t total(const Catalog& rows) {
    uint64_t n=0;
    for(auto& row:rows) {
        if(row.size>INT64_MAX-n)fail("AST size overflow");
        n+=row.size;
    }
    return n;
}
static vector<ListingRow> list(const fs::path& path) {
    vector<ListingRow> result;
    fw3::archive::read(path,1,[&](auto& rows){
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
    },[](size_t,uint64_t,auto data,bool){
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
    fw3::archive::pack(rows,file.h,threads,[&](size_t i){return items[i].source;},[](uint64_t n){
        if(cancelled())fail("Cancelled");
        advance(n);
    });
    set_phase(OperationPhase::finalizing);
    dest=tmp.commitNumbered(dest);
    results.emplace_back(dest,false);
    wcout<<L"Created: "<<dest.wstring()<<L"\n";
}

struct Pending {
    Handle file;
    TemporaryOutput temp;
    explicit Pending(const fs::path& path):temp(path,&file) {}
};
struct Target {
    fs::path path;
    uint64_t modified=0;
    bool overwrite=false;
    unique_ptr<Pending> pending;
};
static bool identical(HANDLE fresh,const fs::path& old) {
    Handle other;
    other.h=CreateFileW(old.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(other.h==INVALID_HANDLE_VALUE)return false;
    LARGE_INTEGER a{},b{};
    if(!GetFileSizeEx(other.h,&a)||!GetFileSizeEx(fresh,&b)||a.QuadPart!=b.QuadPart)return false;
    if(!SetFilePointerEx(fresh,{},nullptr,FILE_BEGIN))fail("Cannot compare AST file");
    vector<unsigned char> x(65536),y(x.size());
    while(a.QuadPart>0) {
        DWORD n=static_cast<DWORD>(min<LONGLONG>(a.QuadPart,x.size())),m=0;
        if(!ReadFile(fresh,x.data(),n,&m,nullptr)||m!=n || !ReadFile(other.h,y.data(),n,&m,nullptr)||m!=n)
            fail("Cannot compare AST file");
        if(memcmp(x.data(),y.data(),n))return false;
        a.QuadPart-=n;
    }
    return true;
}
static void extract(const fs::path& path,fs::path output,unsigned threads,const ExtractionSources& sources,bool aggregate) {
    if(previewChanges)fail("Change preview is unavailable for AST");
    vector<Target> targets;
    vector<fw3::ast::io::Entry> tree;
    unique_ptr<fw3::ast::io::DirectoryPlan> lazy;
    mutex conflictLock;
    map<fs::path,uint64_t> times;
    atomic<bool> direct{false};
    PathNames roots;
    bool rootFile=false;
    output=output.empty()?fs::absolute(path).parent_path():fs::absolute(output).lexically_normal();
    fw3::archive::read(path,threads,[&](const Catalog& rows){
        for(auto& e:rows) {
            if(roots.size()<2)roots.insert(e.name.begin()->wstring());
            if(!e.directory && !e.name.has_parent_path())rootFile=true;
        }
        output=extraction_root(output,path,rootFile,roots);
        ExtractionDirectories dirs;
        const bool fresh=dirs.ensure(output);
        if(fresh && includePaths.empty()) {
            tree.reserve(rows.size());
            for(auto& e:rows)tree.push_back({e.name,e.size,
                fs::file_time_type(fs::file_time_type::duration(e.modified)),e.directory});
            lazy=make_unique<fw3::ast::io::DirectoryPlan>(tree);
        }
        direct=local_ntfs(output);
        targets.resize(rows.size());
        for(size_t i=0;i<rows.size();++i) {
            if(cancelled())fail("Cancelled");
            auto& e=rows[i];
            if(!included(e.name))continue;
            auto dest=output/e.name;
            if(e.directory) {
                if(!lazy && dirs.ensure(dest) && e.modified)times.emplace(dest,e.modified);
                continue;
            }
            auto& t=targets[i];
            if(!lazy && !dirs.ensure(dest.parent_path())) {
                auto attr=GetFileAttributesW(dest.c_str());
                if(attr!=INVALID_FILE_ATTRIBUTES) {
                    if(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT) || sources.contains(dest))
                        fail("Unsafe AST output conflict");
                    if(!changedOnly && !choose_overwrite(dest.wstring(),true))continue;
                    t.overwrite=true;
                }
            }
            t.path=move(dest);
            t.modified=e.modified;
        }
        if(!aggregate)set_total(total(rows));
        set_phase(OperationPhase::processing);
    },[&](size_t i,uint64_t offset,span<const unsigned char> data,bool last) {
        if(cancelled())fail("Cancelled");
        auto& t=targets.at(i);
        if(t.path.empty()){advance(data.size());return;}
        if(lazy && !t.pending)lazy->output(output,i);
        if(!offset && last && !t.pending && !t.overwrite && direct.load(memory_order_relaxed)) {
            Entry info;
            info.modified=t.modified;
            if(publish_new_small_file(info,t.path,data,direct))return;
        }
        if(!t.pending)t.pending=make_unique<Pending>(t.path);
        auto h=t.pending->file.h;
        LARGE_INTEGER pos{};
        pos.QuadPart=offset;
        if(!SetFilePointerEx(h,pos,nullptr,FILE_BEGIN) ||
           (!data.empty() && !write_output(h,data.data(),DWORD(data.size()),&t.path)))
            fail("Cannot write AST output");
        if(last) {
            if(!changedOnly || !t.overwrite || !identical(h,t.path)) {
                if(changedOnly && t.overwrite) {
                    lock_guard guard(conflictLock);
                    if(!choose_overwrite(t.path.wstring(),true)) {
                        t.pending.reset();
                        advance(data.size());
                        return;
                    }
                }
                restore_modified(h,t.modified);
                t.pending->temp.commit(t.path,t.overwrite);
            }
            t.pending.reset();
        }
        advance(data.size());
    });
    if(!aggregate)set_phase(OperationPhase::finalizing);
    if(lazy)lazy->finish(output,threads);
    restore_directory_times(times);
    if(includePaths.size()==1) {
        auto path=output/fs::path(*includePaths.begin());
        if(fs::exists(path))results.emplace_back(path,fs::is_directory(path));
    } else if(roots.size()==1 && !rootFile)results.emplace_back(output/(*roots.begin()),true);
    else results.emplace_back(output,true);
}
}
