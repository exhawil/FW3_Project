#pragma once

#include "network_settings.hpp"
#include <chrono>
#include <map>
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

class CloudflareDns {
public:
    explicit CloudflareDns(std::string_view url = cloudflareEndpoint);
    ~CloudflareDns();
    CloudflareDns(const CloudflareDns&) = delete;
    CloudflareDns& operator=(const CloudflareDns&) = delete;

    [[nodiscard]] DnsResult resolve(std::string_view hostname, DnsRecordType type) const;

private:
    struct CachedAnswer {
        DnsResult result;
        std::chrono::steady_clock::time_point expires;
    };

    void* session_ = nullptr;
    void* connection_ = nullptr;
    std::wstring path_;
    mutable std::mutex cacheMutex_;
    mutable std::map<std::pair<std::string, DnsRecordType>, CachedAnswer> cache_;
};

} // namespace fw3::guard
