#pragma once
#include <filesystem>
#include <functional>
#include <span>
#include <vector>
namespace fw3::archive {
struct Item {
    std::filesystem::path name;
    std::uint64_t size,modified;
    bool directory;
    std::uint64_t packed=0;
};
using Catalog=std::vector<Item>;
using Sink=std::function<void(std::size_t,std::uint64_t,std::span<const unsigned char>,bool)>;
void pack(const Catalog&,void* handle,unsigned workers,
          const std::function<std::filesystem::path(std::size_t)>& source,
          const std::function<void(std::uint64_t)>& progress);
void read(const std::filesystem::path&,unsigned workers,
          const std::function<void(const Catalog&)>& prepare,const Sink& sink={});
}
