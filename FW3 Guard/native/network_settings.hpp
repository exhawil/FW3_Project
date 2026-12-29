#pragma once
#include "youtube_options.hpp"

#include "inspection_exception.hpp"
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fw3::guard {

inline constexpr std::string_view cloudflareEndpoint = "https://cloudflare-dns.com/dns-query";

struct HttpsEndpoint {
    std::wstring host;
    std::wstring path;
    std::uint16_t port;
};

enum class AppMode { standard, domains, bypass, blocked };
struct AppPolicy {
    std::wstring executable;
    AppMode mode{};
    bool operator==(const AppPolicy&) const = default;
};
inline std::string_view app_mode_name(AppMode m) {
    switch (m) {
        case AppMode::domains: return "domains";
        case AppMode::bypass: return "bypass";
        case AppMode::blocked: return "blocked";
        default: return "standard";
    }
}
AppMode app_mode(std::span<const AppPolicy> apps, std::wstring_view executable);
struct NetworkSettings {
    std::vector<std::string> filters;
    std::vector<std::string> threats;
    std::vector<std::string> resolvers;
    std::string activeResolver;
    bool defuseDetectors = false;
    bool defaultAllowedSites = true;
    std::vector<std::string> inspectedDomains;
    std::vector<AppInspectionException> appInspectionExceptions;
    std::vector<RequestInspectionException> requestInspectionExceptions;
    bool dpiProtection = false;
    bool acceleration = true;
    bool tlsPreparation = true;
    bool autoCompatibility = true;
    YouTubeOptions youtube;
    std::vector<AppPolicy> apps;
    std::string backupResolver;
    unsigned activity{};
    bool telemetry{};
    std::map<std::string,int> votes;
};

struct FilterPreset {
    std::string_view title;
    std::string_view url;
    std::wstring_view description;
};

enum class NetworkList { filters, threats, dns };
enum class NetworkChange { add, remove, select, reset };
enum class NetworkResult { ok, invalid, duplicate, missing, limit, saveFailed, unreachable, tooLarge, cacheFailed };

[[nodiscard]] std::optional<HttpsEndpoint> parse_https_endpoint(std::string_view url);
[[nodiscard]] NetworkSettings default_network_settings();
[[nodiscard]] NetworkSettings read_network_settings();
[[nodiscard]] NetworkResult change_network_settings(NetworkList list, NetworkChange change, std::string_view value = {},
    const std::function<NetworkResult(const NetworkSettings&)>& verifyFilters = {});
[[nodiscard]] std::string_view endpoint_label(std::string_view url);
[[nodiscard]] std::span<const FilterPreset> filter_catalog();
[[nodiscard]] std::span<const FilterPreset> threat_catalog();
enum class YouTubeSetting { ads, hideShorts };
[[nodiscard]] bool set_youtube_option(YouTubeSetting option, bool enabled);
[[nodiscard]] NetworkResult save_app_mode(std::wstring_view path, AppMode mode);
[[nodiscard]] bool set_acceleration(bool enabled);
bool vote_on_pair(std::string key,int choice);
bool set_activity(unsigned mode);
bool set_telemetry(bool enabled);
bool set_backup_resolver(std::string_view url);
bool set_tls_preparation(bool enabled);
[[nodiscard]] bool set_auto_compatibility(bool enabled);
[[nodiscard]] bool set_dpi_protection(bool enabled);
[[nodiscard]] bool set_adblock_detection_guard(bool enabled);
[[nodiscard]] bool set_default_allowed_sites(bool enabled);
[[nodiscard]] NetworkResult set_domain_inspection(std::string_view domain, bool enabled);
[[nodiscard]] NetworkResult change_app_inspection_exception(std::string_view host, std::wstring_view executable, bool enabled);
[[nodiscard]] NetworkResult change_request_inspection_exception(std::string_view url, bool enabled);

} // namespace fw3::guard
