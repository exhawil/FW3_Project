#pragma once

#include "network_settings.hpp"
#include "network_filter.hpp"

#include <filesystem>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <windows.h>

namespace fw3::guard {

struct PathRule {
    std::string host;
    std::string pathPrefix;
    auto operator<=>(const PathRule&) const = default;
};

struct RuleOrigin {
    char kind;
    std::string key;
    unsigned source;
    auto operator<=>(const RuleOrigin&) const = default;
};

struct ScopedElementRule {
    std::string text, selector;
    std::vector<std::string> sites, excludedSites;
    bool allow = false;
    auto operator<=>(const ScopedElementRule&) const = default;
};

struct DownloadedRules {
    std::vector<std::string> blockedHosts;
    std::vector<std::string> allowedHosts;
    std::vector<PathRule> blockedPaths;
    std::vector<PathRule> allowedPaths;
    std::vector<PathRule> hiddenElements;
    std::vector<PathRule> shownElements;
    std::vector<std::string> dangerHosts;
    std::vector<PathRule> dangerUrls;
    std::vector<RuleOrigin> origins;
    std::vector<std::string> sourceNames;
    std::vector<NetworkRule> networkRules;
    NetworkTokenIndex networkTokens;
    std::vector<ScopedElementRule> scopedElements;
    std::vector<std::string> scopedHostExceptions;
    bool globalNetworkExceptions = false;
    bool operator==(const DownloadedRules&) const = default;
};

struct RuleCache {
    std::shared_ptr<const DownloadedRules> rules;
    std::chrono::milliseconds freshFor{0};
};

// Compile publisher rules as data. Unsupported filter actions are never evaluated.
void import_filter_feed(std::string_view feed, DownloadedRules& rules, unsigned source = unsigned(-1));
void import_threat_feed(std::string_view feed, DownloadedRules& rules);
void sort_filter_rules(DownloadedRules& rules);
[[nodiscard]] RuleCache read_filter_cache();
[[nodiscard]] bool update_filter_cache(HANDLE stop = nullptr);
[[nodiscard]] NetworkResult change_filter_subscriptions(NetworkList list, NetworkChange change, std::string_view value = {});

} // namespace fw3::guard
