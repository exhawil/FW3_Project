#pragma once

#include "network_settings.hpp"
#include "network_filter.hpp"

#include <filesystem>
#include <algorithm>
#include <tuple>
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

// Store source labels once. Keys share a byte arena instead of one allocation per rule.
class OriginIndex {
    struct Entry {
        std::uint32_t offset;
        std::uint16_t length;
        char kind;
        std::uint8_t source;
        bool operator==(const Entry&) const = default;
    };
    static_assert(sizeof(Entry)==8);
    std::string bytes;
    std::vector<Entry> rows;
    std::string_view key(Entry e) const {return std::string_view(bytes).substr(e.offset,e.length);}
    auto order(Entry e) const {return std::tuple{e.kind,key(e),unsigned(e.source)};}
public:
    OriginIndex()=default;
    void reserve(std::size_t count,std::size_t length) {
        rows.reserve(count);
        bytes.reserve(length);
    }
    OriginIndex(std::initializer_list<RuleOrigin> entries) {
        for (const auto& e:entries) add(e.kind,e.key,e.source);
    }
    void add(char kind,std::string_view value,unsigned source) {
        if (value.size()>65535 || source>255 || bytes.size()>UINT32_MAX-value.size()) return;
        rows.push_back({static_cast<std::uint32_t>(bytes.size()),static_cast<std::uint16_t>(value.size()),kind,
                        static_cast<std::uint8_t>(source)});
        bytes.append(value);
    }
    void finalize() {
        auto less=[&](Entry a,Entry b){return order(a)<order(b);};
        if (!std::is_sorted(rows.begin(),rows.end(),less)) std::sort(rows.begin(),rows.end(),less);
        rows.erase(std::unique(rows.begin(),rows.end(),[&](Entry a,Entry b){return order(a)==order(b);}),rows.end());
        rows.shrink_to_fit();
        bytes.shrink_to_fit();
    }
    unsigned find(char kind,std::string_view value) const {
        auto it=std::lower_bound(rows.begin(),rows.end(),std::tuple{kind,value,0u},
            [&](Entry row,const auto& query){return order(row)<query;});
        return it!=rows.end() && it->kind==kind && key(*it)==value?it->source:unsigned(-1);
    }
    void each(auto emit) const {
        for (auto row:rows) emit(row.kind,key(row),unsigned(row.source));
    }
    bool operator==(const OriginIndex& other) const {
        if (rows.size()!=other.rows.size()) return false;
        if (rows==other.rows && bytes==other.bytes) return true;
        return std::equal(rows.begin(),rows.end(),other.rows.begin(),
            [&](Entry a,Entry b){return order(a)==other.order(b);});
    }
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
    OriginIndex origins;
    std::vector<std::string> sourceNames;
    std::vector<NetworkRule> networkRules;
    std::vector<std::string> disabledFilters;
    NetworkTokenIndex networkTokens;
    std::vector<ScopedElementRule> scopedElements;
    std::vector<std::string> scopedHostExceptions;
    bool globalNetworkExceptions = false;
    bool operator==(const DownloadedRules&) const = default;
};

struct FilterSummary {
    std::size_t hosts{}, elements{}, threats{};
    bool fresh{};
};
[[nodiscard]] FilterSummary filter_summary();

struct RuleCache {
    std::shared_ptr<const DownloadedRules> rules;
    std::chrono::milliseconds freshFor{0};
};

// Compile publisher rules as data. Unsupported filter actions are never evaluated.
void import_filter_feed(std::string_view feed, DownloadedRules& rules, unsigned source = unsigned(-1));
void import_threat_feed(std::string_view feed, DownloadedRules& rules);
void sort_filter_rules(DownloadedRules& rules);
[[nodiscard]] RuleCache read_filter_cache();
[[nodiscard]] RuleCache read_filter_file(const std::filesystem::path& path);
[[nodiscard]] bool update_filter_cache(HANDLE stop = nullptr);
[[nodiscard]] NetworkResult change_filter_subscriptions(NetworkList list, NetworkChange change, std::string_view value = {});

} // namespace fw3::guard
