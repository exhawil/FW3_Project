#include "block_history.hpp"
#include "accelerator.hpp"
#include "activity.hpp"
#include "gui_messages.hpp"
#include "protection.hpp"
#include "download_scan.hpp"
#include "host_name.hpp"
#include "proxy_journal.hpp"

#include <windows.h>
#include <sddl.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <memory>

namespace fw3::guard {
namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
constexpr unsigned capacity = 128;
constexpr unsigned maxExceptions = 32;
constexpr std::size_t maxExceptionBytes = 2048;
constexpr std::uint32_t signature = 0x32484247;
constexpr unsigned requestCapacity = 320;
constexpr wchar_t requestMappingSuffix[] = L".requests.v6";

struct Record {
    std::uint64_t time;
    unsigned hits;
    BlockReason reason;
    std::array<char, 254> host;
    std::array<char, 96> source;
    std::array<wchar_t, 513> executable;
};
struct SharedHistory {
    std::uint32_t signature;
    unsigned next, count;
    std::array<Record, capacity> records;
};
struct RequestRecord {
    std::uint64_t id, time;
    std::array<char, 254> host;
    std::array<char, 1025> target;
    std::array<char, 96> source;
    std::array<char, 1025> rule;
    BlockReason reason;
    bool secure;
    std::array<wchar_t, 128> app;
    std::uint64_t elapsedMs, upstreamMs, bytes;
};
struct SharedRequestLog {
    alignas(8) volatile LONG64 captureUntil;
    TrafficStats stats;
    unsigned mode;
    ActivityTable activity;
    RequestLogCursor position;
    std::array<RequestRecord, requestCapacity> rows;
};
struct Session {
    Handle map{nullptr, CloseHandle}, mutex{nullptr, CloseHandle};
    SharedHistory* data = nullptr;
    Handle requestMap{nullptr, CloseHandle}, requestMutex{nullptr, CloseHandle};
    SharedRequestLog* requests = nullptr;
} session;
thread_local BlockHistoryClient* currentClient = nullptr;
thread_local RequestMeter* meter = nullptr;
thread_local RequestRecord pendingRow{};
thread_local bool deferLog = false;

std::wstring object_prefix() {
    HANDLE tokenHandle{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tokenHandle)) return {};
    const Handle token(tokenHandle, CloseHandle);
    DWORD bytes{};
    GetTokenInformation(token.get(), TokenUser, nullptr, 0, &bytes);
    if (!bytes) return {};
    std::vector<std::byte> buffer(bytes);
    if (!GetTokenInformation(token.get(), TokenUser, buffer.data(), bytes, &bytes)) return {};
    LPWSTR text = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(buffer.data())->User.Sid, &text)) return {};
    const std::unique_ptr<void, decltype(&LocalFree)> release(text, LocalFree);
    return std::wstring(L"Local\\FW3.Guard.Recent.") + text;
}

class Lock {
public:
    explicit Lock(HANDLE mutex, DWORD wait) : mutex_(mutex) {
        const auto result = WaitForSingleObject(mutex, wait);
        held_ = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    ~Lock() { if (held_) ReleaseMutex(mutex_); }
    explicit operator bool() const { return held_; }
private:
    HANDLE mutex_;
    bool held_;
};

template<class Char, std::size_t N> std::basic_string_view<Char> stored(const std::array<Char, N>& value) {
    return {value.data(), static_cast<std::size_t>(std::ranges::find(value, Char{}) - value.begin())};
}

template<std::size_t N> void store(std::array<char, N>& field, std::string_view value) {
    const auto bytes = std::min(N - 1, value.size());
    std::copy_n(value.begin(), bytes, field.begin());
    field[bytes] = '\0';
}

std::filesystem::path exceptions_path() {
    const auto folder = guard_data_path();
    return folder.empty() ? std::filesystem::path{} : folder / L"site-exceptions.txt";
}

bool valid_site_exception(std::string_view value) {
    if (value.starts_with(domainExceptionPrefix)) {
        value.remove_prefix(domainExceptionPrefix.size());
        if (value.find('.') == value.npos || value.ends_with(".local")) return false;
    }
    return valid_hostname(value);
}
} // namespace

BlockHistorySession::BlockHistorySession() noexcept {
    try {
        const auto prefix = object_prefix();
        if (prefix.empty()) return;
        Handle mutex(CreateMutexW(nullptr, FALSE, (prefix + L".v2.lock").c_str()), CloseHandle);
        Handle mapping(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(SharedHistory),
                                           (prefix + L".v2").c_str()), CloseHandle);
        if (!mutex || !mapping) return;
        const Lock lock(mutex.get(), 200);
        if (!lock) return;
        auto* data = static_cast<SharedHistory*>(MapViewOfFile(mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof(SharedHistory)));
        if (!data) return;
        *data = {};
        data->signature = signature;
        session.data = data;
        session.mutex = std::move(mutex);
        session.map = std::move(mapping);
        open_ = true;
        Handle requestMap(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(SharedRequestLog),
                                            (prefix + requestMappingSuffix).c_str()), CloseHandle);
        const bool existing=GetLastError()==ERROR_ALREADY_EXISTS;
        Handle requestMutex(CreateMutexW(nullptr, FALSE, (prefix + requestMappingSuffix + L".lock").c_str()), CloseHandle);
        if (!requestMap || !requestMutex) return;
        const Lock requestLock(requestMutex.get(), 200);
        if (!requestLock) return;
        auto* requests = static_cast<SharedRequestLog*>(MapViewOfFile(requestMap.get(), FILE_MAP_WRITE, 0, 0,
                                                                     sizeof(SharedRequestLog)));
        if (!requests) return;
        FILETIME now{};
        GetSystemTimePreciseAsFileTime(&now);
        requests->stats = {};
        requests->mode=0;
        if (existing) std::memset(&requests->activity,0,sizeof(requests->activity));
        requests->position = {(static_cast<std::uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime, 0};
        InterlockedExchange64(&requests->captureUntil, 0);
        session.requests = requests;
        session.requestMap = std::move(requestMap);
        session.requestMutex = std::move(requestMutex);
    } catch (...) {}
}

BlockHistorySession::~BlockHistorySession() {
    if (!open_) return;
    if (session.requests) UnmapViewOfFile(session.requests);
    session.requests = nullptr;
    session.requestMap.reset();
    session.requestMutex.reset();
    UnmapViewOfFile(session.data);
    session.data = nullptr;
    session.map.reset();
    session.mutex.reset();
}

void update_network_stats(const TrafficStats& value) {
    auto* data=session.requests;
    if (!data) return;
    const Lock lock(session.requestMutex.get(),1);
    if (!lock) return;
    auto& s=data->stats;
    s.dnsSwitches=value.dnsSwitches;
    s.dnsBackup=value.dnsBackup;
    s.dnsQueries=value.dnsQueries;
    s.dnsHits=value.dnsHits;
    s.joined=value.joined;
    s.refreshed=value.refreshed;
    s.prefetched=value.prefetched;
    s.tlsPrepared=value.tlsPrepared;
    s.tlsReused=value.tlsReused;
}
TrafficStats traffic_stats() {
    const auto prefix = object_prefix();
    if (prefix.empty()) return {};
    const Handle mapping(OpenFileMappingW(FILE_MAP_READ,FALSE,(prefix+requestMappingSuffix).c_str()),CloseHandle);
    const Handle mutex(OpenMutexW(SYNCHRONIZE|MUTEX_MODIFY_STATE,FALSE,
                       (prefix+requestMappingSuffix+L".lock").c_str()),CloseHandle);
    if (!mapping || !mutex) return {};
    auto* view = static_cast<SharedRequestLog*>(MapViewOfFile(mapping.get(),FILE_MAP_READ,0,0,sizeof(SharedRequestLog)));
    if (!view) return {};
    const Lock lock(mutex.get(),20);
    auto result = lock ? view->stats : TrafficStats{};
    UnmapViewOfFile(view);
    return result;
}

RequestMeter::RequestMeter() : start(GetTickCount64()) {
    meter = this;
    deferLog = false;
}
RequestMeter::~RequestMeter() {
    meter = nullptr;
    auto* data = session.requests;
    if (!data) return;
    const Lock lock(session.requestMutex.get(),2);
    if (!lock) return;
    auto& stats = data->stats;
    ++stats.requests;
    stats.scanned=download::scanned;
    stats.infected=download::detected;
    stats.scanErrors=download::unavailable;
    stats.scanSkipped=download::skipped;
    stats.merged=assetJoined;
    stats.http2=h2Responses;
    stats.overlap=h2Multiplexed;
    stats.clientReuse=reusedClients;
    stats.early=earlyBodies;
    stats.plans=planHits;
    stats.decisions=decisionHits;
    stats.skipped=skippedWarmups;
    stats.hits += hit;
    stats.stored += stored;
    stats.saved += saved;
    stats.removed += removed;
    stats.bytes += bytes;
    if (deferLog) {
        pendingRow.elapsedMs = GetTickCount64()-start;
        pendingRow.upstreamMs = wait;
        pendingRow.bytes = bytes;
        pendingRow.id = ++data->position.sequence;
        data->rows[(pendingRow.id-1)%requestCapacity] = pendingRow;
    }
}

namespace {
std::atomic_uint activityMode{};
bool background_app(std::wstring_view app) {
    thread_local DWORD lastPid{};
    thread_local wchar_t image[513]{};
    DWORD pid{};
    GetWindowThreadProcessId(GetForegroundWindow(),&pid);
    if (!pid) return false;
    if (pid!=lastPid) {
        image[0]=0;
        Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid),CloseHandle);
        DWORD n=513;
        if (!process || !QueryFullProcessImageNameW(process.get(),0,image,&n)) image[0]=0;
        lastPid=pid;
    }
    return image[0] && CompareStringOrdinal(image,-1,app.data(),int(app.size()),TRUE)!=CSTR_EQUAL;
}
}
void notify_activity() {
    Handle event(OpenEventW(EVENT_MODIFY_STATE,FALSE,activityEvent),CloseHandle);
    if (!event || !SetEvent(event.get())) notify_filter_cache();
}
void configure_activity(unsigned mode) {
    if (!session.requests) return;
    const Lock lock(session.requestMutex.get(),100);
    if (!lock) return;
    if (!mode && session.requests->mode) {
        // Forget session data but never reassign an ID a CLI caller may still hold.
        auto& entries=session.requests->activity.entries;
        SecureZeroMemory(entries.data(),sizeof(entries));
    }
    session.requests->mode=mode;
    activityMode=mode;
}
std::optional<ActivitySnapshot> read_activity(bool notices) {
    const auto prefix=object_prefix();
    if (prefix.empty()) return {};
    const auto name=prefix+requestMappingSuffix;
    Handle mapping(OpenFileMappingW(FILE_MAP_READ,FALSE,name.c_str()),CloseHandle);
    Handle mutex(OpenMutexW(SYNCHRONIZE|MUTEX_MODIFY_STATE,FALSE,(name+L".lock").c_str()),CloseHandle);
    if (!mapping || !mutex) return {};
    std::unique_ptr<SharedRequestLog,decltype(&UnmapViewOfFile)> view(
        static_cast<SharedRequestLog*>(MapViewOfFile(mapping.get(),FILE_MAP_READ,0,0,sizeof(SharedRequestLog))),UnmapViewOfFile);
    if (!view) return {};
    const Lock lock(mutex.get(),notices?0:80);
    if (!lock) return {};
    ActivitySnapshot snapshot{view->mode,view->position.generation,view->activity.sequence};
    if (!notices || view->mode==2) for (auto& row:view->activity.entries) {
        if (!row.requests || (notices && !row.newApp) || row.app.back() || row.host.back()) continue;
        snapshot.rows.push_back(row);
    }
    return snapshot;
}

void record_request(std::string_view host, std::string_view target, bool secure, const RequestDecision& decision) noexcept {
    const auto data = session.requests;
    if (!data) return;
    const bool capture = static_cast<LONG64>(GetTickCount64()) < InterlockedCompareExchange64(&data->captureUntil, 0, 0);
    const bool analyze=activityMode.load(std::memory_order_relaxed) && host.size()<254 &&
        host.find('.')!=host.npos && valid_hostname(host) && !host.ends_with(".local") &&
        host.find_first_not_of("0123456789.")!=host.npos;
    if (!capture && !decision.block && !analyze) return;
    const auto app = capture || analyze ? current_request_app() : std::wstring_view{};
    const bool observe=analyze && !app.empty() && app.size()<513;
    const bool background=observe && background_app(app);
    const Lock lock(session.requestMutex.get(), 0);
    if (!lock) return;
    if (decision.block.reason==BlockReason::inspectionFailure) ++data->stats.failures;
    else if (decision.block && decision.block.reason!=BlockReason::siteDenied) ++data->stats.blocked;
    if (observe && data->mode) {
        const auto reason=decision.block.reason;
        auto& pair=data->activity.lookup(app,host);
        const bool announce=data->mode==2 && !pair.requests && pair.newApp;
        pair.observe(GetTickCount64(),background,
            reason==BlockReason::inspectionFailure || reason==BlockReason::siteDenied,
            bool(decision.block) && reason!=BlockReason::inspectionFailure && reason!=BlockReason::siteDenied,
            reason==BlockReason::threatHost || reason==BlockReason::threatUrl);
        if (announce) if (auto window=FindWindowW(dashboardWindowClass,nullptr)) PostMessageW(window,newApplication,0,0);
    }
    if (!capture) return;
    deferLog = meter != nullptr;
    auto& row = deferLog ? pendingRow : data->rows[data->position.sequence++ % requestCapacity];
    row.elapsedMs = row.upstreamMs = row.bytes = 0;
    const auto file = app.substr(app.find_last_of(L"\\/")+1);
    const auto length = std::min(file.size(),row.app.size()-1);
    std::copy_n(file.begin(),length,row.app.begin());
    row.app[length]=0;
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    row.time = (static_cast<std::uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    row.id = data->position.sequence;
    row.reason = decision.block.reason;
    row.secure = secure;
    store(row.host, host);
    const auto path = target.substr(0, target.find_first_of("?#"));
    store(row.target, path.size() < row.target.size() ? path : std::string_view{});
    store(row.source, decision.block ? decision.block.source : decision.source);
    store(row.rule, decision.block ? decision.block.rule : decision.rule);
}

std::optional<std::vector<RequestLogEntry>> read_request_log(bool capture, RequestLogCursor* cursor) {
    const auto prefix = object_prefix();
    if (prefix.empty()) return std::nullopt;
    const Handle mapping(OpenFileMappingW(FILE_MAP_WRITE, FALSE, (prefix + requestMappingSuffix).c_str()), CloseHandle);
    if (!mapping) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND || (cursor && *cursor == RequestLogCursor{})) return std::nullopt;
        if (cursor) *cursor = {};
        return std::vector<RequestLogEntry>{};
    }
    const Handle mutex(OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE,
                                 (prefix + requestMappingSuffix + L".lock").c_str()), CloseHandle);
    if (!mutex) return std::nullopt;
    const std::unique_ptr<SharedRequestLog, decltype(&UnmapViewOfFile)> data(
        static_cast<SharedRequestLog*>(MapViewOfFile(mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof(SharedRequestLog))),
        UnmapViewOfFile);
    if (!data) return std::nullopt;
    std::unique_ptr<RequestRecord[]> copy;
    std::size_t count = 0;
    RequestLogCursor position{};
    {
        const Lock lock(mutex.get(), 4);
        if (!lock) return std::nullopt;
        if (capture) InterlockedExchange64(&data->captureUntil, static_cast<LONG64>(GetTickCount64() + 2500));
        position = data->position;
        if (cursor && *cursor == position) return std::nullopt;
        count = static_cast<std::size_t>(std::min<std::uint64_t>(position.sequence, requestCapacity));
        if (count) {
            copy = std::make_unique_for_overwrite<RequestRecord[]>(count);
            for (std::size_t offset = 0; offset < count; ++offset) {
                copy[offset] = data->rows[(position.sequence - offset - 1) % requestCapacity];
            }
        }
    }
    std::vector<RequestLogEntry> out;
    out.reserve(count);
    for (std::size_t offset = 0; offset < count; ++offset) {
        const auto& row = copy[offset];
        out.push_back({row.id, row.time, std::string(stored(row.host)), std::string(stored(row.target)),
                       std::string(stored(row.source)), std::string(stored(row.rule)), row.reason, row.secure, std::wstring(stored(row.app)), row.elapsedMs, row.upstreamMs, row.bytes});
    }
    if (cursor) *cursor = position;
    return out;
}

BlockHistoryClient::BlockHistoryClient(std::uintptr_t context, ExecutableLookup lookup) noexcept
    : previous_(currentClient), context_(context), lookup_(lookup) {
    currentClient = this;
}

BlockHistoryClient::~BlockHistoryClient() {
    currentClient = previous_;
}

std::wstring_view BlockHistoryClient::executable() noexcept {
    if (!resolved_) {
        resolved_ = true;
        try { if (lookup_) executable_ = lookup_(context_); } catch (...) {}
    }
    return executable_;
}

void record_block(std::string_view host, BlockDecision decision) noexcept {
    auto* data = session.data;
    if (!data || !decision || !valid_hostname(host)) return;
    auto executable = currentClient ? currentClient->executable() : std::wstring_view{};
    if (executable.size() >= data->records[0].executable.size()) executable = {};
    const bool denial = decision.reason == BlockReason::siteDenied;
    const Lock lock(session.mutex.get(), denial ? 5 : 0);
    if (!lock) return;
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    const auto time = (static_cast<std::uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    // A burst may be interleaved with unrelated requests. Group by host, app and
    // provider, retaining the activation reason when older in-flight requests finish.
    const auto previous = (data->next + capacity - 1) % capacity;
    const auto limit = denial ? data->count : std::min(data->count, 1u);
    const auto span = (denial ? 30ULL : 5ULL) * 10000000;
    for (unsigned offset = 0; offset < limit; ++offset) {
        const auto index = (previous + capacity - offset) % capacity;
        auto& recent = data->records[index];
        if (recent.time > time || time - recent.time >= span) break;
        if (recent.reason != decision.reason || stored(recent.host) != host ||
            stored(recent.executable) != executable) continue;
        const auto prior = stored(recent.source);
        if (prior != decision.source) {
            if (!denial || !prior.starts_with(cloudflare403) || !decision.source.starts_with(cloudflare403)) continue;
            if (!activated_compatibility(prior) || decision.source == disabledSource || decision.source == policySource)
                store(recent.source, decision.source);
        }
        if (recent.hits < 99999) ++recent.hits;
        recent.time = time;
        if (offset) {
            const auto merged = recent;
            for (auto i = index; i != previous; i = (i + 1) % capacity)
                data->records[i] = data->records[(i + 1) % capacity];
            data->records[previous] = merged;
        }
        return;
    }
    auto& entry = data->records[data->next];
    entry.time = time;
    entry.hits = 1;
    entry.reason = decision.reason;
    store(entry.host, host);
    store(entry.source, decision.source);
    entry.executable[0] = L'\0';
    if (!executable.empty() && executable.size() < entry.executable.size()) {
        std::ranges::copy(executable, entry.executable.begin());
        entry.executable[executable.size()] = L'\0';
    }
    data->next = (data->next + 1) % capacity;
    if (data->count < capacity) ++data->count;
}

namespace {
std::optional<std::vector<BlockEntry>> read_recent_blocks(DWORD wait) {
    const auto prefix = object_prefix();
    if (prefix.empty()) return {};
    const Handle mutex(OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, (prefix + L".v2.lock").c_str()), CloseHandle);
    const Handle mapping(OpenFileMappingW(FILE_MAP_READ, FALSE, (prefix + L".v2").c_str()), CloseHandle);
    if (!mutex || !mapping) return {};
    const std::unique_ptr<const SharedHistory, decltype(&UnmapViewOfFile)> data(
        static_cast<const SharedHistory*>(MapViewOfFile(mapping.get(), FILE_MAP_READ, 0, 0, sizeof(SharedHistory))), UnmapViewOfFile);
    if (!data) return {};
    SharedHistory copy{};
    {
        const Lock lock(mutex.get(), wait);
        if (!lock) return std::nullopt;
        if (data->signature != signature || data->count > capacity || data->next >= capacity) return {};
        copy = *data;
    }
    std::vector<BlockEntry> entries;
    entries.reserve(copy.count);
    for (unsigned i = 0; i < copy.count; ++i) {
        const auto& row = copy.records[(copy.next + capacity - 1 - i) % capacity];
        const auto host = stored(row.host);
        if (!valid_hostname(host) || row.reason < BlockReason::builtIn || row.reason > BlockReason::siteDenied) continue;
        entries.push_back({row.time, row.hits, row.reason, std::string(host), std::string(stored(row.source)),
                           std::wstring(stored(row.executable))});
    }
    return entries;
}
} // namespace

std::wstring_view current_request_app() noexcept {
    return currentClient ? currentClient->executable() : std::wstring_view{};
}

std::vector<BlockEntry> recent_blocks() {
    return read_recent_blocks(100).value_or(std::vector<BlockEntry>{});
}

std::optional<std::vector<BlockEntry>> try_recent_blocks() {
    return read_recent_blocks(0);
}

std::vector<std::string> quick_exceptions() {
    const auto path = exceptions_path();
    std::error_code error;
    if (path.empty() || std::filesystem::file_size(path, error) > maxExceptionBytes * 2 || error) return {};
    std::ifstream file(path);
    std::vector<std::string> result;
    std::string line;
    std::size_t bytes = 0;
    while (std::getline(file, line)) {
        if (!valid_site_exception(line) || result.size() >= maxExceptions || (bytes += line.size() + 1) > maxExceptionBytes) return {};
        result.push_back(std::move(line));
    }
    return result;
}

namespace {
bool update_quick_exception(std::string_view value, bool enabled, std::string_view previous = {}) {
    const auto host = normalize_host(value);
    if (!valid_site_exception(host) || host.find('.') == host.npos || host.ends_with(".local")) return false;
    const auto prefix = object_prefix();
    if (prefix.empty()) return false;
    const Handle mutex(CreateMutexW(nullptr, FALSE, (prefix + L".exceptions").c_str()), CloseHandle);
    if (!mutex) return false;
    const Lock lock(mutex.get(), 3000);
    if (!lock) return false;
    auto list = quick_exceptions();
    const auto found = std::ranges::find(list, host);
    if (!previous.empty()) {
        const auto old = std::ranges::find(list, previous);
        if (old == list.end()) return false;
        if (found == old) return true;
        if (found != list.end()) return false;
        *old = host;
    } else if (enabled) {
        if (found != list.end()) return true;
        if (list.size() >= maxExceptions) return false;
        list.push_back(host);
    } else {
        if (found == list.end()) return true;
        list.erase(found);
    }
    const auto path = exceptions_path();
    if (path.empty()) return false;
    std::size_t bytes = 0;
    for (const auto& domain : list) bytes += domain.size() + 1;
    if (bytes > maxExceptionBytes) return false;
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    auto pending = path;
    pending += L".pending";
    std::ofstream file(pending, std::ios::trunc);
    for (const auto& domain : list) file << domain << '\n';
    file.close();
    if (file && MoveFileExW(pending.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    std::filesystem::remove(pending, error);
    return false;
}
} // namespace

bool set_quick_exception(std::string_view value, bool enabled) {
    return update_quick_exception(value, enabled);
}

bool replace_quick_exception(std::string_view previous, std::string_view replacement) {
    const auto old = normalize_host(previous);
    return !old.empty() && update_quick_exception(replacement, true, old);
}
} // namespace fw3::guard
