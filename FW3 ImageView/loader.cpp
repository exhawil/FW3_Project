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
    pending.reset();
    results.clear();
    localCatalog.reset();
    cache = {};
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
    const auto same_page = [&](const CacheEntry& slot) {
        return slot.image && slot.document == request.document && slot.page == request.page &&
               same_size(slot.bounds, request.bounds);
    };
    {
        const std::lock_guard guard(lock);
        const auto matches = [&](const CacheEntry& slot) {
            return same_page(slot) && (request.preview || !slot.image->preview);
        };
        if (matches(cache[1])) std::swap(cache[0], cache[1]);
        if (matches(cache[0])) return cache[0].image;
    }

    // Use one decode for archive entries so settling doesn't extract the same entry again.
    const DecodeOptions options{request.preview && !archive, &latestSerial, request.serial};
    if (options.superseded()) return {};
    std::shared_ptr<Image> image;
    if (archive) {
        auto content = archive->read(item.index);
        image = decoder.read({}, &content, request.bounds, options);
    } else image = decoder.read(folder / item.name, nullptr, request.bounds, options);
    if (!image) return {};

    const std::lock_guard guard(lock);
    if (stopping || latestDocument != request.document) return image;
    if (same_page(cache[1])) std::swap(cache[0], cache[1]);
    if (same_page(cache[0])) {
        if (image->preview && !cache[0].image->preview) return cache[0].image;
        cache[0].image = image;
        if (cache[1].image && cache[1].image->bytes() + image->bytes() > cacheLimit) cache[1] = {};
        return image;
    }
    // Keep the last completed current page when an older decode finishes behind it.
    if (options.superseded() && cache[0].image) {
        if (cache[0].image->bytes() + image->bytes() <= cacheLimit)
            cache[1] = {request.document, request.page, request.bounds, image};
    } else {
        cache[1] = cache[0].image && cache[0].image->bytes() + image->bytes() <= cacheLimit ?
            std::move(cache[0]) : CacheEntry{};
        cache[0] = {request.document, request.page, request.bounds, image};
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
    std::unique_ptr<Archive> archive;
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
                    auto content = remote->preview(request.asset.id, false, canceled);
                    result.image = decoder.read({}, &content, request.bounds, options);
                } else {
                    auto original = std::make_shared<immich::Original>(*remote, request.asset, canceled);
                    result.image = decoder.read(original->path(), nullptr, request.bounds, options);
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
                if (is_archive(request.path)) {
                    archive = std::make_unique<Archive>();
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
            if (!cache[0].image || cache[0].image->bytes() > 12 * 1024 * 1024) continue;
        }
        const bool forward = request.direction >= 0;
        request.page = forward && request.page + 1 < activeItems.size() ? request.page + 1 :
                       request.page ? request.page - 1 : 1;
        try { load(decoder, archive.get(), folder, activeItems[request.page], request); }
        catch (...) {}
    }
}
}
