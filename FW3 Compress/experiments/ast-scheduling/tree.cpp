#include "tree.hpp"
#include "dispatch.hpp"
#include <deque>
#include <unordered_map>
#include <system_error>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace fw3::ast::io {
namespace fs=std::filesystem;
EmptyStageGuard::EmptyStageGuard(const fs::path& path):root(path) {
    if(!fs::create_directory(root))throw std::runtime_error("staging collision");
}
EmptyStageGuard::~EmptyStageGuard() {
    if(root.empty())return;
#ifdef _WIN32
    RemoveDirectoryW(root.c_str());
#else
    ::rmdir(root.c_str());
#endif
}
std::vector<Entry> enumerateTree(const fs::path& root,[[maybe_unused]] unsigned workers) {
    std::vector<Entry> entries;
    if(!fs::is_directory(fs::symlink_status(root)))throw std::runtime_error("invalid root");
#if defined(_WIN32) && defined(_MSC_VER)
    const auto attributes=GetFileAttributesW(root.c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES || (attributes&FILE_ATTRIBUTE_REPARSE_POINT))
        throw std::runtime_error("unsupported root");
    // Use enumeration data for files. A recently populated directory's
    // timestamp in its parent's listing may still precede the last write.
    // Scan siblings concurrently but retain the original stack traversal order.
    // Each directory refers into its parent's completed, immutable listing.
    struct Listing {
        Entry* directory;
        std::vector<Entry> items;
        std::size_t firstChild=0, endChild=0;
    };
    fs::path empty;
    std::deque<Listing> tree;
    tree.push_back({nullptr,{}});
    auto scan=[&](Listing& listing) {
        const auto& relative=listing.directory?listing.directory->relative:empty;
        const auto folder=root/relative;
        if(listing.directory) {
            WIN32_FILE_ATTRIBUTE_DATA current{};
            if(!GetFileAttributesExW(folder.c_str(),GetFileExInfoStandard,&current))
                throw std::system_error(int(GetLastError()),std::system_category(),"inspect directory");
            if(!(current.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) ||
               (current.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE)))
                throw std::runtime_error("unsupported directory");
            const auto& ft=current.ftLastWriteTime;
            const auto ticks=(std::uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime;
            if(ticks>INT64_MAX)throw std::runtime_error("unsupported timestamp");
            listing.directory->modified=Modified(Modified::duration(ticks));
        }
        WIN32_FIND_DATAW info{};
        struct Search {
            HANDLE handle;
            ~Search(){if(handle!=INVALID_HANDLE_VALUE)FindClose(handle);}
        } search{FindFirstFileExW((folder/L"*").c_str(),FindExInfoBasic,&info,
            FindExSearchNameMatch,nullptr,FIND_FIRST_EX_LARGE_FETCH)};
        if(search.handle==INVALID_HANDLE_VALUE) {
            auto error=GetLastError();
            if(error==ERROR_FILE_NOT_FOUND)return;
            throw std::system_error(int(error),std::system_category(),"start enumeration");
        }
        do {
            std::wstring_view leaf(info.cFileName);
            if(leaf==L"." || leaf==L"..")continue;
            if(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE))
                throw std::runtime_error("unsupported entry");
            auto path=relative/leaf;
            const bool dir=(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
            const auto& ft=info.ftLastWriteTime;
            const auto ticks=(std::uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime;
            if(ticks>INT64_MAX)throw std::runtime_error("unsupported timestamp");
            const auto size=(std::uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
            listing.items.push_back({std::move(path),dir?0:size,Modified(Modified::duration(ticks)),dir});
        } while(FindNextFileW(search.handle,&info));
        auto error=GetLastError();
        if(error!=ERROR_NO_MORE_FILES)throw std::system_error(int(error),std::system_category(),"enumerate");
    };
    std::size_t total=0;
    for(std::size_t first=0;first<tree.size();) {
        const auto end=tree.size();
        dispatch(end-first,workers,1,8,[&]{return [&](std::size_t i){scan(tree[first+i]);};});
        for(auto i=first;i<end;++i) {
            auto& parent=tree[i];
            total+=parent.items.size();
            parent.firstChild=tree.size();
            for(auto& e:parent.items)if(e.directory)tree.push_back({&e,{}});
            parent.endChild=tree.size();
        }
        first=end;
    }
    entries.reserve(total);
    std::vector<std::size_t> stack{0};
    while(!stack.empty()) {
        auto& listing=tree[stack.back()];
        stack.pop_back();
        for(auto& e:listing.items)entries.push_back(std::move(e));
        for(auto i=listing.firstChild;i<listing.endChild;++i)stack.push_back(i);
    }
#else
    for(auto const& e:fs::recursive_directory_iterator(root)) {
        auto status=e.symlink_status();
        auto dir=fs::is_directory(status);
        if(!dir && !fs::is_regular_file(status))throw std::runtime_error("unsupported entry");
        entries.push_back({e.path().lexically_relative(root),dir?0:e.file_size(),e.last_write_time(),dir});
    }
#endif
    return entries;
}

DirectoryPlan::DirectoryPlan(std::span<const Entry> items):parents(items.size()),entries(items) {
    std::unordered_map<fs::path,std::size_t> ids;
    for(std::size_t i=0;i<items.size();++i)if(items[i].directory) {
        auto& name=items[i].relative;
        if(!name.has_filename() || name.has_root_path())throw std::runtime_error("invalid directory");
        std::size_t depth=0;
        for(const auto& part:name) {
            if(part=="." || part=="..")throw std::runtime_error("invalid path component");
            ++depth;
        }
        if(levels.size()<=depth)levels.resize(depth+1);
        const auto id=ids.size()+1;
        if(!ids.emplace(name,id).second)throw std::runtime_error("duplicate directory");
        levels[depth].push_back(id);
    }
    folders=std::make_unique<Folder[]>(ids.size()+1);
    for(std::size_t i=0;i<items.size();++i) {
        auto& name=items[i].relative;
        if(items[i].directory)folders[ids.at(name)].entry=i;
        if(name.has_parent_path()) {
            auto it=ids.find(name.parent_path());
            if(it==ids.end())throw std::runtime_error("missing directory");
            parents[i]=it->second;
        }
    }
}

void DirectoryPlan::ensure(const fs::path& root,std::size_t id) const {
    if(!id || folders[id].ready.load(std::memory_order_acquire))return;
    // Walk deep paths iteratively. Never wait for an ancestor inside call_once.
    std::vector<std::size_t> pending;
    while(id && !folders[id].ready.load(std::memory_order_acquire)) {
        pending.push_back(id);
        id=parents[folders[id].entry];
    }
    for(auto it=pending.rbegin();it!=pending.rend();++it) {
        auto& folder=folders[*it];
        std::call_once(folder.once,[&] {
            if(!fs::create_directory(root/entries[folder.entry].relative))
                throw std::runtime_error("directory collision");
            folder.ready.store(true,std::memory_order_release);
        });
    }
}
fs::path DirectoryPlan::output(const fs::path& root,std::size_t entry) const {
    ensure(root,parents.at(entry));
    return root/entries[entry].relative;
}
void DirectoryPlan::finish(const fs::path& root,unsigned workers) const {
    for(auto it=levels.rbegin();it!=levels.rend();++it) {
        dispatch(it->size(),workers,1,16,[&]{return [&](std::size_t i){
            auto id=(*it)[i];
            ensure(root,id); // Includes empty subtrees with no output requests.
            const auto& entry=entries[folders[id].entry];
            fs::last_write_time(root/entry.relative,entry.modified);
        };});
    }
}
}

