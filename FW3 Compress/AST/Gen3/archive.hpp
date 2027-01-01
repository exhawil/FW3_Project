#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <vector>
namespace fw3::ast::io {class DirectoryPlan;}
namespace fw3::archive {
struct Item {
    std::filesystem::path name;
    std::uint64_t size,modified;
    bool directory;
    std::uint64_t packed=0;
};
using Catalog=std::vector<Item>;
using Sink=std::function<void(std::size_t,std::uint64_t,std::span<const unsigned char>,bool,const ast::io::DirectoryPlan&)>;
using Source=std::function<std::reference_wrapper<const std::filesystem::path>(std::size_t)>;
void pack(Catalog,void* handle,unsigned workers,
          const Source& source,
          const std::function<void(std::uint64_t)>& progress);
// The prepare callback knows the destination only after resolving the archive roots.
struct Extraction {
    // Runs after the last output worker joins, while the validated tree is alive.
    std::function<void(const ast::io::DirectoryPlan&)> finish;
    bool freshLocalNtfs=false;
    std::function<void(size_t,const ast::io::DirectoryPlan&)> reserve;
    // Empty means all files. Otherwise indexed by catalog entry.
    std::vector<std::uint8_t> selected;
};
void read(const std::filesystem::path&,unsigned workers,
          const std::function<void(const Catalog&)>& prepare,const Sink& sink={},
          const Extraction* extraction=nullptr);
}
