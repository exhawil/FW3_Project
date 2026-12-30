#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace imageview {
namespace fs = std::filesystem;

struct FileHandle {
    HANDLE value = nullptr;
    FileHandle() = default;
    explicit FileHandle(HANDLE handle) : value(handle) {}
    ~FileHandle() { reset(); }
    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
    void reset(HANDLE handle = nullptr) {
        if (*this) CloseHandle(value);
        value = handle;
    }
};

struct Item {
    std::wstring name;
    uint32_t index = 0;
};
struct Content {
    std::unique_ptr<unsigned char[]> bytes;
    DWORD size = 0;
};
struct Error {
    const wchar_t* message;
};
class Archive;
struct Selection {
    uint32_t page = 0;
    std::wstring entry;
    std::shared_ptr<Archive> gallery;
    bool specified() const { return page || !entry.empty(); }
};

bool is_image(std::wstring_view name);
bool is_archive(const fs::path& path);
fs::path long_path(const fs::path& path);
void sort_items(std::vector<Item>& items);
size_t select_page(const std::vector<Item>& items, const Selection& selection);

class ArchiveJob {
    std::mutex lock;
    FileHandle job{CreateJobObjectW(nullptr, nullptr)};
    bool stopped = false;
public:
    ArchiveJob();
    bool start(const PROCESS_INFORMATION& info);
    void cancel();
};

class Archive {
    FileHandle input, output, process;
    std::mutex streamLock;
    std::vector<Item> catalog(bool gallery);
public:
    std::vector<Item> galleryItems;
    void connect_gallery();
    ~Archive();
    std::vector<Item> open(ArchiveJob& job, const fs::path& path);
    Content read(uint32_t index);
};
}
