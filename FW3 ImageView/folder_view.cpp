#include "folder_view.hpp"
#include <algorithm>
#include <cmath>
#include <shlwapi.h>

namespace imageview {
namespace {
constexpr size_t cacheLimit = 32 * 1024 * 1024;
constexpr size_t cacheEntries = 512;
constexpr size_t listLimit = 64 * 1024 * 1024;
constexpr size_t maxCompleted = 12;
constexpr int maxDecodeEdge = 512;
constexpr const wchar_t* listError = L"폴더의 이미지 목록을 읽을 수 없습니다.";

struct FindHandle {
    HANDLE value;
    ~FindHandle() { if (value != INVALID_HANDLE_VALUE) FindClose(value); }
};
}

FolderView::~FolderView() {
    {
        const std::lock_guard guard(lock);
        stopping = true;
        ++generation;
    }
    ready.notify_all();
    for (auto& worker : workers) if (worker.joinable()) CancelSynchronousIo(worker.native_handle());
    for (auto& worker : workers) if (worker.joinable()) worker.join();
    if (bitmapDc) DeleteDC(bitmapDc);
}

void FolderView::ensure_workers() {
    for (size_t i = 0; i < workers.size(); ++i) {
        if (workers[i].joinable()) continue;
        try { workers[i] = std::thread([this, i] { run(i); }); }
        catch (const std::system_error&) { break; }
    }
}

void FolderView::reset_items() {
    catalog.reset();
    remoteItems.clear();
    sections.clear();
    remoteStatus = nullptr;
    cache.clear();
    cacheBytes = 0;
    selection.reset();
    revealSelection = false;
    wheelDelta = scroll = 0;
    requestedName.clear();
    ++generation;
    ++visibleGeneration;
    scan.reset();
    scanned.reset();
    completed.clear();
    queue.clear();
    queuedCatalog.reset();
    wantedFirst = wantedLast = 0;
}

void FolderView::open(fs::path path, std::wstring initialName) {
    if (remoteProfile || path != directory || stale || (shown && initialName.empty()) || (catalog && catalog->error)) {
        stale = false;
        directory = std::move(path);
        const std::lock_guard guard(lock);
        reset_items();
        remoteProfile.reset();
        scan = directory;
        ensure_workers();
        for (auto& worker : workers) if (worker.joinable()) CancelSynchronousIo(worker.native_handle());
        if (!workers.front().joinable()) {
            scan.reset();
            catalog = std::make_shared<Catalog>(Catalog{directory, {}, listError});
        }
        ready.notify_all();
    }
    shown = true;
    requestedName = std::move(initialName);
    align_selection();
}

void FolderView::open_remote(std::shared_ptr<const immich::Profile> profile) {
    const std::lock_guard guard(lock);
    reset_items();
    directory.clear();
    remoteProfile = std::move(profile);
    remoteStatus = L"Immich 목록을 읽는 중…";
    ensure_workers();
    shown = true;
}

void FolderView::close_remote() {
    if (!remoteProfile) return;
    hide();
    const std::lock_guard guard(lock);
    reset_items();
    remoteProfile.reset();
    ready.notify_all();
}

void FolderView::append_remote(std::vector<RemoteTile> items) {
    if (!remoteProfile) return;
    for (auto& item : items) remoteItems.push_back(std::move(item));
    remoteStatus = nullptr;
    if (shown) layout(area);
}

void FolderView::mark_remote_favorite(size_t index, bool favorite) {
    if (!remoteProfile || index >= remoteItems.size()) return;
    remoteItems[index].favorite = favorite;
    if (shown) InvalidateRect(owner, &area, FALSE);
}

void FolderView::remote_status(const wchar_t* status) {
    remoteStatus = status;
    if (shown) InvalidateRect(owner, &area, FALSE);
}

void FolderView::resume_remote(std::optional<size_t> index) {
    shown = true;
    if (index && index != selection && *index < count()) select(*index, true);
}

void FolderView::folder_changed(const fs::path& path) {
    if (path == directory) stale = true;
}

void FolderView::hide() {
    if (!shown) return;
    shown = false;
    if (scrollbar) ShowWindow(scrollbar, SW_HIDE);
    const std::lock_guard guard(lock);
    wantedFirst = wantedLast = 0;
    ++visibleGeneration;
    queue.clear();
}

std::shared_ptr<const FolderView::Catalog> FolderView::enumerate(fs::path path, uint64_t stamp) {
    auto result = std::make_shared<Catalog>();
    result->path = std::move(path);
    WIN32_FIND_DATAW entry{};
    const FindHandle find{FindFirstFileExW(long_path(result->path / L"*").c_str(), FindExInfoBasic, &entry,
                                          FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH)};
    if (find.value == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND) result->error = listError;
        return result;
    }
    size_t bytes = 0;
    do {
        if (generation.load(std::memory_order_relaxed) != stamp) return {};
        if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !is_image(entry.cFileName)) continue;
        bytes += sizeof(Item) + wcslen(entry.cFileName) * sizeof(wchar_t);
        if (bytes > listLimit) {
            result->items.clear();
            result->error = L"폴더의 이미지 목록이 너무 큽니다.";
            return result;
        }
        result->items.push_back({entry.cFileName});
    } while (FindNextFileW(find.value, &entry));
    if (GetLastError() != ERROR_NO_MORE_FILES) {
        result->items.clear();
        result->error = listError;
    } else if (generation.load(std::memory_order_relaxed) == stamp) sort_items(result->items);
    return result;
}

void FolderView::run(size_t worker) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    struct Apartment {
        HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
    } apartment;
    Decoder decoder;
    std::shared_ptr<const immich::Profile> connected;
    std::unique_ptr<immich::Client> remote;
    for (;;) {
        std::optional<fs::path> directoryToScan;
        std::shared_ptr<const Catalog> input;
        Work work{};
        {
            std::unique_lock guard(lock);
            ready.wait(guard, [&] { return stopping || scan || (!queue.empty() && completed.size() < maxCompleted); });
            if (stopping) return;
            if (scan) {
                directoryToScan = std::move(scan);
                scan.reset();
                work.generation = generation.load(std::memory_order_relaxed);
            } else {
                work = queue.front();
                queue.pop_front();
                input = queuedCatalog;
                inFlight[worker] = work;
            }
        }
        if (directoryToScan) {
            std::shared_ptr<const Catalog> result;
            try { result = enumerate(*directoryToScan, work.generation); }
            catch (...) { result = std::make_shared<Catalog>(Catalog{std::move(*directoryToScan), {}, listError}); }
            const std::lock_guard guard(lock);
            if (!stopping && result && work.generation == generation) {
                scanned = std::move(result);
                PostMessageW(owner, folderReadyMessage, 0, 0);
            }
            continue;
        }
        std::shared_ptr<Image> image;
        bool interrupted = false;
        try {
            if (work.profile) {
                auto visibleStamp = visibleGeneration.load();
                const auto canceled = [&] {
                    interrupted = work.generation != generation;
                    if (!interrupted && visibleStamp != visibleGeneration) {
                        const std::lock_guard guard(lock);
                        visibleStamp = visibleGeneration.load();
                        interrupted = work.generation != generation || work.index < wantedFirst || work.index >= wantedLast;
                    }
                    return interrupted;
                };
                if (!work.asset.empty()) {
                    if (connected != work.profile) {
                        remote = std::make_unique<immich::Client>(*work.profile);
                        connected = work.profile;
                    }
                    auto content = remote->preview(work.asset, true, canceled);
                    image = decoder.read({}, &content, {work.edge, work.edge},
                                         {.latestSerial = &generation, .serial = work.generation, .thumbnail = true});
                }
            } else if (SUCCEEDED(apartment.status))
                image = decoder.read(input->path / input->items[work.index].name, nullptr, {work.edge, work.edge},
                                     {.latestSerial = &generation, .serial = work.generation, .thumbnail = true});
        } catch (...) {} // Keep the filename and tile for files that cannot be decoded.
        const std::lock_guard guard(lock);
        inFlight[worker].reset();
        if (stopping || work.generation != generation || work.index < wantedFirst || work.index >= wantedLast) continue;
        if (interrupted) {
            queue.push_back(std::move(work));
            ready.notify_all();
            continue;
        }
        const bool notify = completed.empty();
        completed.push_back({work, std::move(image)});
        if (notify) PostMessageW(owner, folderReadyMessage, 0, 0);
    }
}

bool FolderView::can_resize(int direction) const {
    const int next = size + direction;
    return next >= 0 && next < static_cast<int>(std::size(sizes));
}

void FolderView::set_size(int value) {
    const int next = std::clamp(value, 0, static_cast<int>(std::size(sizes)) - 1);
    if (size == next) return;
    size = next;
    if (shown) layout(area);
}

void FolderView::align_selection() {
    if (!catalog || requestedName.empty()) return;
    const auto& list = catalog->items;
    const auto it = std::lower_bound(list.begin(), list.end(), requestedName,
        [](const Item& item, const std::wstring& name) { return StrCmpLogicalW(item.name.c_str(), name.c_str()) < 0; });
    if (it != list.end() && StrCmpLogicalW(it->name.c_str(), requestedName.c_str()) == 0) {
        selection = static_cast<size_t>(it - list.begin());
        revealSelection = true;
    }
    requestedName.clear();
}

void FolderView::theme_changed() {
    if (scrollbar) (void)fw3::ui::style_vertical_scrollbar(ui, scrollbar);
}

void FolderView::layout(RECT viewport) {
    if (!shown) return;
    const size_t anchor = visible().first;
    const int oldColumns = columns, oldPitch = pitch;
    area = viewport;
    tiles = viewport;
    const int barWidth = ui.high_contrast() ? GetSystemMetricsForDpi(SM_CXVSCROLL, ui.dpi()) : ui.px(16);
    if (ui.high_contrast()) tiles.right = std::max(tiles.left, tiles.right - barWidth);
    edge = ui.px(sizes[size]);
    margin = ui.px(fw3::ui::space::sm);
    gap = ui.px(fw3::ui::space::sm);
    labelHeight = ui.px(fw3::ui::metrics::captionText + fw3::ui::space::sm);
    if (remoteProfile && !remoteItems.empty() && !remoteItems.front().detail.empty())
        labelHeight += ui.px(fw3::ui::metrics::captionText);
    const int available = std::max(0L, tiles.right - tiles.left - 2 * margin);
    edge = std::max(1, std::min(edge, available));
    pitch = edge + labelHeight + gap;
    columns = std::max(1, (available + gap) / (edge + gap));
    left = (tiles.right - tiles.left - columns * (edge + gap) + gap) / 2;
    const auto rows = (count() + columns - 1) / columns;
    size_t total = rows ? rows * pitch + 2 * margin - gap : 0;
    if (remoteProfile && !remoteItems.empty()) {
        // A new page can continue the last date. Keep earlier section offsets on append.
        if (oldColumns != columns || oldPitch != pitch || sectionDpi != ui.dpi()) sections.clear();
        sectionDpi = ui.dpi();
        size_t first = sections.empty() ? 0 : sections.back().end;
        int top = sections.empty() ? margin : sections.back().imagesTop +
            static_cast<int>((first - sections.back().first + columns - 1) / columns) * pitch;
        if (first && first < remoteItems.size() && remoteItems[first].date.empty()) {
            auto& last = sections.back();
            while (first < remoteItems.size() && remoteItems[first].date.empty()) ++first;
            last.end = first;
            top = last.imagesTop + static_cast<int>((first - last.first + columns - 1) / columns) * pitch;
        }
        while (first < remoteItems.size()) {
            auto end = first + 1;
            while (end < remoteItems.size() && remoteItems[end].date.empty()) ++end;
            const int heading = remoteItems[first].date.empty() ? 0 : ui.px(30);
            sections.push_back({first, end, top, top + heading});
            top += heading + static_cast<int>((end - first + columns - 1) / columns) * pitch;
            first = end;
        }
        total = top + margin - gap;
    }
    maxScroll = static_cast<int>(std::min<size_t>(INT_MAX, total)) - (tiles.bottom - tiles.top);
    maxScroll = std::max(0, maxScroll);
    if ((oldColumns != columns || oldPitch != pitch) && anchor < count())
        scroll += tile(anchor).top - tiles.top - margin;
    if (revealSelection && selection) {
        const auto rect = tile(*selection);
        if (rect.top < tiles.top) scroll += rect.top - tiles.top - margin;
        else if (rect.bottom > tiles.bottom) scroll += rect.bottom - tiles.bottom + margin;
        revealSelection = false;
    }
    scroll = std::clamp(scroll, 0, maxScroll);
    if (!scrollbar && maxScroll) {
        scrollbar = CreateWindowW(L"SCROLLBAR", L"썸네일 스크롤", WS_CHILD | SBS_VERT, 0, 0, 0, 0,
                                  owner, nullptr, nullptr, nullptr);
        theme_changed();
    }
    if (scrollbar) fw3::ui::place(scrollbar, {std::max(area.left,area.right-barWidth), area.top, area.right, area.bottom});
    update_scrollbar();
    queue_visible();
    InvalidateRect(owner, &area, FALSE);
}

void FolderView::update_scrollbar() {
    if (!scrollbar) return;
    const auto height = std::max(1L, tiles.bottom - tiles.top);
    const SCROLLINFO info{sizeof(SCROLLINFO), SIF_PAGE | SIF_POS | SIF_RANGE, 0, maxScroll + height - 1,
                          static_cast<UINT>(height), scroll};
    SetScrollInfo(scrollbar, SB_CTL, &info, ui.high_contrast());
    InvalidateRect(scrollbar, nullptr, FALSE);
    ShowWindow(scrollbar, shown && maxScroll ? SW_SHOWNA : SW_HIDE);
}

RECT FolderView::tile(size_t index) const {
    const auto* section = sections.empty() ? nullptr : &section_for(index);
    const size_t offset = section ? index - section->first : index;
    const int x = tiles.left + left + static_cast<int>(offset % columns) * (edge + gap);
    const int y = tiles.top + (section ? section->imagesTop : margin) + static_cast<int>(offset / columns) * pitch - scroll;
    return {x, y, x + edge, y + edge + labelHeight};
}

const FolderView::Section& FolderView::section_for(size_t index) const {
    return *std::prev(std::upper_bound(sections.begin(), sections.end(), index,
        [](size_t value, const Section& section) { return value < section.first; }));
}

std::pair<size_t, size_t> FolderView::visible() const {
    if (!count() || IsRectEmpty(&tiles)) return {};
    if (remoteProfile) {
        if (sections.empty()) return {};
        // Locate the first row whose bottom is strictly below the requested pixel.
        const auto at = [&](int y) {
            const auto next = std::upper_bound(sections.begin(), sections.end(), y,
                [](int offset, const Section& section) { return offset < section.top; });
            if (next == sections.begin()) return size_t{0};
            const auto& section = *std::prev(next);
            const auto rows = std::max(0, (y - section.imagesTop + gap) / pitch);
            return std::min(section.end, section.first + static_cast<size_t>(rows) * columns);
        };
        const auto bottom = scroll + tiles.bottom - tiles.top;
        const auto next = std::lower_bound(sections.begin(), sections.end(), bottom,
            [](const Section& section, int y) { return section.imagesTop < y; });
        if (next == sections.begin()) return {};
        const auto& last = *std::prev(next);
        const size_t rows = (bottom - last.imagesTop + pitch - 1) / pitch;
        return {at(scroll), std::min(last.end, last.first + rows * columns)};
    }
    const int height = tiles.bottom - tiles.top;
    const auto firstRow = std::max(0, (scroll - margin) / pitch);
    const auto lastRow = std::max(0, (scroll + height - margin - 1) / pitch + 1);
    return {static_cast<size_t>(firstRow) * columns, std::min(count(), static_cast<size_t>(lastRow) * columns)};
}

void FolderView::queue_visible() {
    const auto [first, last] = visible();
    const size_t limit = first < last ? std::min(count(), last + columns) : last;
    const auto pixelsPerTile = cacheLimit / 4 / std::max<size_t>(1, limit - first);
    const int budgetEdge = std::clamp(static_cast<int>(std::sqrt(static_cast<double>(pixelsPerTile))), 1, maxDecodeEdge);
    const int desired = std::clamp(edge - 2 * ui.px(fw3::ui::space::xs), 1, budgetEdge);
    const std::lock_guard guard(lock);
    if (wantedFirst == first && wantedLast == limit && wantedEdge == desired && queuedCatalog == catalog) return;
    if (remoteProfile && (wantedFirst != first || wantedLast > limit)) ++visibleGeneration;
    wantedFirst = first;
    wantedLast = limit;
    wantedEdge = desired;
    queuedCatalog = catalog;
    queue.clear();
    const auto stamp = generation.load(std::memory_order_relaxed);
    for (size_t i = first; i < limit; ++i) {
        const auto cached = cache.find(i);
        if (cached != cache.end() && (!cached->second.image || cached->second.edge >= desired)) continue;
        const auto matches = [&](const Work& work) {
            return work.generation == stamp && work.index == i && work.edge >= desired;
        };
        if (std::any_of(inFlight.begin(), inFlight.end(), [&](const auto& work) { return work && matches(*work); }) ||
            std::any_of(completed.begin(), completed.end(), [&](const auto& result) { return matches(result.work); }))
            continue;
        queue.push_back({stamp, i, desired, remoteProfile ? remoteItems[i].asset : std::wstring{}, remoteProfile});
    }
    ready.notify_all();
}

void FolderView::remember(Result result, size_t first, size_t last) {
    const auto found = cache.find(result.work.index);
    if (found != cache.end()) {
        if (found->second.edge >= result.work.edge || (found->second.image && !result.image)) return;
        if (found->second.image) cacheBytes -= found->second.image->bytes();
        cache.erase(found);
    }
    if (result.image) cacheBytes += result.image->bytes();
    cache.emplace(result.work.index, Thumbnail{std::move(result.image), result.work.edge, ++useClock});
    const size_t maxEntries = std::max(cacheEntries, last - first + columns);
    while (cacheBytes > cacheLimit || cache.size() > maxEntries) {
        const auto oldest = std::min_element(cache.begin(), cache.end(), [&](const auto& a, const auto& b) {
            const bool aVisible = a.first >= first && a.first < last;
            const bool bVisible = b.first >= first && b.first < last;
            if (aVisible != bVisible) return !aVisible;
            return a.second.lastUse < b.second.lastUse;
        });
        if (oldest->second.image) cacheBytes -= oldest->second.image->bytes();
        cache.erase(oldest);
    }
}

void FolderView::collect() {
    std::shared_ptr<const Catalog> fresh;
    std::vector<Result> results;
    {
        const std::lock_guard guard(lock);
        fresh = std::move(scanned);
        results.swap(completed);
    }
    ready.notify_all();
    if (fresh) {
        catalog = std::move(fresh);
        align_selection();
        if (shown) layout(area);
    }
    const auto [first, last] = visible();
    for (auto& result : results) {
        if (result.work.generation != generation) continue;
        const auto index = result.work.index;
        remember(std::move(result), first, last);
        if (!shown || index < first || index >= last) continue;
        const auto rect = tile(index);
        RECT clipped{};
        if (IntersectRect(&clipped, &rect, &tiles)) InvalidateRect(owner, &clipped, FALSE);
    }
}

void FolderView::paint(HDC dc, RECT dirty) {
    RECT clipped{};
    if (!IntersectRect(&clipped, &area, &dirty)) return;
    const auto& colors = ui.colors();
    fw3::ui::fill(dc, clipped, colors.canvas);
    const int state = SaveDC(dc);
    if (!state) return;
    IntersectClipRect(dc, tiles.left, tiles.top, tiles.right, tiles.bottom);
    if (!count()) {
        const auto* text = remoteProfile ? (remoteStatus ? remoteStatus : L"표시할 Immich 항목이 없습니다.") :
            !catalog ? L"폴더의 이미지 목록을 읽는 중…" : catalog->error ? catalog->error : L"폴더에 이미지가 없습니다.";
        ui.text(dc, tiles, text, fw3::ui::Type::body, catalog && catalog->error ? colors.error : colors.muted,
                DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    } else {
        if (!bitmapDc) bitmapDc = CreateCompatibleDC(dc);
        const auto [first, last] = visible();
        if (!sections.empty()) {
            const auto from = std::lower_bound(sections.begin(), sections.end(), scroll,
                [](const Section& section, int offset) { return section.imagesTop <= offset; });
            for (auto section = from; section != sections.end(); ++section) {
                const int top = tiles.top + section->top - scroll;
                if (top >= tiles.bottom) break;
                const RECT heading{tiles.left + left, top, tiles.right - left,
                    tiles.top + section->imagesTop - scroll - ui.px(4)};
                if (IntersectRect(&clipped, &heading, &dirty))
                    fw3::ui::paint_section_header(dc, heading, ui, remoteItems[section->first].date.c_str());
            }
        }
        for (size_t i = first; i < last; ++i) {
            const auto card = tile(i);
            if (!IntersectRect(&clipped, &card, &dirty) || !RectVisible(dc, &clipped)) continue;
            const auto found = cache.find(i);
            const Image* image = found != cache.end() ? found->second.image.get() : nullptr;
            if (found != cache.end()) found->second.lastUse = ++useClock;
            const LONG bottom = card.top + edge;
            const RemoteTile* remote = remoteProfile ? &remoteItems[i] : nullptr;
            const int detailHeight = remote && !remote->detail.empty() ? ui.px(fw3::ui::metrics::captionText) : 0;
            fw3::ui::paint_thumbnail_tile(dc, bitmapDc, {card.left, card.top, card.right, bottom},
                {card.left, bottom, card.right, card.bottom - detailHeight}, ui, image ? image->bitmap : nullptr,
                image ? SIZE{image->width, image->height} : SIZE{}, image && image->alpha,
                remote ? remote->name.c_str() : catalog->items[i].name.c_str(), i == selection);
            if (detailHeight) {
                ui.text(dc, {card.left, card.bottom - detailHeight, card.right, card.bottom},
                    remote->detail.c_str(), fw3::ui::Type::caption, colors.muted,
                    DT_CENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            }
            if (remote && remote->favorite) {
                const int pad = ui.px(4), icon = ui.px(fw3::ui::metrics::commandIcon);
                RECT badge{card.right - icon - 2 * pad, card.top + pad, card.right - pad, card.top + icon + 2 * pad};
                fw3::ui::fill(dc, badge, colors.surface);
                fw3::ui::draw_tool_icon(dc, ui, fw3::ui::ToolIcon::heart, {badge.left + pad / 2, badge.top + pad / 2}, colors.accent);
            }
        }
    }
    RestoreDC(dc, state);
}

void FolderView::scroll_to(int position) {
    position = std::clamp(position, 0, maxScroll);
    if (scroll == position) return;
    const int delta = scroll - position;
    scroll = position;
    if (scrollbar) {
        SetScrollPos(scrollbar, SB_CTL, scroll, ui.high_contrast());
        if (!ui.high_contrast()) InvalidateRect(scrollbar, nullptr, FALSE);
    }
    if (std::abs(delta) < tiles.bottom - tiles.top)
        ScrollWindowEx(owner, 0, delta, &tiles, &tiles, nullptr, nullptr, SW_INVALIDATE);
    else InvalidateRect(owner, &tiles, FALSE);
    queue_visible();
}

void FolderView::wheel(int delta) {
    wheelDelta += delta;
    const int steps = wheelDelta / WHEEL_DELTA;
    wheelDelta %= WHEEL_DELTA;
    if (steps) scroll_to(scroll - steps * pitch);
}

bool FolderView::scroll_message(HWND control, UINT command) {
    if (!shown || !scrollbar || control != scrollbar) return false;
    const int height = tiles.bottom - tiles.top;
    switch (command) {
    case SB_TOP: scroll_to(0); break;
    case SB_BOTTOM: scroll_to(maxScroll); break;
    case SB_LINEUP: scroll_to(scroll - std::min(pitch, height)); break;
    case SB_LINEDOWN: scroll_to(scroll + std::min(pitch, height)); break;
    case SB_PAGEUP: scroll_to(scroll - height); break;
    case SB_PAGEDOWN: scroll_to(scroll + height); break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: {
        SCROLLINFO info{sizeof(info), SIF_TRACKPOS};
        if (GetScrollInfo(scrollbar, SB_CTL, &info)) scroll_to(fw3::ui::scroll_track_position(scrollbar,SB_CTL,info));
        break;
    }
    }
    return true;
}

void FolderView::select(size_t index, bool reveal) {
    const auto invalidate = [&](size_t item) {
        const auto rect = tile(item);
        RECT clipped{};
        if (IntersectRect(&clipped, &rect, &tiles)) InvalidateRect(owner, &clipped, FALSE);
    };
    if (selection) invalidate(*selection);
    selection = index;
    if (reveal) {
        const auto rect = tile(index);
        if (rect.top < tiles.top) scroll_to(scroll + rect.top - tiles.top - margin);
        else if (rect.bottom > tiles.bottom) scroll_to(scroll + rect.bottom - tiles.bottom + margin);
    }
    invalidate(index);
}

bool FolderView::pointer(POINT point) {
    if (!PtInRect(&tiles, point)) return false;
    const int x = point.x - tiles.left - left, y = point.y - tiles.top + scroll - margin;
    if (x < 0 || y < 0 || x % (edge + gap) >= edge) return false;
    const int column = x / (edge + gap);
    if (column >= columns) return false;
    size_t index;
    if (!sections.empty()) {
        const auto next = std::upper_bound(sections.begin(), sections.end(), y + margin,
            [](int offset, const Section& section) { return offset < section.top; });
        if (next == sections.begin()) return false;
        const auto& section = *std::prev(next);
        const auto relative = y + margin - section.imagesTop;
        if (relative < 0 || relative % pitch >= edge + labelHeight) return false;
        index = section.first + static_cast<size_t>(relative / pitch) * columns + column;
        if (index >= section.end) return false;
    } else {
        if (y % pitch >= edge + labelHeight) return false;
        index = static_cast<size_t>(y / pitch) * columns + column;
        if (index >= count()) return false;
    }
    select(index, false);
    return true;
}

bool FolderView::key(WPARAM key) {
    if (!count()) return false;
    const auto current = selection.value_or(visible().first);
    size_t index = current;
    if (!sections.empty() && (key == VK_UP || key == VK_DOWN)) {
        const auto& section = section_for(current);
        const size_t column = (current - section.first) % columns;
        const size_t row = current - column;
        if (key == VK_UP) {
            if (row > section.first) index -= columns;
            else if (&section != sections.data()) {
                const auto& prior = *(&section - 1);
                const size_t lastRow = prior.first + ((prior.end - prior.first - 1) / columns) * columns;
                index = std::min(lastRow + column, prior.end - 1);
            }
        } else if (row + columns < section.end) index = std::min(index + columns, section.end - 1);
        else if (&section != &sections.back()) {
            const auto& next = *(&section + 1);
            index = std::min(next.first + column, next.end - 1);
        }
        select(index, true);
        return true;
    }
    switch (key) {
    case VK_LEFT: if (index) --index; break;
    case VK_RIGHT: ++index; break;
    case VK_UP: index -= std::min(index, static_cast<size_t>(columns)); break;
    case VK_DOWN: index += columns; break;
    case VK_PRIOR: index -= std::min(index, static_cast<size_t>(columns) * std::max(1L, (tiles.bottom - tiles.top) / pitch)); break;
    case VK_NEXT: index += static_cast<size_t>(columns) * std::max(1L, (tiles.bottom - tiles.top) / pitch); break;
    case VK_HOME: index = 0; break;
    case VK_END: index = count() - 1; break;
    default: return false;
    }
    select(std::min(index, count() - 1), true);
    return true;
}

fs::path FolderView::selected_path() const {
    const auto index = selected_index();
    if (remoteProfile || !index) return {};
    return directory / catalog->items[*index].name;
}

std::optional<size_t> FolderView::selected_index() const {
    if (!count()) return {};
    return selection.value_or(std::min(visible().first, count() - 1));
}

bool FolderView::near_end() const {
    return visible().second + 2 * static_cast<size_t>(columns) >= count();
}
}
