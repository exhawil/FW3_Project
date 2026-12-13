#pragma once
#include "block_history.hpp"
#include <array>
#include <atomic>
#include <mutex>

namespace fw3::guard {
// All entries live only in the proxy process. Never evict an active entry to
// make room for a new one: this also bounds same-URL retries under contention.
class BrowserCompatibility {
    struct Entry {
        std::string host;
        std::wstring app;
        std::uint64_t expiry{};
    };
    std::array<Entry, 32> entries{};
    std::mutex mutex;
    std::atomic_uint64_t latest{};
    bool enabled = false;
public:
    void configure(bool on) {
        const std::lock_guard lock(mutex);
        enabled = on;
        if (!on) {
            entries = {};
            latest = 0;
        }
    }

    bool begin(std::string_view host, std::wstring_view app, std::uint64_t now) {
        if (host.empty() || app.empty() || app.size() > 512) return false;
        const std::lock_guard lock(mutex);
        if (!enabled) return false;
        Entry* free = nullptr;
        for (auto& row : entries) {
            if (row.expiry <= now) free = &row;
            else if (row.host == host && row.app == app) return false;
        }
        if (!free) return false;
        *free = {std::string(host), std::wstring(app), now + 600000};
        if (latest < free->expiry) latest = free->expiry;
        return true;
    }

    bool matches(std::string_view host, BlockHistoryClient& client, std::uint64_t now) {
        if (latest.load(std::memory_order_relaxed) <= now) return false;
        {
            const std::lock_guard lock(mutex);
            bool found = false;
            for (auto& row : entries)
                if (row.expiry > now && row.host == host) { found = true; break; }
            if (!found) return false;
        }
        // Resolve the process outside the lock and only for an eligible host.
        const auto app = client.executable();
        const std::lock_guard lock(mutex);
        for (auto& row : entries)
            if (row.expiry > now && row.host == host && row.app == app) return true;
        return false;
    }
};
inline BrowserCompatibility browserCompatibility;

inline bool retryable_navigation(std::string_view method, std::string_view destination,
                                 std::string_view mode, bool activated, bool hasBody,
                                 bool range, bool authorization) {
    return method == "GET" && destination == "document" && mode == "navigate" &&
           activated && !hasBody && !range && !authorization;
}
} // namespace fw3::guard
