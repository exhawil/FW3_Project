#pragma once
#include "Fw3Ui.hpp"
#include "image.hpp"
#include "immich.hpp"
#include <array>
#include <condition_variable>
#include <deque>
#include <optional>
#include <thread>
#include <unordered_map>

namespace imageview {
inline constexpr UINT folderReadyMessage = WM_APP + 8;

class FolderView {
public:
    struct RemoteTile {
        std::wstring name, asset, date, detail;
        bool favorite = false;
    };
private:
    struct Catalog {
        fs::path path;
        std::vector<Item> items;
        const wchar_t* error = nullptr;
    };
    struct Work {
        uint64_t generation;
        size_t index;
        int edge;
        std::wstring asset;
        std::shared_ptr<const immich::Profile> profile;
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
    HWND owner;
    fw3::ui::VerticalScrollbar scrollbar;
    const fw3::ui::Context& ui;
    HDC bitmapDc = nullptr;
    fs::path directory;
    std::wstring requestedName;
    std::shared_ptr<const Catalog> catalog;
    std::unordered_map<size_t, Thumbnail> cache;
    size_t cacheBytes = 0;
    uint64_t useClock = 0;
    std::optional<size_t> selection;
    std::shared_ptr<const immich::Profile> remoteProfile;
    std::vector<RemoteTile> remoteItems;
    struct Section {
        size_t first, end;
        int top, imagesTop;
    };
    std::vector<Section> sections;
    UINT sectionDpi = 0;
    const wchar_t* remoteStatus = nullptr;
    std::atomic<uint64_t> visibleGeneration{0};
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
    void ensure_workers();
    void reset_items();
    void align_selection();
    void scroll_to(int position);
    void select(size_t index, bool reveal);
    void remember(Result result, size_t first, size_t last);
    const Section& section_for(size_t index) const;
    [[nodiscard]] RECT tile(size_t index) const;
    [[nodiscard]] std::pair<size_t, size_t> visible() const;
public:
    FolderView(HWND window, const fw3::ui::Context& context) : owner(window), scrollbar(window,context,L"썸네일 스크롤"), ui(context) {}
    ~FolderView();
    void open(fs::path path, std::wstring initialName);
    void open_remote(std::shared_ptr<const immich::Profile> profile);
    void close_remote();
    void append_remote(std::vector<RemoteTile> items);
    void mark_remote_favorite(size_t index, bool favorite);
    void remote_status(const wchar_t* status);
    void resume_remote(std::optional<size_t> index);
    void folder_changed(const fs::path& path);
    void hide();
    void layout(RECT viewport);
    void theme_changed();
    [[nodiscard]] bool active() const { return shown; }
    [[nodiscard]] size_t count() const { return remoteProfile ? remoteItems.size() : catalog ? catalog->items.size() : 0; }
    [[nodiscard]] std::optional<size_t> selected_index() const;
    [[nodiscard]] bool near_end() const;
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
