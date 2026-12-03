#pragma once
#include "Fw3Ui.hpp"
#include "image.hpp"
#include <array>
#include <condition_variable>
#include <deque>
#include <optional>
#include <thread>
#include <unordered_map>

namespace imageview {
inline constexpr UINT folderReadyMessage = WM_APP + 8;

class FolderView {
    struct Catalog {
        fs::path path;
        std::vector<Item> items;
        const wchar_t* error = nullptr;
    };
    struct Work {
        uint64_t generation;
        size_t index;
        int edge;
    };
    struct Result {
        Work work;
        std::shared_ptr<Image> image;
    };
    struct Thumbnail {
        std::shared_ptr<Image> image;
        int edge;
        uint64_t lastUse;
    };

    static constexpr int sizes[]{88, 120, 160, 208, 256};
    HWND owner, scrollbar = nullptr;
    const fw3::ui::Context& ui;
    HDC bitmapDc = nullptr;
    fs::path directory;
    std::wstring requestedName;
    std::shared_ptr<const Catalog> catalog;
    std::unordered_map<size_t, Thumbnail> cache;
    size_t cacheBytes = 0;
    uint64_t useClock = 0;
    std::optional<size_t> selection;
    RECT area{}, tiles{};
    int size = 2, edge = 1, margin = 0, gap = 0, labelHeight = 0;
    int columns = 1, pitch = 1, left = 0, scroll = 0, maxScroll = 0;
    int wheelDelta = 0;
    bool shown = false, revealSelection = false, stale = false;

    std::mutex lock;
    std::condition_variable ready;
    std::atomic<uint64_t> generation{0};
    bool stopping = false;
    std::optional<fs::path> scan;
    std::deque<Work> queue;
    std::array<std::optional<Work>, 2> inFlight;
    std::array<std::thread, 2> workers;
    std::shared_ptr<const Catalog> scanned, queuedCatalog;
    std::vector<Result> completed;
    size_t wantedFirst = 0, wantedLast = 0;
    int wantedEdge = 0;

    void run(size_t worker);
    std::shared_ptr<const Catalog> enumerate(fs::path path, uint64_t stamp);
    void queue_visible();
    void align_selection();
    void update_scrollbar();
    void scroll_to(int position);
    void select(size_t index, bool reveal);
    void remember(Result result);
    [[nodiscard]] RECT tile(size_t index) const;
    [[nodiscard]] std::pair<size_t, size_t> visible() const;
public:
    FolderView(HWND window, const fw3::ui::Context& context) : owner(window), ui(context) {}
    ~FolderView();
    void open(fs::path path, std::wstring initialName);
    void folder_changed(const fs::path& path);
    void hide();
    void layout(RECT viewport);
    void theme_changed();
    [[nodiscard]] bool active() const { return shown; }
    [[nodiscard]] size_t count() const { return catalog ? catalog->items.size() : 0; }
    [[nodiscard]] const fs::path& path() const { return directory; }
    [[nodiscard]] fs::path selected_path() const;
    void set_size(int value);
    [[nodiscard]] int size_index() const { return size; }
    [[nodiscard]] bool can_resize(int direction) const;
    void collect();
    void paint(HDC dc, RECT dirty);
    [[nodiscard]] bool pointer(POINT point);
    void wheel(int delta);
    [[nodiscard]] bool scroll_message(HWND control, UINT command);
    [[nodiscard]] bool key(WPARAM key);
};
}
