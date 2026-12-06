#include "network_settings.hpp"
#include "cloudflare_dns.hpp"
#include "proxy_journal.hpp"
#include "host_name.hpp"

#include <windows.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <memory>

namespace fw3::guard {
namespace {
constexpr std::size_t maxEntries = 12;
constexpr std::array defaultFilters{
    "https://easylist.to/easylist/easylist.txt",
    "https://easylist.to/easylist/easyprivacy.txt",
    "https://cdn.jsdelivr.net/npm/@list-kr/filterslists@latest/dist/filterslist-AdGuard.txt"
};
constexpr std::array defaultResolvers{
    cloudflareEndpoint, std::string_view("https://dns.google/dns-query"),
    std::string_view("https://dns.quad9.net/dns-query")
};
constexpr std::array presets{
    FilterPreset{"EasyList", defaultFilters[0], L"일반 광고"},
    FilterPreset{"EasyPrivacy", defaultFilters[1], L"추적 요청"},
    FilterPreset{"List-KR", defaultFilters[2], L"한국 사이트"},
    FilterPreset{"EasyList Cookie List", "https://secure.fanboy.co.nz/fanboy-cookiemonster.txt", L"쿠키 안내 배너"},
    FilterPreset{"Fanboy's Social Blocking List", "https://easylist.to/easylist/fanboy-social.txt", L"소셜 위젯"},
    FilterPreset{"Fanboy's Annoyance List", "https://secure.fanboy.co.nz/fanboy-annoyance.txt", L"쿠키 배너·소셜 위젯·팝업"},
    FilterPreset{"AdGuard Base Filter", "https://filters.adtidy.org/extension/chromium/filters/2_optimized.txt", L"일반 광고 · 경량판"}
};
constexpr std::array threatPresets{
    FilterPreset{"URLhaus Online", "https://malware-filter.gitlab.io/malware-filter/urlhaus-filter-domains-online.txt", L"악성코드 유포 도메인"},
    FilterPreset{"OpenPhish Community", "https://raw.githubusercontent.com/openphish/public_feed/refs/heads/main/feed.txt", L"피싱 주소"}
};

bool write_network_settings(const NetworkSettings& settings) {
    const auto directory = guard_data_path();
    if (directory.empty()) return false;
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) return false;
    const auto pending = directory / (L"network." + std::to_wstring(GetCurrentProcessId()) + L".pending");
    std::ofstream output(pending);
    output << "FW3 Guard network 1\n";
    for (const auto& value : settings.filters) output << "filter=" << value << '\n';
    for (const auto& value : settings.threats) output << "threat=" << value << '\n';
    for (const auto& value : settings.resolvers) output << "dns=" << value << '\n';
    output << "active=" << settings.activeResolver << "\ndefuse-detectors=" << (settings.defuseDetectors ? '1' : '0') << '\n';
    if (!settings.defaultAllowedSites) output << "default-allowed-sites=0\n";
    output.close();
    if (output && MoveFileExW(pending.c_str(), (directory / L"network.txt").c_str(),
                              MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    std::filesystem::remove(pending, error);
    return false;
}
} // namespace

std::optional<HttpsEndpoint> parse_https_endpoint(std::string_view url) {
    if (!url.starts_with("https://") || url.size() > 1024 ||
        !std::ranges::all_of(url, [](unsigned char c) { return c > 32 && c < 127 && c != '#' && c != '\\'; })) {
        return std::nullopt;
    }
    url.remove_prefix(8);
    const auto slash = url.find('/');
    if (slash == url.npos || slash == 0) return std::nullopt;
    const auto authority = url.substr(0, slash);
    const auto colon = authority.find(':');
    const auto host = ascii_lower(authority.substr(0, colon));
    unsigned port = 443;
    if (!valid_hostname(host) || host.find('.') == host.npos) return std::nullopt;
    if (colon != authority.npos) {
        auto portText = authority.substr(colon + 1);
        const auto [end, error] = std::from_chars(portText.data(), portText.data() + portText.size(), port);
        if (error != std::errc{} || end != portText.data() + portText.size() || port == 0 || port > 65535) return std::nullopt;
    }
    const auto path = url.substr(slash);
    return HttpsEndpoint{{host.begin(), host.end()}, {path.begin(), path.end()}, static_cast<std::uint16_t>(port)};
}

NetworkSettings default_network_settings() {
    return {{defaultFilters.begin(), defaultFilters.end()}, {}, {defaultResolvers.begin(), defaultResolvers.end()},
            std::string(cloudflareEndpoint)};
}

std::string_view endpoint_label(std::string_view url) {
    for (const auto& preset : presets) if (url == preset.url) return preset.title;
    for (const auto& preset : threatPresets) if (url == preset.url) return preset.title;
    constexpr std::array dnsLabels{"Cloudflare", "Google Public DNS", "Quad9"};
    for (std::size_t i = 0; i < defaultResolvers.size(); ++i) if (url == defaultResolvers[i]) return dnsLabels[i];
    return {};
}

std::span<const FilterPreset> filter_catalog() { return presets; }
std::span<const FilterPreset> threat_catalog() { return threatPresets; }

NetworkSettings read_network_settings() {
    const auto directory = guard_data_path();
    if (directory.empty()) return default_network_settings();
    const auto file = directory / L"network.txt";
    std::error_code error;
    if (std::filesystem::file_size(file, error) > 40000 || error) return default_network_settings();
    std::ifstream input(file);
    std::string line;
    if (!std::getline(input, line) || line != "FW3 Guard network 1") return default_network_settings();
    NetworkSettings result;
    while (std::getline(input, line)) {
        const auto separator = line.find('=');
        if (separator == line.npos) return default_network_settings();
        const auto key = std::string_view(line).substr(0, separator);
        auto url = line.substr(separator + 1);
        if (key == "active") { result.activeResolver = std::move(url); continue; }
        if (key == "defuse-detectors" && (url == "0" || url == "1")) {
            result.defuseDetectors = url == "1";
            continue;
        }
        if (key == "default-allowed-sites" && (url == "0" || url == "1")) {
            result.defaultAllowedSites = url == "1";
            continue;
        }
        if ((key != "filter" && key != "threat" && key != "dns") || !parse_https_endpoint(url)) return default_network_settings();
        auto& entries = key == "filter" ? result.filters : key == "threat" ? result.threats : result.resolvers;
        if (entries.size() >= maxEntries || std::ranges::find(entries, url) != entries.end()) return default_network_settings();
        entries.push_back(std::move(url));
    }
    if (!input.eof() || result.resolvers.empty() ||
        std::ranges::find(result.resolvers, result.activeResolver) == result.resolvers.end()) return default_network_settings();
    return result;
}

NetworkResult change_network_settings(NetworkList list, NetworkChange change, std::string_view value,
    const std::function<NetworkResult(const NetworkSettings&)>& verifyFilters) {
    const std::unique_ptr<void, decltype(&CloseHandle)> lock(CreateMutexW(nullptr, FALSE, L"Local\\FW3GuardNetworkSettings"),
                                                            CloseHandle);
    if (!lock) return NetworkResult::saveFailed;
    const auto acquired = WaitForSingleObject(lock.get(), 5000);
    if (acquired != WAIT_OBJECT_0 && acquired != WAIT_ABANDONED) return NetworkResult::saveFailed;
    const std::unique_ptr<void, decltype(&ReleaseMutex)> held(lock.get(), ReleaseMutex);
    auto settings = read_network_settings();
    const auto previousResolver = settings.activeResolver;
    auto& entries = list == NetworkList::filters ? settings.filters :
        list == NetworkList::threats ? settings.threats : settings.resolvers;
    const auto match = std::ranges::find(entries, value);
    switch (change) {
        case NetworkChange::add:
            if (!parse_https_endpoint(value)) return NetworkResult::invalid;
            if (match != entries.end()) return NetworkResult::duplicate;
            if (entries.size() >= maxEntries) return NetworkResult::limit;
            entries.emplace_back(value);
            break;
        case NetworkChange::remove:
            if (match == entries.end()) return NetworkResult::missing;
            if (list == NetworkList::dns && entries.size() == 1) return NetworkResult::limit;
            entries.erase(match);
            if (list == NetworkList::dns && settings.activeResolver == value) settings.activeResolver = entries.front();
            break;
        case NetworkChange::select:
            if (list != NetworkList::dns || match == entries.end()) return NetworkResult::missing;
            settings.activeResolver = *match;
            break;
        case NetworkChange::reset:
            if (list == NetworkList::filters) entries = default_network_settings().filters;
            else if (list == NetworkList::threats) entries.clear();
            else {
                entries = default_network_settings().resolvers;
                settings.activeResolver = cloudflareEndpoint;
            }
            break;
    }
    if (list == NetworkList::dns && settings.activeResolver != previousResolver &&
        CloudflareDns(settings.activeResolver).resolve("example.com", DnsRecordType::ipv4).status != DnsStatus::resolved) {
        return NetworkResult::unreachable;
    }
    if (list != NetworkList::dns && verifyFilters) {
        const auto result = verifyFilters(settings);
        if (result != NetworkResult::ok) return result;
    }
    return write_network_settings(settings) ? NetworkResult::ok : NetworkResult::saveFailed;
}

namespace {

bool set_network_flag(bool NetworkSettings::*flag, bool enabled) {
    const std::unique_ptr<void, decltype(&CloseHandle)> lock(CreateMutexW(nullptr, FALSE, L"Local\\FW3GuardNetworkSettings"),
                                                            CloseHandle);
    if (!lock) return false;
    const auto acquired = WaitForSingleObject(lock.get(), 5000);
    if (acquired != WAIT_OBJECT_0 && acquired != WAIT_ABANDONED) return false;
    const std::unique_ptr<void, decltype(&ReleaseMutex)> held(lock.get(), ReleaseMutex);
    auto settings = read_network_settings();
    settings.*flag = enabled;
    return write_network_settings(settings);
}

} // namespace

bool set_adblock_detection_guard(bool enabled) {
    return set_network_flag(&NetworkSettings::defuseDetectors, enabled);
}

bool set_default_allowed_sites(bool enabled) {
    return set_network_flag(&NetworkSettings::defaultAllowedSites, enabled);
}

} // namespace fw3::guard
