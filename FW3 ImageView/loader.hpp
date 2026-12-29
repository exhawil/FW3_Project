#pragma once
#include "image.hpp"
#include "immich.hpp"
#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

namespace imageview {
inline constexpr UINT loadedMessage = WM_APP + 1;

struct Request {
    uint64_t document, serial;
    SIZE bounds;
    size_t page = 0;
    int direction = 0;
    fs::path path;
    std::shared_ptr<ArchiveJob> job;
    Selection selection;
    bool preview = false;
    std::shared_ptr<const immich::Profile> remote;
    immich::Asset asset;
    size_t remoteCount = 0;
};

struct Result {
    uint64_t serial;
    size_t page = 0, count = 0;
    std::wstring name;
    std::shared_ptr<Image> image;
    const wchar_t* error = nullptr;
    bool catalog = false;
    uint64_t document = 0;
    bool navigation = false;
    uint32_t entryIndex = 0;
    std::wstring neighbor;
    bool original = false;
    std::shared_ptr<const immich::Original> originalFile;
};

class Loader {
    struct LocalCatalog {
        uint64_t document;
        fs::path folder;
        std::vector<Item> items;
    };
    struct CacheEntry {
        uint64_t document = 0;
        size_t page = 0;
        SIZE bounds{};
        std::shared_ptr<Image> image;
        FILETIME written{};
        uint64_t length = 0;
    };

    HWND window;
    std::mutex lock;
    std::condition_variable ready;
    std::optional<Request> pending;
    std::vector<Result> results;
    std::shared_ptr<const LocalCatalog> localCatalog;
    std::array<CacheEntry, 8> cache;
    std::atomic<uint64_t> latestDocument{0};
    std::atomic<uint64_t> latestSerial{0};
    std::atomic<bool> stopping{false};
    std::thread thread, previewThread;

    void run();
    void run_local_previews();
    bool is_local_preview() const;
    std::shared_ptr<Image> load(Decoder& decoder, Archive* archive, const fs::path& folder,
                                const Item& item, const Request& request);
    void read_page(Decoder& decoder, Archive* archive, const fs::path& folder,
                   const std::vector<Item>& items, const Request& request);
    void post(Result result);
public:
    explicit Loader(HWND hwnd) : window(hwnd) {}
    ~Loader();
    void submit(Request request);
    void cancel();
    void trim();
    std::vector<Result> take();
};
}
