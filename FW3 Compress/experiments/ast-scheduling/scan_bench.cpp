#include "tree.hpp"
#include <chrono>
#include <iostream>

// Run from the input directory. Time enumeration only, checking all entries
// against the serial traversal outside the measured interval.
int main() {
    using namespace fw3::ast::io;
    using Clock=std::chrono::steady_clock;
    try {
        const auto root=std::filesystem::current_path();
        const auto reference=enumerateTree(root);
        std::cout<<"workers,seconds,entries\n";
        for(unsigned workers:{1,4,8,8,4,1,4,1,8}) {
            auto start=Clock::now();
            auto entries=enumerateTree(root,workers);
            auto elapsed=std::chrono::duration<double>(Clock::now()-start).count();
            if(!std::equal(entries.begin(),entries.end(),reference.begin(),reference.end(),
                [](const Entry& a,const Entry& b) {
                    return a.relative==b.relative && a.modified==b.modified &&
                        a.directory==b.directory && a.size==b.size;
                }))throw std::runtime_error("tree changed or traversal mismatch");
            std::cout<<workers<<','<<elapsed<<','<<entries.size()<<std::endl;
        }
    } catch(const std::exception& error) {
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
