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
constexpr std::size_t maxInspectedDomains = 64;
constexpr std::size_t maxAppExceptions = 32;
constexpr std::size_t maxRequestExceptions = 64;
constexpr std::size_t maxNetworkSettingsBytes = 224 * 1024;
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

bool valid_app_exception_host(std::string_view value) {
    if (value.starts_with(domainExceptionPrefix)) value.remove_prefix(domainExceptionPrefix.size());
    return valid_hostname(value) && value.find('.') != value.npos && !value.ends_with(".local") &&
        !value.ends_with(".localhost") && !value.ends_with(".home.arpa") &&
        value.find_first_not_of("0123456789.") != value.npos;
}

bool same_path(std::wstring_view left, std::wstring_view right) {
    return CompareStringOrdinal(left.data(), static_cast<int>(left.size()), right.data(),
                                static_cast<int>(right.size()), TRUE) == CSTR_EQUAL;
}

std::optional<std::wstring> app_exception_path(std::wstring_view value) {
    if (value.empty() || value.size() > 512 ||
        std::ranges::any_of(value, [](wchar_t c) { return c < L' '; })) return std::nullopt;
    auto path = std::filesystem::path(value).lexically_normal();
    if (!path.is_absolute() || !same_path(path.extension().native(), L".exe")) return std::nullopt;
    path.make_preferred();
    return std::move(path).native();
}

std::optional<RequestInspectionException> request_inspection_exception(std::string_view url) {
    if (url.find('?') != url.npos) return std::nullopt;
    const bool secure = !url.starts_with("http://");
    const auto validationUrl = secure ? std::string{} : "https://" + std::string(url.substr(7));
    const auto endpoint = parse_https_endpoint(secure ? url : std::string_view(validationUrl));
    if (!endpoint || endpoint->port != 443) return std::nullopt;
    const std::size_t schemeLength = secure ? 8 : 7;
    const auto path = url.find('/', schemeLength);
    const auto authority = url.substr(schemeLength, path - schemeLength);
    if (!secure && authority.find(':') != authority.npos) return std::nullopt;
    const auto host = authority.substr(0, authority.find(':'));
    return RequestInspectionException{normalize_host(host), std::string(url.substr(path)), secure};
}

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
    if (!settings.youtube.ads) output << "youtube-ads=0\n";
    if (settings.youtube.hideShorts) output << "youtube-hide-shorts=1\n";
    if (!settings.tlsPreparation) output << "prepare-tls=0\n";
    if (!settings.acceleration) output << "acceleration=0\n";
    for (const auto& [key,score]:settings.votes) output<<"pair="<<key<<char('4'+score)<<'\n';
    if (settings.activity) output<<"activity="<<settings.activity<<'\n';
    if (settings.telemetry) output<<"telemetry=1\n";
    if (!settings.backupResolver.empty()) output<<"backup-dns="<<settings.backupResolver<<'\n';
    if (!settings.autoCompatibility) output << "auto-compatibility=0\n";
    output << "dpi=" << (settings.dpiProtection ? '1' : '0') << '\n';
    output << "active=" << settings.activeResolver << "\ndefuse-detectors=" << (settings.defuseDetectors ? '1' : '0') << '\n';
    if (!settings.defaultAllowedSites) output << "default-allowed-sites=0\n";
    for (const auto& domain : settings.inspectedDomains) output << "inspect-domain=" << domain << '\n';
    for (const auto& rule:settings.apps) {
        const auto path=std::filesystem::path(rule.executable).u8string();
        output<<"app-mode="<<app_mode_name(rule.mode)<<'\t';
        output.write(reinterpret_cast<const char*>(path.data()),static_cast<std::streamsize>(path.size()));
        output<<'\n';
    }
    for (const auto& rule : settings.appInspectionExceptions) {
        const auto path = std::filesystem::path(rule.executable).u8string();
        output << "inspect-app-exception=" << rule.host << '\t';
        output.write(reinterpret_cast<const char*>(path.data()), static_cast<std::streamsize>(path.size()));
        output << '\n';
    }
    for (const auto& rule : settings.requestInspectionExceptions) {
        output << "inspect-request-exception=" << inspection_request_url(rule) << '\n';
    }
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
    if (std::filesystem::file_size(file, error) > maxNetworkSettingsBytes || error) return default_network_settings();
    std::ifstream input(file);
    std::string line;
    if (!std::getline(input, line) || line != "FW3 Guard network 1") return default_network_settings();
    NetworkSettings result;
    while (std::getline(input, line)) {
        const auto separator = line.find('=');
        if (separator == line.npos) return default_network_settings();
        const auto key = std::string_view(line).substr(0, separator);
        auto url = line.substr(separator + 1);
        if (key=="pair" && url.size()==65 && url.back()>='1' && url.back()<='7' && result.votes.size()<512) {
            int score=url.back()-'4';
            url.pop_back();
            if (url.find_first_not_of("0123456789abcdef")==url.npos && score) result.votes[url]=score;
            continue;
        }
        if (key=="activity" && (url=="1" || url=="2")) {result.activity=url[0]-'0';continue;}
        if (key=="telemetry" && url=="1") {result.telemetry=true;continue;}
        if (key=="backup-dns") { result.backupResolver=std::move(url); continue; }
        if (key == "active") { result.activeResolver = std::move(url); continue; }
        if (result.youtube.parse(key, url)) continue;
        if (key=="prepare-tls" && (url=="0" || url=="1")) {
            result.tlsPreparation=url=="1";
            continue;
        }
        if (key == "acceleration" && (url == "0" || url == "1")) {
            result.acceleration = url == "1";
            continue;
        }
        if (key == "auto-compatibility" && (url == "0" || url == "1")) {
            result.autoCompatibility = url == "1";
            continue;
        }
        if (key == "dpi" && (url == "0" || url == "1")) {
            result.dpiProtection = url == "1";
            continue;
        }
        if (key == "defuse-detectors" && (url == "0" || url == "1")) {
            result.defuseDetectors = url == "1";
            continue;
        }
        if (key == "default-allowed-sites" && (url == "0" || url == "1")) {
            result.defaultAllowedSites = url == "1";
            continue;
        }
        if (key == "inspect-domain") {
            if (valid_hostname(url) && url.find('.') != url.npos &&
                result.inspectedDomains.size() < maxInspectedDomains &&
                std::ranges::find(result.inspectedDomains, url) == result.inspectedDomains.end()) {
                result.inspectedDomains.push_back(std::move(url));
            }
            continue;
        }
        if (key=="app-mode") {
            const auto sep=url.find('\t');
            if (sep!=url.npos && result.apps.size()<maxAppExceptions) {
                const auto token=url.substr(0,sep);
                const auto utf8=std::string_view(url).substr(sep+1);
                try {
                    const auto appFile=std::filesystem::path(std::u8string_view(
                        reinterpret_cast<const char8_t*>(utf8.data()),utf8.size()));
                    if (auto path=app_exception_path(appFile.native())) {
                        for (auto mode:{AppMode::domains,AppMode::bypass,AppMode::blocked})
                            if (app_mode_name(mode)==token && app_mode(result.apps,*path)==AppMode::standard)
                                result.apps.push_back({*path,mode});
                    }
                } catch (const std::filesystem::filesystem_error&) {}
            }
            continue;
        }
        if (key == "inspect-app-exception") {
            const auto tab = url.find('\t');
            if (tab != url.npos && result.appInspectionExceptions.size() < maxAppExceptions) {
                const auto host = std::string_view(url).substr(0, tab);
                const auto path = std::string_view(url).substr(tab + 1);
                try {
                    const auto unicode = std::filesystem::path(std::u8string_view(
                        reinterpret_cast<const char8_t*>(path.data()), path.size()));
                    if (auto executable = app_exception_path(unicode.native()); executable && valid_app_exception_host(host)) {
                        result.appInspectionExceptions.push_back({std::string(host), std::move(*executable)});
                    }
                } catch (const std::filesystem::filesystem_error&) {}
            }
            continue;
        }
        if (key == "inspect-request-exception") {
            if (auto rule = request_inspection_exception(url); rule &&
                result.requestInspectionExceptions.size() < maxRequestExceptions) {
                result.requestInspectionExceptions.push_back(std::move(*rule));
            }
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
    if (list==NetworkList::dns && (settings.activeResolver==settings.backupResolver || change==NetworkChange::reset ||
        std::ranges::find(settings.resolvers,settings.backupResolver)==settings.resolvers.end())) settings.backupResolver.clear();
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

NetworkResult update_network_options(const auto& update) {
    const std::unique_ptr<void, decltype(&CloseHandle)> lock(CreateMutexW(nullptr, FALSE, L"Local\\FW3GuardNetworkSettings"),
                                                            CloseHandle);
    if (!lock) return NetworkResult::saveFailed;
    const auto acquired = WaitForSingleObject(lock.get(), 5000);
    if (acquired != WAIT_OBJECT_0 && acquired != WAIT_ABANDONED) return NetworkResult::saveFailed;
    const std::unique_ptr<void, decltype(&ReleaseMutex)> held(lock.get(), ReleaseMutex);
    auto settings = read_network_settings();
    const auto result = update(settings);
    if (result != NetworkResult::ok) return result;
    return write_network_settings(settings) ? NetworkResult::ok : NetworkResult::saveFailed;
}

} // namespace

bool set_youtube_option(YouTubeSetting option, bool enabled) {
    return update_network_options([=](auto& settings) {
        if (option == YouTubeSetting::ads) settings.youtube.ads = enabled;
        else settings.youtube.hideShorts = enabled;
        return NetworkResult::ok;
    }) == NetworkResult::ok;
}

AppMode app_mode(std::span<const AppPolicy> apps,std::wstring_view path) {
    if (!path.empty()) for (const auto& rule:apps)
        if (same_path(rule.executable,path)) return rule.mode;
    return AppMode::standard;
}
NetworkResult save_app_mode(std::wstring_view path, AppMode mode) {
    auto file=app_exception_path(path);
    if (!file || file->find_first_of(L"*?%\"")!=file->npos) return NetworkResult::invalid;
    return update_network_options([&](auto& settings){
        auto& apps=settings.apps;
        std::erase_if(apps,[&](const auto& item){return same_path(item.executable,*file);});
        if (mode!=AppMode::standard) {
            if (apps.size()>=maxAppExceptions) return NetworkResult::limit;
            apps.push_back({*file,mode});
        }
        return NetworkResult::ok;
    });
}

bool vote_on_pair(std::string key,int choice) {
    return update_network_options([&](auto& s) {
        if (key=="all" && !choice) {s.votes.clear();return NetworkResult::ok;}
        if (key.size()!=64 || key.find_first_not_of("0123456789abcdef")!=key.npos) return NetworkResult::invalid;
        if (!choice) s.votes.erase(key);
        else {
            if (!s.votes.contains(key) && s.votes.size()>=512) return NetworkResult::limit;
            auto& score=s.votes[key];
            score=std::clamp(score+choice,-3,3);
            if (!score) s.votes.erase(key);
        }
        return NetworkResult::ok;
    })==NetworkResult::ok;
}
bool set_activity(unsigned mode) {
    return mode<=2 && update_network_options([mode](auto& s){s.activity=mode;return NetworkResult::ok;})==NetworkResult::ok;
}
bool set_telemetry(bool enabled) {
    return update_network_options([enabled](auto& s){s.telemetry=enabled;return NetworkResult::ok;})==NetworkResult::ok;
}
bool set_backup_resolver(std::string_view url) {
    return update_network_options([url](auto& settings) {
        if (!url.empty() && (settings.activeResolver==url ||
            std::ranges::find(settings.resolvers,url)==settings.resolvers.end())) return NetworkResult::missing;
        settings.backupResolver=url;
        return NetworkResult::ok;
    })==NetworkResult::ok;
}

bool set_tls_preparation(bool enabled) {
    return update_network_options([enabled](auto& settings) {
        settings.acceleration=true;
        settings.tlsPreparation=enabled;
        return NetworkResult::ok;
    })==NetworkResult::ok;
}

bool set_acceleration(bool enabled) {
    return update_network_options([enabled](auto& settings) {
        settings.acceleration = enabled;
        return NetworkResult::ok;
    }) == NetworkResult::ok;
}

bool set_auto_compatibility(bool enabled) {
    return update_network_options([enabled](auto& settings) {
        settings.autoCompatibility = enabled;
        return NetworkResult::ok;
    }) == NetworkResult::ok;
}

bool set_dpi_protection(bool enabled) {
    return update_network_options([enabled](auto& settings) {
        settings.dpiProtection = enabled;
        return NetworkResult::ok;
    }) == NetworkResult::ok;
}

bool set_adblock_detection_guard(bool enabled) {
    return update_network_options([enabled](auto& settings) {
        settings.defuseDetectors = enabled;
        return NetworkResult::ok;
    }) == NetworkResult::ok;
}

bool set_default_allowed_sites(bool enabled) {
    return update_network_options([enabled](auto& settings) {
        settings.defaultAllowedSites = enabled;
        return NetworkResult::ok;
    }) == NetworkResult::ok;
}

NetworkResult set_domain_inspection(std::string_view domain, bool enabled) {
    const auto host = normalize_host(domain);
    if (!valid_hostname(host) || host.find('.') == host.npos) return NetworkResult::invalid;
    return update_network_options([&](auto& settings) {
        auto& domains = settings.inspectedDomains;
        const auto entry = std::ranges::find(domains, host);
        if (!enabled) {
            if (entry != domains.end()) domains.erase(entry);
        } else if (entry == domains.end()) {
            if (domains.size() >= maxInspectedDomains) return NetworkResult::limit;
            domains.push_back(host);
        }
        return NetworkResult::ok;
    });
}

NetworkResult change_app_inspection_exception(std::string_view value, std::wstring_view path, bool enabled) {
    const auto host = normalize_host(value);
    const auto executable = app_exception_path(path);
    if (!executable || !valid_app_exception_host(host)) return NetworkResult::invalid;
    return update_network_options([&](auto& settings) {
        auto& rules = settings.appInspectionExceptions;
        const auto entry = std::ranges::find_if(rules, [&](const auto& rule) {
            return rule.host == host && same_path(rule.executable, *executable);
        });
        if (!enabled) {
            if (entry != rules.end()) rules.erase(entry);
        } else if (entry == rules.end()) {
            if (rules.size() >= maxAppExceptions) return NetworkResult::limit;
            rules.push_back({host, *executable});
        }
        return NetworkResult::ok;
    });
}

NetworkResult change_request_inspection_exception(std::string_view url, bool enabled) {
    const auto rule = request_inspection_exception(url);
    if (!rule) return NetworkResult::invalid;
    return update_network_options([&](auto& settings) {
        auto& rules = settings.requestInspectionExceptions;
        const auto entry = std::ranges::find(rules, *rule);
        if (!enabled) {
            if (entry != rules.end()) rules.erase(entry);
        } else if (entry == rules.end()) {
            if (rules.size() >= maxRequestExceptions) return NetworkResult::limit;
            rules.push_back(*rule);
        }
        return NetworkResult::ok;
    });
}

} // namespace fw3::guard
