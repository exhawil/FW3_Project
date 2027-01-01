// Run in an immutable tree. Include cache construction and destruction.
#include "tree.hpp"
#include "dispatch.hpp"
#include <chrono>
#include <cstdio>
using namespace fw3::ast::io;
using Clock=std::chrono::steady_clock;
#include <unordered_map>
namespace fs=std::filesystem;
std::vector<fs::path> frequentParents(const fs::path& root,std::span<const Entry> entries) {
    std::vector<fs::path> selected;
#ifdef _WIN32
    std::unordered_map<fs::path,std::size_t> counts;
    for(auto& e:entries)if(!e.directory)++counts[e.relative.parent_path()];
    using Item=decltype(counts)::value_type;
    std::vector<const Item*> ranked;
    for(auto& item:counts)if(item.second>1)ranked.push_back(&item);
    const auto n=std::min(InputDirectories::capacity,ranked.size());
    std::partial_sort(ranked.begin(),ranked.begin()+n,ranked.end(),[](auto a,auto b){
        return a->second>b->second;
    });
    for(std::size_t i=0;i<n;++i) {
        auto& name=ranked[i]->first;
        selected.push_back(name.empty()?root:root/name);
    }
#else
    (void)root;
    (void)entries;
#endif
    return selected;
}

int main() try {
    const auto root=std::filesystem::current_path();
    auto entries=enumerateTree(root,8);
    std::erase_if(entries,[](auto& e){return e.directory;});
    std::stable_sort(entries.begin(),entries.end(),[](auto& a,auto& b){return a.size>b.size;});
    std::puts("workers,pass,preferred,files,ms");
    for(unsigned workers:{1u,20u})for(unsigned pass=0;pass<4;++pass)for(unsigned k=0;k<2;++k) {
        bool preferred=(pass+k)%2;
        auto start=Clock::now();
        {
            std::vector<std::filesystem::path> paths;
            if(preferred)paths=frequentParents(root,entries);
            InputDirectories cache(paths);
            dispatch(entries.size(),workers,1,workers,[&]{return [&](std::size_t i){
                const auto& file=entries[i];
                File input(root/file.relative,File::Mode::read,&cache);
                if(input.size()!=file.size)throw std::runtime_error("unexpected size");
                input.close();
            };});
        }
        auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        std::printf("%u,%u,%d,%zu,%.3f\n",workers,pass,int(preferred),entries.size(),ms);
        std::fflush(stdout);
    }
    return 0;
} catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
