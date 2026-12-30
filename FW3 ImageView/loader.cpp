#include "loader.hpp"
#include <algorithm>
#include <chrono>

namespace imageview {
Loader::~Loader() {
    {
        const std::lock_guard guard(lock);
        stopping = true;
        ++latestSerial;
    }
    ready.notify_all();
    for (auto* worker : {&thread, &previewThread})
        if (worker->joinable()) CancelSynchronousIo(worker->native_handle());
    for (auto* worker : {&thread, &previewThread})
        if (worker->joinable()) worker->join();
}

void Loader::submit(Request request) {
    const std::lock_guard guard(lock);
    latestDocument = request.document;
    latestSerial = request.serial;
    pending = std::move(request);
    if (!thread.joinable()) thread = std::thread([this] { run(); });
    if (!previewThread.joinable() && is_local_preview()) {
        try { previewThread = std::thread([this] { run_local_previews(); }); }
        catch (const std::system_error&) {} // The primary worker can still handle the request.
    }
    ready.notify_all();
}

std::vector<Result> Loader::take() {
    const std::lock_guard guard(lock);
    std::vector<Result> done;
    done.swap(results);
    return done;
}

void Loader::cancel() {
    const std::lock_guard guard(lock);
    latestSerial = latestDocument = 0;
    ready.notify_all();
    pending.reset();
    results.clear();
    localCatalog.reset();
    cache = {};
}

void Loader::trim() {
    decltype(cache) retired{};
    const std::lock_guard guard(lock);
    if (!pending) retired.swap(cache);
}

void Loader::post(Result result) {
    const std::lock_guard guard(lock);
    if (stopping) return;
    if (latestSerial != result.serial &&
        (!result.navigation || !result.image || latestDocument != result.document)) return;
    if (result.navigation && !results.empty() && results.back().navigation &&
        result.document == results.back().document) {
        if (result.serial > results.back().serial) results.back() = std::move(result);
        return;
    }
    const bool notify = results.empty();
    results.push_back(std::move(result));
    if (notify) PostMessageW(window, loadedMessage, 0, 0);
}

namespace {
struct ComApartment {
    HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComApartment() { if (SUCCEEDED(status)) CoUninitialize(); }
};
struct FindHandle {
    HANDLE value;
    ~FindHandle() { if (value != INVALID_HANDLE_VALUE) FindClose(value); }
};

bool same_size(SIZE a, SIZE b) { return a.cx == b.cx && a.cy == b.cy; }
constexpr size_t cacheLimit = 24 * 1024 * 1024;
std::wstring neighbor_name(const std::vector<Item>& items, size_t page) {
    if (page + 1 < items.size()) return items[page + 1].name;
    if (page && page < items.size()) return items[page - 1].name;
    return {};
}
}

bool Loader::is_local_preview() const {
    return pending && pending->preview && localCatalog && pending->document == localCatalog->document;
}

std::shared_ptr<Image> Loader::load(Decoder& decoder, Archive* archive, const fs::path& folder,
                                    const Item& item, const Request& request) {
    // Refresh file identity outside the queue lock. Archive pages share the open archive job.
    const auto path = archive ? fs::path{} : folder / item.name;
    WIN32_FILE_ATTRIBUTE_DATA attrs{};
    const bool cacheable = archive || GetFileAttributesExW(long_path(path).c_str(), GetFileExInfoStandard, &attrs);
    const uint64_t length = (uint64_t(attrs.nFileSizeHigh) << 32) | attrs.nFileSizeLow;
    const auto matches = [&](const CacheEntry& slot) {
        return slot.image && slot.document == request.document && slot.page == request.page &&
               same_size(slot.bounds, request.bounds) && slot.length == length &&
               CompareFileTime(&slot.written, &attrs.ftLastWriteTime) == 0;
    };
    if (cacheable) {
        const std::lock_guard guard(lock);
        auto hit = std::find_if(cache.begin(), cache.end(), matches);
        if (hit != cache.end() && (request.preview || !hit->image->preview)) {
            std::rotate(cache.begin(), hit, hit + 1);
            return cache.front().image;
        }
    }

    // Use one decode for archive entries so settling doesn't extract the same entry again.
    const DecodeOptions options{request.preview && !archive, &latestSerial, request.serial};
    if (options.superseded()) return {};
    std::shared_ptr<Image> image;
    if (archive) {
        auto content = archive->read(item.index);
        image = decoder.read({}, &content, request.bounds, options);
    } else image = decoder.read(path, nullptr, request.bounds, options);
    if (!image || !cacheable || image->bytes() > cacheLimit || options.superseded()) return image;

    // Most recently used first. Release displaced bitmaps after unlocking.
    decltype(cache) retired{};
    const std::lock_guard guard(lock);
    if (stopping || latestDocument != request.document || options.superseded()) return image;
    retired.swap(cache);
    cache.front() = {request.document, request.page, request.bounds, image, attrs.ftLastWriteTime, length};
    size_t used = image->bytes(), next = 1;
    for (auto& entry : retired) {
        if (!entry.image || next == cache.size()) break;
        if (entry.page == request.page || used + entry.image->bytes() > cacheLimit) continue;
        used += entry.image->bytes();
        cache[next++] = std::move(entry);
    }
    return image;
}

void Loader::read_page(Decoder& decoder, Archive* archive, const fs::path& folder,
                       const std::vector<Item>& items, const Request& request) {
    if (request.page >= items.size() || latestDocument != request.document || stopping) return;
    Result result{.serial = request.serial, .page = request.page, .count = items.size(),
                  .name = items[request.page].name, .image = {}, .document = request.document,
                  .navigation = request.direction != 0, .entryIndex = items[request.page].index,
                  .neighbor = archive ? std::wstring{} : neighbor_name(items, request.page)};
    try { result.image = load(decoder, archive, folder, items[request.page], request); }
    catch (const Error& error) { result.error = error.message; }
    catch (...) { result.error = L"이미지를 읽을 수 없습니다."; }
    if (result.image || result.error) post(std::move(result));
}

void Loader::run_local_previews() {
    const ComApartment com;
    Decoder decoder;
    while (true) {
        Request request{};
        std::shared_ptr<const LocalCatalog> catalog;
        {
            std::unique_lock guard(lock);
            ready.wait(guard, [&] { return stopping || is_local_preview(); });
            if (stopping) return;
            request = std::move(*pending);
            pending.reset();
            catalog = localCatalog;
        }
        read_page(decoder, nullptr, catalog->folder, catalog->items, request);
    }
}

void Loader::run() {
    const ComApartment com;
    Decoder decoder;
    std::shared_ptr<Archive> archive;
    std::shared_ptr<ArchiveJob> job;
    std::vector<Item> items;
    fs::path folder;
    bool allowPrefetch = false;
    uint64_t document = 0;
    std::shared_ptr<const LocalCatalog> local;
    std::shared_ptr<const immich::Profile> connected;
    std::unique_ptr<immich::Client> remote;

    while (!stopping) {
        Request request{};
        {
            std::unique_lock guard(lock);
            ready.wait(guard, [&] { return pending || stopping; });
            if (stopping) break;
            request = std::move(*pending);
            pending.reset();
        }
        const auto current = [&] { return !stopping && latestDocument == request.document; };
        if (request.remote) {
            Result result{.serial = request.serial, .page = request.page, .count = request.remoteCount,
                          .name = request.asset.name, .document = request.document, .original = !request.preview};
            const auto canceled = [&] { return !current() || latestSerial != request.serial; };
            const DecodeOptions options{.latestSerial = &latestSerial, .serial = request.serial};
            try {
                if (connected != request.remote) {
                    remote = std::make_unique<immich::Client>(*request.remote);
                    connected = request.remote;
                }
                if (request.preview) {
                    result.image = remote->preview(decoder, request.asset.id, request.bounds, options, canceled);
                } else {
                    auto original = std::make_shared<immich::Original>();
                    result.image = original->load(*remote, request.asset, decoder, request.bounds, options, canceled);
                    result.originalFile = std::move(original);
                }
            } catch (const Error& error) { result.error = error.message; }
            catch (...) { result.error = L"Immich 이미지를 읽을 수 없습니다."; }
            if (!canceled()) post(std::move(result));
            continue;
        }
        if (remote) {
            remote.reset();
            connected.reset();
        }
        const bool opening = !request.path.empty();
        if (opening) {
            document = request.document;
            archive.reset();
            job = std::move(request.job);
            items.clear();
            {
                const std::lock_guard guard(lock);
                cache = {};
                localCatalog.reset();
            }
            local.reset();
            allowPrefetch = true;
            try {
                if (request.selection.gallery) {
                    archive = request.selection.gallery;
                    request.page = select_page(archive->galleryItems,request.selection);
                    allowPrefetch = false;
                } else if (is_archive(request.path)) {
                    archive = std::make_shared<Archive>();
                    if (!job) throw Error{L"압축 읽기를 시작할 수 없습니다."};
                    items = archive->open(*job, request.path);
                    if (items.empty()) throw Error{L"압축 파일에 지원되는 이미지가 없습니다."};
                    request.page = select_page(items, request.selection);
                    const auto ext = request.path.extension().wstring();
                    allowPrefetch = _wcsicmp(ext.c_str(), L".zip") == 0 || _wcsicmp(ext.c_str(), L".cbz") == 0;
                } else {
                    folder = request.path.parent_path();
                    items.push_back({request.path.filename().wstring()});
                }
            } catch (const Error& error) {
                archive.reset();
                if (current()) post(Result{.serial = request.serial, .name = request.path.filename().wstring(),
                    .image = {}, .error = error.message});
                continue;
            } catch (...) {
                archive.reset();
                if (current()) post(Result{.serial = request.serial, .name = {}, .image = {},
                    .error = L"이미지 목록을 읽을 수 없습니다."});
                continue;
            }
        }
        if (!current() || document != request.document) continue;
        if (archive && !archive->galleryItems.empty()) {
            read_page(decoder,archive.get(),{},archive->galleryItems,request);
            continue;
        }
        read_page(decoder, archive.get(), folder, local ? local->items : items, request);

        // Publish the selected file before enumerating the folder.
        if (opening && !archive) {
            try {
                WIN32_FIND_DATAW entry{};
                const FindHandle find{FindFirstFileExW(long_path(folder / L"*").c_str(), FindExInfoBasic,
                    &entry, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH)};
                std::vector<Item> adjacent;
                bool selected = false;
                const auto& name = items[0].name;
                size_t nameBytes = 0;
                if (find.value != INVALID_HANDLE_VALUE) do {
                    if (!current()) break;
                    if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !is_image(entry.cFileName)) continue;
                    const bool initial = name == entry.cFileName;
                    selected |= initial;
                    adjacent.push_back({entry.cFileName, initial ? 1u : 0u});
                    nameBytes += wcslen(entry.cFileName) * sizeof(wchar_t) + sizeof(Item);
                    if (nameBytes > 64ull * 1024 * 1024) {
                        adjacent.clear();
                        break;
                    }
                } while (FindNextFileW(find.value, &entry));
                if (!current()) continue;
                if (!adjacent.empty()) {
                    if (!selected) adjacent.push_back({name, 1});
                    sort_items(adjacent);
                    const auto it = std::find_if(adjacent.begin(), adjacent.end(),
                                                 [](const Item& item) { return item.index == 1; });
                    const size_t selectedPage = static_cast<size_t>(it - adjacent.begin());
                    local = std::make_shared<LocalCatalog>(LocalCatalog{document, folder, std::move(adjacent)});
                    request.page = selectedPage;
                    const std::lock_guard guard(lock);
                    for (auto& slot : cache) if (slot.image) slot.page = request.page;
                    localCatalog = local;
                }
            } catch (...) {
                // A directory listing failure still leaves the opened image usable.
            }
            if (current()) post(Result{.serial = request.serial, .page = request.page,
                                       .count = local ? local->items.size() : items.size(),
                                       .name = {}, .image = {}, .catalog = true,
                                       .neighbor = neighbor_name(local ? local->items : items, request.page)});
        }

        const auto& activeItems = local ? local->items : items;
        if (request.preview || !allowPrefetch || activeItems.size() < 2 || !current()) continue;
        {
            std::unique_lock guard(lock);
            if (ready.wait_for(guard, std::chrono::milliseconds(60),
                               [&] { return latestSerial != request.serial || stopping; }))
                continue;
            if (!cache[0].image || cache[0].page != request.page ||
                cache[0].image->bytes() > cacheLimit / 2) continue;
        }
        const bool forward = request.direction >= 0;
        request.page = forward && request.page + 1 < activeItems.size() ? request.page + 1 :
                       request.page ? request.page - 1 : 1;
        try { load(decoder, archive.get(), folder, activeItems[request.page], request); }
        catch (...) {}
    }
}
}
