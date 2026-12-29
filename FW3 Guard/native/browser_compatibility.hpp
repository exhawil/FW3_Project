#pragma once
#include "block_history.hpp"
#include <array>
#include <atomic>
#include <mutex>

namespace fw3::guard {
// All entries live only in the proxy process. Never evict an active entry to
// make room for a new one: this also bounds same-URL retries under contention.
inline constexpr std::string_view certificateTunnelSource = "Client certificate rejection - temporary tunnel";
class BrowserCompatibility {
    struct Entry {
        std::string host;
        std::wstring app;
        std::uint64_t expiry{};
    };
    std::array<Entry, 32> entries{};
    // Pending observations never consume or evict an active compatibility slot.
    struct Pending : Entry { unsigned hits{}; bool certificate{}; };
    std::array<Pending, 64> pending{};
    std::mutex mutex;
    std::atomic_uint64_t latest{};
    bool enabled = false;
public:
    void configure(bool on) {
        const std::lock_guard lock(mutex);
        enabled = on;
        if (!on) {
            entries = {};
            pending = {};
            latest = 0;
        }
    }

    enum class Trigger { navigation, challenge, response, certificate };

    std::string_view observe(std::string_view host, std::wstring_view app, std::uint64_t now, Trigger trigger) {
        const std::lock_guard lock(mutex);
        if (!enabled) return disabledSource;
        if (host.empty() || app.empty() || app.size() > 512) return unknownAppSource;
        Entry* free = nullptr;
        for (auto& row : entries) {
            if (row.expiry <= now) free = &row;
            else if (row.host == host && row.app == app) return activeSource;
        }
        if (!free) return fullSource;
        const bool certificate = trigger == Trigger::certificate;
        if (trigger == Trigger::response || certificate) {
            Pending* slot = nullptr;
            for (auto& row : pending) {
                if (row.expiry <= now) slot = &row;
                else if (row.host == host && row.app == app && row.certificate == certificate) { slot = &row; break; }
            }
            if (!slot) return fullSource;
            if (slot->expiry <= now)
                *slot = {{std::string(host), std::wstring(app), now + (certificate ? 30000 : 5000)}, 0, certificate};
            if (++slot->hits < (certificate ? 2u : 3u)) return waitingSource;
            *slot = {};
        }
        *free = {std::string(host), std::wstring(app), now + (certificate ? 120000 : 600000)};
        if (latest < free->expiry) latest = free->expiry;
        if (certificate) return certificateTunnelSource;
        return trigger == Trigger::navigation ? compatibilitySource :
               trigger == Trigger::challenge ? challengeSource : repeatedSource;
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

inline std::string_view relay_failure(std::string_view headers) {
    const auto status = headers.substr(0, headers.find("\r\n"));
    if (status == "HTTP/1.1 502 FW3-Relay-DNS") return "Relay DNS no address";
    if (status == "HTTP/1.1 502 FW3-Relay-TCP") return "Relay TCP connect";
    return {};
}

inline bool retryable_read(std::string_view method, std::string_view target, bool body,
                           bool range, bool sensitive) {
    return (method == "GET" || method == "HEAD") && !body && !range && !sensitive &&
           target.find('?') == target.npos;
}

inline bool retryable_navigation(std::string_view method, std::string_view destination,
                                 std::string_view mode, bool activated, bool hasBody,
                                 bool range, bool authorization) {
    return method == "GET" && destination == "document" && mode == "navigate" &&
           activated && !hasBody && !range && !authorization;
}
} // namespace fw3::guard
