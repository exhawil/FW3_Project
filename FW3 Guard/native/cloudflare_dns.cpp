#include "cloudflare_dns.hpp"
#include "host_name.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windns.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <memory>
#include <set>

namespace fw3::guard {
namespace {

using HttpRequest = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
constexpr std::size_t maxCachedAnswers = 128;
constexpr DWORD maxCacheSeconds = 60;

void free_dns_records(DNS_RECORDW* records) {
    DnsRecordListFree(records, DnsFreeRecordList);
}

std::wstring normalized_name(const wchar_t* name) {
    std::wstring normalized(name);
    if (normalized.ends_with(L'.')) normalized.pop_back();
    for (wchar_t& character : normalized) {
        if (character >= L'A' && character <= L'Z') character += L'a' - L'A';
    }
    return normalized;
}

DnsResult decode_response(DNS_MESSAGE_BUFFER* response, WORD bytes, WORD type, std::wstring name, DWORD& ttl) {
    auto& header = response->MessageHead;
    if (bytes < sizeof(DNS_HEADER) || !header.IsResponse || header.Truncation || header.Xid != 0) return {};
    DNS_BYTE_FLIP_HEADER_COUNTS(&header);
    if (header.QuestionCount != 1) return {};
    if (header.ResponseCode == DNS_RCODE_NAME_ERROR) return {DnsStatus::noAddress, {}};
    if (header.ResponseCode != DNS_RCODE_NOERROR) return {};
    if (header.AnswerCount == 0) return {DnsStatus::noAddress, {}};

    DNS_RECORDW* rawRecords = nullptr;
    const auto parseStatus = DnsExtractRecordsFromMessage_W(response, bytes, &rawRecords);
    const std::unique_ptr<DNS_RECORDW, decltype(&free_dns_records)> records(rawRecords, free_dns_records);
    if (parseStatus != ERROR_SUCCESS) return {};

    std::set<std::wstring> visited;
    DnsResult result{DnsStatus::noAddress, {}};
    while (visited.size() < 16 && visited.insert(name).second) {
        std::wstring alias;
        DWORD aliasTtl = 0;
        for (const auto* record = records.get(); record; record = record->pNext) {
            if (record->Flags.S.Section != DnsSectionAnswer || !record->pName ||
                normalized_name(record->pName) != name) continue;
            if (record->wType == DNS_TYPE_CNAME && record->Data.CNAME.pNameHost) {
                alias = normalized_name(record->Data.CNAME.pNameHost);
                aliasTtl = record->dwTtl;
            }
            if (record->wType != type) continue;
            std::array<char, INET6_ADDRSTRLEN> address{};
            const auto* converted = type == DNS_TYPE_A
                ? InetNtopA(AF_INET, &record->Data.A.IpAddress, address.data(), address.size())
                : InetNtopA(AF_INET6, &record->Data.AAAA.Ip6Address, address.data(), address.size());
            if (converted) {
                ttl = std::min(ttl, record->dwTtl);
                if (std::ranges::find(result.addresses, converted) == result.addresses.end()) result.addresses.emplace_back(converted);
            }
        }
        if (!result.addresses.empty()) {
            result.status = DnsStatus::resolved;
            return result;
        }
        if (alias.empty()) return result;
        ttl = std::min(ttl, aliasTtl);
        name = std::move(alias);
    }
    return {};
}

} // namespace

CloudflareDns::CloudflareDns(std::string_view url) {
    const auto endpoint = parse_https_endpoint(url);
    if (!endpoint) return;
    session_ = WinHttpOpen(L"FW3 Guard", WINHTTP_ACCESS_TYPE_NO_PROXY,
                           WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session_) return;
    if (!WinHttpSetTimeouts(session_, 3000, 3000, 3000, 3000)) return;
    DWORD protocols = WINHTTP_PROTOCOL_FLAG_HTTP2;
    WinHttpSetOption(session_, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &protocols, sizeof(protocols));
    path_ = endpoint->path;
    connection_ = WinHttpConnect(session_, endpoint->host.c_str(), endpoint->port, 0);
}

CloudflareDns::~CloudflareDns() {
    if (connection_) WinHttpCloseHandle(connection_);
    if (session_) WinHttpCloseHandle(session_);
}

DnsResult CloudflareDns::resolve(std::string_view hostname, DnsRecordType type) const {
    const auto key = std::pair{normalize_host(hostname), type};
    const auto& domain = key.first;
    if (!connection_ || !valid_hostname(domain) || domain.find('.') == domain.npos) return {};
    const auto started = std::chrono::steady_clock::now();
    {
        const std::lock_guard lock(cacheMutex_);
        if (const auto cached = cache_.find(key); cached != cache_.end() && cached->second.expires > started) {
            return cached->second.result;
        }
    }
    const std::wstring queryName(domain.begin(), domain.end());
    const WORD recordType = type == DnsRecordType::ipv4 ? DNS_TYPE_A : DNS_TYPE_AAAA;
    // RFC 8484 recommends transaction ID zero. Set RD and QDCOUNT to one.
    std::vector<char> query(sizeof(DNS_HEADER), '\0');
    query[2] = 1;
    query[5] = 1;
    std::string_view labels(domain);
    while (!labels.empty()) {
        const auto dot = labels.find('.');
        const auto label = labels.substr(0, dot);
        query.push_back(static_cast<char>(label.size()));
        query.insert(query.end(), label.begin(), label.end());
        if (dot == labels.npos) break;
        labels.remove_prefix(dot + 1);
    }
    // Root label, QTYPE and QCLASS (Internet).
    query.insert(query.end(), {0, 0, static_cast<char>(recordType), 0, 1});
    const auto queryBytes = static_cast<DWORD>(query.size());
    const HttpRequest request(WinHttpOpenRequest(connection_, L"POST", path_.c_str(), nullptr,
                                               WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                               WINHTTP_FLAG_SECURE), WinHttpCloseHandle);
    if (!request) return {};
    DWORD disabled = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    if (!WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled))) return {};
    constexpr wchar_t headers[] =
        L"Content-Type: application/dns-message\r\nAccept: application/dns-message\r\n";
    if (!WinHttpSendRequest(request.get(), headers, static_cast<DWORD>(std::size(headers) - 1),
                            query.data(), queryBytes, queryBytes, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr)) return {};
    DWORD status = 0;
    DWORD statusBytes = sizeof(status);
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusBytes, WINHTTP_NO_HEADER_INDEX) ||
        status != 200) return {};

    std::array<wchar_t, 64> contentType{};
    DWORD contentTypeBytes = static_cast<DWORD>(sizeof(contentType));
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX,
                             contentType.data(), &contentTypeBytes, WINHTTP_NO_HEADER_INDEX) ||
        _wcsicmp(contentType.data(), L"application/dns-message") != 0) return {};

    std::vector<char> response(65536);
    DWORD size = 0;
    while (size < response.size()) {
        DWORD read = 0;
        if (!WinHttpReadData(request.get(), response.data() + size,
                             static_cast<DWORD>(response.size() - size), &read)) return {};
        if (read == 0) {
            DWORD ttl = maxCacheSeconds;
            auto result = decode_response(reinterpret_cast<DNS_MESSAGE_BUFFER*>(response.data()),
                                          static_cast<WORD>(size), recordType, queryName, ttl);
            const auto expiry = started + std::chrono::seconds(ttl);
            if (result.status == DnsStatus::resolved && expiry > std::chrono::steady_clock::now()) {
                const std::lock_guard lock(cacheMutex_);
                const auto cached = cache_.find(key);
                if (cached == cache_.end() && cache_.size() >= maxCachedAnswers) {
                    cache_.erase(std::ranges::min_element(cache_, {}, [](const auto& entry) { return entry.second.expires; }));
                }
                if (cached == cache_.end() || cached->second.expires <= started) {
                    cache_.insert_or_assign(key, CachedAnswer{result, expiry});
                }
            }
            return result;
        }
        size += read;
    }
    return {};
}

} // namespace fw3::guard
