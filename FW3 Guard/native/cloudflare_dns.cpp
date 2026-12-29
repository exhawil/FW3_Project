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
constexpr std::size_t maxCachedAnswers = 4096;
constexpr DWORD maxCacheSeconds = 86400;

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

CloudflareDns::CloudflareDns(std::string_view url,std::string_view backup) {
    if (!backup.empty() && backup!=url) alternate_=std::make_unique<CloudflareDns>(backup);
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
    const auto now=std::chrono::steady_clock::now();
    std::shared_ptr<Promise> promise;
    std::shared_future<DnsResult> waiting;
    DnsResult fresh;
    {
        std::lock_guard lock(cacheMutex_);
        if (auto it=cache_.find(key); it!=cache_.end() && it->second.expires>now) {
            ++hits;
            auto& item=it->second;
            if (++item.uses<3 || now<item.refreshAfter || pending_.contains(key) ||
                pending_.size()>=4 || weak_from_this().expired()) return item.result;
            item.refreshAfter=item.expires;
            fresh=item.result;
        }
        if (auto it=pending_.find(key);it!=pending_.end()) {
            waiting=it->second;
            ++joined;
        } else {
            promise=std::make_shared<Promise>();
            pending_.emplace(key,promise->get_future().share());
        }
    }
    if (waiting.valid()) return waiting.get();
    if (fresh.status!=DnsStatus::resolved) return fill(key,promise);
    // Refresh only on active reuse, never from a periodic timer.
    struct Refresh {
        std::shared_ptr<const CloudflareDns> dns;
        Key key;
        std::shared_ptr<Promise> promise;
    };
    auto job=new Refresh{shared_from_this(),key,promise};
    if (!TrySubmitThreadpoolCallback([](PTP_CALLBACK_INSTANCE,void* data) {
        std::unique_ptr<Refresh> work(static_cast<Refresh*>(data));
        work->dns->fill(work->key,work->promise);
    },job,nullptr)) {
        delete job;
        std::lock_guard lock(cacheMutex_);
        pending_.erase(key);
        promise->set_value({});
    } else ++refreshed;
    return fresh;
}

DnsResult CloudflareDns::fill(const Key& key,const std::shared_ptr<Promise>& promise) const {
    const auto started=std::chrono::steady_clock::now();
    DWORD ttl=maxCacheSeconds;
    ++queries;
    bool alternate=false;
    if (alternate_) {std::lock_guard lock(cacheMutex_); alternate=health_.backup(GetTickCount64());}
    auto secondary=[&] {
        ++backupQueries;
        ttl=maxCacheSeconds;
        return alternate_->connection_ ? alternate_->query_server(key,ttl) : DnsResult{};
    };
    DnsResult result;
    if (alternate) result=secondary();
    if (!alternate || result.status==DnsStatus::failed) {
        const auto begin=GetTickCount64();
        ttl=maxCacheSeconds;
        result=query_server(key,ttl);
        if (alternate_) {
            const auto now=GetTickCount64();
            {
                std::lock_guard lock(cacheMutex_);
                if (alternate) health_={};
                if (health_.observe(now,now-begin,result.status)) ++switches;
            }
            if (!alternate && result.status==DnsStatus::failed) result=secondary();
        }
    }
    const auto life=std::chrono::seconds(ttl);
    const auto expiry=started+life;
    {
        std::lock_guard lock(cacheMutex_);
        if (result.status==DnsStatus::resolved && expiry>std::chrono::steady_clock::now()) {
            if (cache_.size()>=maxCachedAnswers && !cache_.contains(key))
                cache_.erase(std::ranges::min_element(cache_,{},[](const auto& item){return item.second.expires;}));
            cache_.insert_or_assign(key,CachedAnswer{result,expiry,
                expiry-std::min(life/5,std::chrono::seconds(15)),0});
        } else if (result.status!=DnsStatus::failed) cache_.erase(key);
        pending_.erase(key);
        promise->set_value(result);
    }
    return result;
}

DnsResult CloudflareDns::query_server(const Key& key,DWORD& ttl) const {
    const auto& [domain,type]=key;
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
            wchar_t ageText[32]{};
            DWORD length=sizeof(ageText);
            if (WinHttpQueryHeaders(request.get(),WINHTTP_QUERY_CUSTOM,L"Age",ageText,&length,WINHTTP_NO_HEADER_INDEX)) {
                wchar_t* last{};
                const auto age=wcstoul(ageText,&last,10);
                if (*last || ageText==last) ttl=0;
                auto result=decode_response(reinterpret_cast<DNS_MESSAGE_BUFFER*>(response.data()),
                                             static_cast<WORD>(size),recordType,queryName,ttl);
                ttl=ttl>age ? ttl-age : 0;
                return result;
            }
            return decode_response(reinterpret_cast<DNS_MESSAGE_BUFFER*>(response.data()),
                                          static_cast<WORD>(size), recordType, queryName, ttl);
        }
        size += read;
    }
    return {};
}

} // namespace fw3::guard
