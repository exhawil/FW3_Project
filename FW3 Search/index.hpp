#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winioctl.h>
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace ntfs {
constexpr uint64_t recordMask = (1ULL << 48) - 1;
struct Error { std::wstring text; };
struct Cancelled {};
struct Folder {
    std::wstring volume, displayPath;
    uint64_t record;
};
struct Metadata {
    uint64_t created = 0, modified = 0, size = UINT64_MAX;
    uint16_t sequence = 0, flags = 0;
    uint32_t reserved = 0;
    bool operator==(const Metadata&) const = default;
};
struct Entry {
    uint64_t parent, record;
    std::wstring name;
    bool directory;
    uint32_t next = UINT32_MAX;
    uint32_t sameRecord = UINT32_MAX;
};
// Publish immutable snapshots while copying only the blocks touched by journal replay.
template<class T> class IndexBlocks {
    static constexpr size_t blockSize = 1024;
    using Block = std::vector<T>;
    std::vector<std::shared_ptr<Block>> blocks_;
    size_t size_ = 0;
public:
    size_t size() const noexcept { return size_; }
    const T& operator[](size_t i) const noexcept { return (*blocks_[i / blockSize])[i % blockSize]; }
    T& edit(size_t i) {
        auto& block = blocks_[i / blockSize];
        if (block.use_count() != 1) block = std::make_shared<Block>(*block);
        return (*block)[i % blockSize];
    }
    void resize(size_t size, const T& value = {}) {
        const auto count = (size + blockSize - 1) / blockSize;
        blocks_.resize(count);
        for (size_t i = std::min(size_, size) / blockSize; i < count; ++i) {
            const auto length = std::min(blockSize, size - i * blockSize);
            auto& block = blocks_[i];
            if (!block) block = std::make_shared<Block>(length, value);
            else if (block->size() != length) {
                if (block.use_count() != 1) block = std::make_shared<Block>(*block);
                block->resize(length, value);
            }
        }
        size_ = size;
    }
    void push_back(T value) {
        if (!(size_ % blockSize)) {
            auto next = std::make_shared<Block>();
            next->reserve(blockSize);
            blocks_.push_back(std::move(next));
        }
        auto& current = blocks_.back();
        if (current.use_count() != 1) {
            auto next = std::make_shared<Block>(*current);
            next->reserve(blockSize);
            current = std::move(next);
        }
        current->push_back(std::move(value));
        ++size_;
    }
    [[nodiscard]] const auto& blocks() const noexcept { return blocks_; }
};
struct Index {
    IndexBlocks<Metadata> metadata;
    IndexBlocks<Entry> entries;
    IndexBlocks<uint32_t> children, records;
    std::vector<uint32_t> freeEntries;
};
Folder identify(const std::wstring& path);
std::shared_ptr<Index> readIndex(const std::wstring& volume, std::stop_token stop);
struct CacheCheckpoint {
    std::filesystem::path file;
    uint64_t serial, journal;
    int64_t nextUsn;
};
struct IndexLoad {
    std::shared_ptr<Index> index;
    std::optional<CacheCheckpoint> checkpoint;
    std::optional<size_t> updatedRecords;
    std::optional<CacheCheckpoint> cursor;
};
IndexLoad readCachedIndex(const std::wstring& volume, const std::filesystem::path& cacheFile,
                          bool rebuild, std::stop_token stop);
bool saveIndexCache(const Index& index, const CacheCheckpoint& checkpoint, std::stop_token stop);
struct LiveUpdate {
    std::shared_ptr<const Index> index;
    std::optional<CacheCheckpoint> cursor;
    std::vector<uint64_t> changed;
    bool topologyChanged = false;
    bool rebuildView = false;
    bool journalLost = false;
};
LiveUpdate pollIndex(const std::wstring& volume, const std::shared_ptr<const Index>& index,
                    const CacheCheckpoint& cursor, std::stop_token stop);

struct Row { uint32_t entry, location; };
enum FileColumn { nameColumn, extensionColumn, sizeColumn, locationColumn, createdColumn, modifiedColumn };
enum class ItemKind { All, Files, Folders };
enum class DateField { Modified, Created };
struct Filter {
    std::wstring query;
    ItemKind kind = ItemKind::All;
    std::vector<std::wstring> extensions;
    DateField dateField = DateField::Modified;
    uint64_t dateFrom = 0, dateUntil = 0;
    std::optional<uint64_t> minSize, maxSize;
    unsigned conditions() const {
        return (kind != ItemKind::All) + !extensions.empty() + (dateFrom || dateUntil) +
            (minSize.has_value() || maxSize.has_value());
    }
    bool active() const { return !query.empty() || conditions() != 0; }
    bool narrows(const Filter& previous) const noexcept {
        if (previous.query.empty()) return false;
        const auto last = previous.query.back();
        // A high surrogate can acquire a different ordinal case mapping when its pair arrives.
        return (last < 0xd800 || last > 0xdbff) && query.size() > previous.query.size() &&
            query.starts_with(previous.query) && query.find(L'\\') == query.npos &&
            kind == previous.kind && extensions == previous.extensions && dateField == previous.dateField &&
            dateFrom == previous.dateFrom && dateUntil == previous.dateUntil &&
            minSize == previous.minSize && maxSize == previous.maxSize;
    }
    bool operator==(const Filter&) const = default;
};
Filter makeFilter(std::wstring query, ItemKind kind, std::wstring_view extensionText);
bool catalogNameMatches(std::wstring_view name,const Filter& filter);
std::wstring_view extensionOf(std::wstring_view name);
struct FileTotal {
    uint64_t totalBytes = 0;
    uint32_t unknownFileSizes = 0;
    bool sizeOverflow = false;
    void add(uint64_t bytes);
    void merge(const FileTotal& child);
};
struct Listing {
    std::shared_ptr<const Index> index;
    std::shared_ptr<const IndexBlocks<std::wstring>> locations;
    std::vector<Row> rows;
    FileTotal total;
};
Listing collect(std::shared_ptr<const Index> index, const Folder& folder, bool recursive,
                std::stop_token stop, const std::vector<std::wstring>& excluded = {});
Listing filterListing(const Listing& base, const Filter& filter, std::stop_token stop);
void sort(Listing& listing, int column, bool descending, std::stop_token stop);
// The listing must already be sorted on this column.
void reverseSort(Listing& listing, int column, std::stop_token stop);
std::wstring excludePath(std::wstring_view text);
Listing updateListing(const Listing& previous, const LiveUpdate& update, const Folder& folder, bool recursive,
                      const Filter& filter, int column, bool descending,
                      const std::vector<std::wstring>& excluded, std::stop_token stop);

struct TreeNode {
    uint32_t entry = UINT32_MAX, parent = 0, depth = 0;
    uint32_t firstChild = 0, childCount = 0;
    FileTotal total;
};
struct FolderTree {
    std::shared_ptr<const Index> index;
    std::wstring rootPath;
    std::vector<TreeNode> nodes;
    uint64_t rootRecord = 0;
    const std::wstring& name(uint32_t node) const;
    std::wstring fullPath(uint32_t node) const;
};
struct TreeOrder {
    std::shared_ptr<const FolderTree> tree;
    std::vector<uint32_t> children;
    std::vector<uint32_t> nextSibling;
    std::vector<uint32_t> firstVisibleChild;
    std::vector<uint8_t> searchExpanded;
    Filter filter;
    size_t matches = 0;
};
FolderTree collectTree(std::shared_ptr<const Index> index, const Folder& folder, std::stop_token stop,
                       const std::vector<std::wstring>& excluded = {});
TreeOrder orderTree(std::shared_ptr<const FolderTree> tree, int column, bool descending,
                    std::stop_token stop, Filter filter = {});
}
