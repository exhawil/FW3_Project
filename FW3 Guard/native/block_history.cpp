#include "block_history.hpp"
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
constexpr std::uint32_t signature = 0x31484247;

struct Record {
    std::uint64_t time;
    unsigned hits;
    BlockReason reason;
    std::array<char, 254> host;
    std::array<char, 96> source;
};
struct SharedHistory {
    std::uint32_t signature;
    unsigned next, count;
    std::array<Record, capacity> records;
};
struct Session {
    Handle map{nullptr, CloseHandle}, mutex{nullptr, CloseHandle};
    SharedHistory* data = nullptr;
} session;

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

template<std::size_t N> std::string_view stored(const std::array<char, N>& value) {
    return {value.data(), static_cast<std::size_t>(std::ranges::find(value, '\0') - value.begin())};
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
        Handle mutex(CreateMutexW(nullptr, FALSE, (prefix + L".lock").c_str()), CloseHandle);
        Handle mapping(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(SharedHistory),
                                           prefix.c_str()), CloseHandle);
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
    } catch (...) {}
}

BlockHistorySession::~BlockHistorySession() {
    if (!open_) return;
    UnmapViewOfFile(session.data);
    session.data = nullptr;
    session.map.reset();
    session.mutex.reset();
}

void record_block(std::string_view host, BlockDecision decision) noexcept {
    auto* data = session.data;
    if (!data || !decision || !valid_hostname(host)) return;
    const Lock lock(session.mutex.get(), 0);
    if (!lock) return;
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    const auto time = (static_cast<std::uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    const auto previous = (data->next + capacity - 1) % capacity;
    auto& recent = data->records[previous];
    if (data->count && recent.reason == decision.reason && stored(recent.host) == host && stored(recent.source) == decision.source &&
        time >= recent.time && time - recent.time < 5ULL * 10000000) {
        if (recent.hits < 99999) ++recent.hits;
        recent.time = time;
        return;
    }
    auto& entry = data->records[data->next];
    entry.time = time;
    entry.hits = 1;
    entry.reason = decision.reason;
    store(entry.host, host);
    store(entry.source, decision.source);
    data->next = (data->next + 1) % capacity;
    if (data->count < capacity) ++data->count;
}

namespace {
std::optional<std::vector<BlockEntry>> read_recent_blocks(DWORD wait) {
    const auto prefix = object_prefix();
    if (prefix.empty()) return {};
    const Handle mutex(OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, (prefix + L".lock").c_str()), CloseHandle);
    const Handle mapping(OpenFileMappingW(FILE_MAP_READ, FALSE, prefix.c_str()), CloseHandle);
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
        entries.push_back({row.time, row.hits, row.reason, std::string(host), std::string(stored(row.source))});
    }
    return entries;
}
} // namespace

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
