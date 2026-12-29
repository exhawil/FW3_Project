#pragma once

#include "network_settings.hpp"
#include <chrono>
#include <map>
#include <future>
#include <atomic>
#include <mutex>
#include <string_view>
#include <vector>

namespace fw3::guard {

enum class DnsRecordType { ipv4, ipv6 };
enum class DnsStatus { resolved, noAddress, failed };

struct DnsResult {
    DnsStatus status = DnsStatus::failed;
    std::vector<std::string> addresses;
};

// Retry one failed lookup on the selected encrypted resolver. Never use
// expired answers, switch providers, or retry a negative DNS answer.
inline DnsResult recover_lookup(auto&& lookup) {
    const auto start = std::chrono::steady_clock::now();
    auto result = lookup(DnsRecordType::ipv4);
    if (result.status == DnsStatus::failed && std::chrono::steady_clock::now() - start < std::chrono::seconds(1))
        result = lookup(DnsRecordType::ipv4);
    if (result.status != DnsStatus::resolved) result = lookup(DnsRecordType::ipv6);
    return result;
}

struct ResolverHealth {
    unsigned slow{};
    std::uint64_t until{};
    bool backup(std::uint64_t now) const { return now<until; }
    bool observe(std::uint64_t now,std::uint64_t elapsed,DnsStatus status) {
        if (backup(now)) return false;
        if (status==DnsStatus::failed || elapsed>=450) ++slow; else slow=0;
        if (slow<3 && status!=DnsStatus::failed) return false;
        until=now+60000;
        slow=0;
        return true;
    }
};

class CloudflareDns : public std::enable_shared_from_this<CloudflareDns> {
public:
    explicit CloudflareDns(std::string_view url = cloudflareEndpoint, std::string_view backup = {});
    ~CloudflareDns();
    CloudflareDns(const CloudflareDns&) = delete;
    CloudflareDns& operator=(const CloudflareDns&) = delete;

    [[nodiscard]] DnsResult resolve(std::string_view hostname, DnsRecordType type) const;

    mutable std::atomic_uint64_t switches{}, backupQueries{};
    mutable std::atomic_uint64_t queries{}, hits{}, joined{}, refreshed{};
private:
    using Key = std::pair<std::string,DnsRecordType>;
    DnsResult query_server(const Key& key, unsigned long& ttl) const;
    using Promise = std::promise<DnsResult>;
    DnsResult fill(const Key& key, const std::shared_ptr<Promise>& promise) const;
    struct CachedAnswer {
        DnsResult result;
        std::chrono::steady_clock::time_point expires, refreshAfter;
        unsigned uses{};
    };

    std::unique_ptr<CloudflareDns> alternate_;
    mutable ResolverHealth health_;
    void* session_ = nullptr;
    void* connection_ = nullptr;
    std::wstring path_;
    mutable std::mutex cacheMutex_;
    mutable std::map<Key, CachedAnswer> cache_;
    mutable std::map<Key,std::shared_future<DnsResult>> pending_;
};

} // namespace fw3::guard
