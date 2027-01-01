#pragma once
#include "file.hpp"
#include <algorithm>
#include <atomic>
#include <mutex>
#include <vector>

namespace fw3::ast::io {
struct Entry {
    std::filesystem::path relative;
    std::uint64_t size;
    Modified modified;
    bool directory;
};

// Returns parents before children. Reject links rather than traversing them.
std::vector<Entry> enumerateTree(const std::filesystem::path& root,unsigned workers=1);

// Only arm after exclusive creation. Never recursively remove a partial tree.
class EmptyStageGuard {
    std::filesystem::path root;
public:
    explicit EmptyStageGuard(const std::filesystem::path& path);
    ~EmptyStageGuard();
    EmptyStageGuard(const EmptyStageGuard&)=delete;
    EmptyStageGuard& operator=(const EmptyStageGuard&)=delete;
    void published() noexcept {root.clear();}
};

// The caller owns a fresh staging directory and publishes only on success.
class DirectoryPlan {
    struct Folder {
        std::once_flag once;
        std::atomic<bool> ready{false};
        std::size_t entry=0;
    };
    std::unique_ptr<Folder[]> folders;
    std::vector<std::size_t> parents;
    std::vector<std::vector<std::size_t>> levels;
    std::span<const Entry> entries;
    void ensure(const std::filesystem::path&,std::size_t folder) const;
public:
    explicit DirectoryPlan(std::span<const Entry> items);
    std::size_t parentId(std::size_t entry) const {return parents.at(entry);}
    std::filesystem::path output(const std::filesystem::path& root,std::size_t entry) const;
    void finish(const std::filesystem::path& root,unsigned workers) const;
};
}

