#include "filter_policy.hpp"
#include "default_allowed_sites.hpp"
#include "direct_downloads.hpp"
#include "host_name.hpp"

#include <windows.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <ranges>
#include <stdexcept>
#include <utility>
#include <set>

namespace fw3::guard {
namespace {

constexpr std::array<std::string_view, 11> advertisingHosts{
    "doubleclick.net", "googleadservices.com", "googlesyndication.com",
    "google-analytics.com", "adsrvr.org", "scorecardresearch.com",
    "nam.veta.naver.com", "siape.veta.naver.com", "gfp.veta.naver.com",
    "tivan.naver.com", "gfd-phinf.pstatic.net"
};
constexpr std::array<std::string_view, 4> youtubeAssetHosts{
    "i.ytimg.com", "s.ytimg.com", "yt3.ggpht.com", "yt3.googleusercontent.com"
};

constexpr auto defaultAllowedDomains = [] {
    std::array<std::string_view, std::size(defaultAllowedSites)> domains;
    std::ranges::transform(defaultAllowedSites, domains.begin(), &DefaultAllowedSite::domain);
    std::ranges::sort(domains);
    return domains;
}();
static_assert(std::ranges::adjacent_find(defaultAllowedDomains) == defaultAllowedDomains.end());

// Precompute conflicts when regenerating the PAC. Never enumerate subscriptions per request.
constexpr auto downloadRoots = [] {
    std::array<std::string_view, std::size(downloadHosts)+std::size(downloadDomains)> hosts;
    auto next=std::ranges::copy(downloadHosts,hosts.begin()).out;
    std::ranges::copy(downloadDomains,next);
    std::ranges::sort(hosts);
    return hosts;
}();
static_assert(std::ranges::adjacent_find(downloadRoots)==downloadRoots.end());

// Encode sorted, reversed domains using common prefixes and a small literal
// dictionary. PAC has no third-party dependencies or downloaded executable code.
constexpr std::string_view symbols = "!#$%&()*+,/:;<=>?@[]^_{|}~";
constexpr std::array<std::string_view, 26> dictionary{
    "da", "et", "ra", "re", "tn", "an", "la", "no", "it", "se", "oc", "ni", "ri",
    "ts", "su", "le", "el", "ed", "na", "ai", "am", "as", "er", "ne", "or", "ve"
};
static_assert(symbols.size() == dictionary.size());

bool path_matches(std::string_view path, std::string_view prefix) {
    return path.starts_with(prefix) &&
        (path.size() == prefix.size() || prefix.ends_with('/') || path[prefix.size()] == '/');
}

bool domain_list_matches(std::string_view name, const auto& domains) {
    while (!name.empty()) {
        if (std::ranges::binary_search(domains, name, std::less<>{})) return true;
        const auto dot = name.find('.');
        if (dot == name.npos) break;
        name.remove_prefix(dot + 1);
    }
    return false;
}

bool has_threat_url(std::string_view name, const std::shared_ptr<const DownloadedRules>& rules) {
    return rules && std::ranges::binary_search(rules->dangerUrls, name, std::less<>{}, &PathRule::host);
}

bool can_skip_youtube_asset_inspection(std::string_view host, const std::shared_ptr<const DownloadedRules>& rules) {
    if (std::ranges::find(youtubeAssetHosts, host) == youtubeAssetHosts.end()) return false;
    if (!rules) return true;
    if (has_threat_url(host, rules) || domain_list_matches(host, rules->blockedHosts)) return false;
    for (auto domain = host;;) {
        if (std::ranges::binary_search(rules->blockedPaths, domain, std::less<>{}, &PathRule::host)) return false;
        const auto dot = domain.find('.');
        if (dot == domain.npos) break;
        domain.remove_prefix(dot + 1);
    }
    return std::ranges::none_of(rules->networkRules, [host](const auto& rule) {
        return !rule.allow && (domain_matches(host, rule.key) ||
            rule.pattern.find(host) != std::string::npos ||
            std::ranges::any_of(rule.destinations, [host](const auto& domain) { return domain_matches(host, domain); }));
    });
}

bool supports_inspection(std::string_view name) {
    return valid_hostname(name) && name.find('.') != name.npos && !name.ends_with(".local") &&
        !name.ends_with(".localhost") && !name.ends_with(".home.arpa") &&
        name.find_first_not_of("0123456789.") != name.npos;
}

const PathRule* first_path_match(std::string_view host, std::string_view path, const std::vector<PathRule>& rules) {
    if (rules.empty()) return nullptr;
    const PathRule* first = nullptr;
    for (;;) {
        auto rule = std::ranges::lower_bound(rules, host, std::less<>{}, &PathRule::host);
        for (; rule != rules.end() && rule->host == host; ++rule) {
            if (path.starts_with(rule->pathPrefix)) {
                if (!first || *rule < *first) first = &*rule;
                break;
            }
        }
        const auto dot = host.find('.');
        if (dot == host.npos) return first;
        host.remove_prefix(dot + 1);
    }
}

std::string_view domain_rule(std::string_view name, const std::vector<std::string>& domains) {
    for (;;) {
        if (std::ranges::binary_search(domains, name, std::less<>{})) return name;
        const auto dot = name.find('.');
        if (dot == name.npos) return {};
        name.remove_prefix(dot + 1);
    }
}

std::string_view source_for(const DownloadedRules& rules, char kind, std::string key, std::string_view fallback) {
    const auto source=rules.origins.find(kind,key);
    if (source<rules.sourceNames.size()) return rules.sourceNames[source];
    return fallback;
}

std::string encode_domains(const auto& hosts) {
    std::vector<std::string> reversed;
    reversed.reserve(hosts.size());
    for (const auto& host : hosts) reversed.emplace_back(host.rbegin(), host.rend());
    std::ranges::sort(reversed);
    std::string data;
    std::string_view previous;
    for (const auto& domain : reversed) {
        std::size_t common = 0;
        while (common < 50 && common < previous.size() && common < domain.size() &&
               previous[common] == domain[common]) ++common;
        if (common >= 25) {
            data += 'Z';
            data += static_cast<char>('A' + common - 25);
        } else {
            data += static_cast<char>('A' + common);
        }
        for (std::size_t index = common; index < domain.size();) {
            const auto pair = std::string_view(domain).substr(index, 2);
            const auto token = std::ranges::find(dictionary, pair);
            if (token == dictionary.end()) {
                data += domain[index++];
            } else {
                data += symbols[static_cast<std::size_t>(token - dictionary.begin())];
                index += 2;
            }
        }
        previous = domain;
    }
    return data;
}

void write_pac_dictionary(std::string& script) {
    script += "var fw3Tokens = {";
    for (std::size_t index = 0; index < dictionary.size(); ++index) {
        if (index) script += ',';
        script += '\'';
        script += symbols[index];
        script += "':'";
        script += dictionary[index];
        script += '\'';
    }
    script += "};\n"
        "function fw3Decode(data) {\n"
        "  var result = [], previous = '', record = /([A-Y]|Z[A-Z])([^A-Z]*)/g, match;\n"
        "  while ((match = record.exec(data))) {\n"
        "    var length = match[1].length === 1 ? match[1].charCodeAt(0) - 65 : match[1].charCodeAt(1) - 40;\n"
        "    previous = previous.slice(0, length) + match[2].replace(/[^a-z0-9.-]/g, function(c) { return fw3Tokens[c]; });\n"
        "    result.push(previous);\n"
        "  }\n"
        "  return result;\n"
        "}\n"
        "function fw3Matches(domains, reversed, exact) {\n"
        "  var end = reversed.length;\n"
        "  while (end > 0) {\n"
        "    var value = reversed.slice(0, end), left = 0, right = domains.length;\n"
        "    while (left < right) {\n"
        "      var mid = (left + right) >>> 1;\n"
        "      if (domains[mid] < value) left = mid + 1; else right = mid;\n"
        "    }\n"
        "    if (domains[left] === value) return true;\n"
        "    if (exact) return false;\n"
        "    end = reversed.lastIndexOf('.', end - 1);\n"
        "  }\n"
        "  return false;\n"
        "}\n";
}

bool write_download_routes(std::string& script, const DownloadedRules* rules,
                           const std::vector<std::string>& inspected) {
    script += "var fw3Downloads = {";
    for (const auto host : downloadRoots) script += "'" + std::string(host) + "':1,";
    script.back()='}';
    script += ";\nfunction fw3Download(host) {\n  return fw3Downloads[host] === 1";
    for (const auto domain : downloadDomains)
        script += " || dnsDomainIs(host, '." + std::string(domain) + "')";
    script += ";\n}\n";
    std::set<std::string_view> conflicts;
    const auto consider = [&](std::string_view name) {
        if (name.empty() || name.front()=='!') return;
        if (std::ranges::binary_search(downloadRoots,name) ||
            std::ranges::any_of(downloadDomains,[&](auto root){return domain_matches(name,root);}))
            conflicts.insert(name);
    };
    // A parent rule can also cover an exact host, e.g. a rule on epicgames.com.
    for (const auto root : downloadRoots) {
        if (std::ranges::any_of(inspected,[&](const auto& name){return domain_matches(root,name);}) ||
            (rules && domain_list_matches(root,rules->blockedHosts))) conflicts.insert(root);
    }
    for (const auto& name : inspected) consider(name);
    if (rules) {
        for (const auto& host : rules->blockedHosts) {
            if (std::ranges::any_of(downloadDomains,[&](auto root){return domain_matches(host,root);}))
                conflicts.insert(host);
        }
        // A generic path filter for a parent (e.g. nvidia.com/api/client-logger)
        // is not a host block. Keep paths specifically targeting a download endpoint.
        for (const auto& rule : rules->dangerUrls) consider(rule.host);
        for (const auto& rule : rules->blockedPaths) consider(rule.host);
        for (const auto& rule : rules->networkRules) {
            if (rule.allow) continue;
            consider(rule.key);
            for (const auto& host : rule.destinations) consider(host);
        }
    }
    if (conflicts.empty()) return false;
    script += "var fw3DownloadInspect = fw3Decode('" + encode_domains(conflicts) + "');\n";
    return true;
}

void write_pac_block_candidates(std::string& script, const std::vector<std::string>& hosts) {
    // The PAC only decides which connections to send to Guard. A positive hint
    // must be checked against the full rules before blocking a connection.
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    constexpr std::size_t bitsPerCharacter = 6;
    constexpr std::size_t bitsPerHost = 12;
    constexpr std::size_t maxCharacters = maxPacBytes / 2;
    constexpr unsigned probes = 7;
    const auto characters = std::min(hosts.size(), maxCharacters / 2) * (bitsPerHost / bitsPerCharacter);
    const auto bitCount = static_cast<std::uint32_t>(characters * bitsPerCharacter);
    std::vector<std::uint8_t> bitmap(characters);
    for (const auto& host : hosts) {
        std::uint32_t first = 5381, second = 2166136261u;
        for (const unsigned char ch : std::views::reverse(host)) {
            first = first * 33u ^ ch;
            second = second * 65599u + ch;
        }
        second |= 1u;
        for (unsigned probe = 0; probe < probes; ++probe, first += second) {
            const auto bit = first % bitCount;
            bitmap[bit / bitsPerCharacter] |= static_cast<std::uint8_t>(1u << (bit % bitsPerCharacter));
        }
    }
    script += "var fw3CandidateBits = '";
    for (const auto value : bitmap) script += alphabet[value];
    script += "';\nvar fw3Alphabet = '";
    script += alphabet;
    script += "';\n"
        "function fw3MayBlock(reversed) {\n"
        "  var first = 5381, second = 2166136261, size = fw3CandidateBits.length * 6;\n"
        "  for (var index = 0; index < reversed.length; ++index) {\n"
        "    var ch = reversed.charCodeAt(index);\n"
        "    first = ((first * 33) ^ ch) >>> 0;\n"
        "    second = (second * 65599 + ch) >>> 0;\n"
        "    if (index + 1 < reversed.length && reversed.charAt(index + 1) !== '.') continue;\n"
        "    var probeHash = first, step = second | 1, probe = 0;\n"
        "    for (; probe < 7; ++probe, probeHash = (probeHash + step) >>> 0) {\n"
        "      var bit = probeHash % size;\n"
        "      if (!(fw3Alphabet.indexOf(fw3CandidateBits.charAt(Math.floor(bit / 6))) & (1 << (bit % 6)))) break;\n"
        "    }\n"
        "    if (probe === 7) return true;\n"
        "  }\n"
        "  return false;\n"
        "}\n";
}

} // namespace

std::span<const DefaultAllowedSite> default_allowed_sites() { return defaultAllowedSites; }

FilterPolicy::FilterPolicy(std::vector<std::string> allowedHosts, std::vector<PathRule> pathRules,
                           bool enabled, std::shared_ptr<const DownloadedRules> downloaded, bool inspectAll)
    : allowedHosts_(std::move(allowedHosts)), pathRules_(std::move(pathRules)), enabled_(enabled),
      downloaded_(std::move(downloaded)), inspectAll_(inspectAll) {
    for (auto& host : allowedHosts_) {
        host = normalize_host(host);
        if (!valid_hostname(host)) throw std::invalid_argument("Invalid allowed host");
    }
    for (auto& rule : pathRules_) {
        rule.host = normalize_host(rule.host);
        if (!valid_hostname(rule.host) || (!rule.pathPrefix.empty() && !rule.pathPrefix.starts_with('/')) ||
            rule.pathPrefix.find_first_of("?# \t\r\n") != std::string::npos) {
            throw std::invalid_argument("Invalid HTTPS path rule");
        }
    }
}

FilterPolicy FilterPolicy::with_downloaded(std::shared_ptr<const DownloadedRules> rules) const {
    auto copy = *this;
    copy.downloaded_ = std::move(rules);
    return copy;
}

FilterPolicy FilterPolicy::with_quick_exceptions(std::vector<std::string> hosts) const {
    auto copy = *this;
    copy.quickHosts_ = std::move(hosts);
    return copy;
}

FilterPolicy FilterPolicy::with_default_allowed_sites(bool enabled) const {
    auto copy = *this;
    copy.defaultAllowedSites_ = enabled;
    return copy;
}

FilterPolicy FilterPolicy::with_inspected_domains(std::vector<std::string> domains) const {
    std::erase_if(domains, [](const auto& domain) { return !valid_hostname(domain); });
    auto copy = *this;
    copy.inspectedDomains_ = std::move(domains);
    return copy;
}

FilterPolicy FilterPolicy::with_app_inspection_exceptions(std::vector<AppInspectionException> exceptions) const {
    auto copy = *this;
    copy.appInspectionExceptions_ = std::move(exceptions);
    return copy;
}

FilterPolicy FilterPolicy::with_request_inspection_exceptions(std::vector<RequestInspectionException> exceptions) const {
    auto copy = *this;
    copy.requestInspectionExceptions_ = std::move(exceptions);
    return copy;
}

bool FilterPolicy::permits_temporary_tunnel(std::string_view host) const {
    const auto name = normalize_host(host);
    if (!supports_inspection(name) || connect_action(name) != ConnectAction::inspect ||
        has_threat_url(name, downloaded_) ||
        (downloaded_ && domain_list_matches(name, downloaded_->blockedHosts))) return false;
    return std::ranges::none_of(pathRules_, [&](const auto& rule) { return rule.host == name; }) &&
           std::ranges::none_of(inspectedDomains_, [&](const auto& domain) { return domain_matches(name, domain); });
}

bool FilterPolicy::has_app_inspection_exception(std::string_view host) const {
    if (appInspectionExceptions_.empty()) return false;
    const auto name = normalize_host(host);
    return std::ranges::any_of(appInspectionExceptions_, [&](const auto& rule) {
        return site_exception_matches(name, rule.host);
    }) && !has_threat_url(name, downloaded_) && !std::ranges::any_of(pathRules_, [&](const auto& rule) {
        return rule.host == name && !rule.pathPrefix.empty();
    });
}

bool FilterPolicy::skips_inspection_for_app(std::string_view host, std::wstring_view executable) const {
    if (executable.empty() || appInspectionExceptions_.empty()) return false;
    const auto name = normalize_host(host);
    return std::ranges::any_of(appInspectionExceptions_, [&](const auto& rule) {
        return site_exception_matches(name, rule.host) &&
            CompareStringOrdinal(executable.data(), static_cast<int>(executable.size()), rule.executable.data(),
                                 static_cast<int>(rule.executable.size()), TRUE) == CSTR_EQUAL;
    }) && !has_threat_url(name, downloaded_) && !std::ranges::any_of(pathRules_, [&](const auto& rule) {
        return rule.host == name && !rule.pathPrefix.empty();
    });
}

ConnectAction FilterPolicy::app_action(std::string_view host,AppMode mode,bool secure) const {
    const auto normal=connect_action(host);
    if (mode==AppMode::standard) return normal;
    if (mode==AppMode::blocked) return ConnectAction::block;
    if (normal==ConnectAction::block) {
        if (mode==AppMode::domains || host_block(host).reason==BlockReason::threatHost) return normal;
        // Never discard a threat URL just because its host also advertises.
        if (has_threat_url(host,downloaded_)) return normal;
        return ConnectAction::tunnel;
    }
    if (normal!=ConnectAction::inspect || (!secure && mode==AppMode::domains)) return normal;
    if (has_threat_url(host,downloaded_) ||
        std::ranges::any_of(pathRules_,[&](const auto& r){return r.host==host && !r.pathPrefix.empty();}) ||
        std::ranges::any_of(inspectedDomains_,[&](const auto& d){return domain_matches(host,d);})) return normal;
    if (mode==AppMode::domains && downloaded_ && domain_list_matches(host,downloaded_->blockedHosts))
        return normal;
    return ConnectAction::tunnel;
}

ConnectAction FilterPolicy::connect_action(std::string_view host) const {
    if (!enabled_) return ConnectAction::tunnel;
    const auto name = normalize_host(host);
    if (std::ranges::any_of(quickHosts_, [&](const auto& exception) { return site_exception_matches(name, exception); })) {
        return ConnectAction::tunnel;
    }
    if (std::ranges::any_of(allowedHosts_, [&](const auto& allowed) {
        return domain_matches(name, allowed);
    })) return ConnectAction::tunnel;
    if (downloaded_ && domain_list_matches(name, downloaded_->dangerHosts)) return ConnectAction::block;
    if (std::ranges::any_of(advertisingHosts, [&](const auto domain) {
        return domain_matches(name, domain);
    })) return ConnectAction::block;
    if (std::ranges::any_of(pathRules_, [&](const auto& rule) {
        return rule.host == name;
    })) return ConnectAction::inspect;
    if (downloaded_ && domain_list_matches(name, downloaded_->blockedHosts) &&
        !domain_list_matches(name, downloaded_->allowedHosts)) {
        const bool evaluateException = inspectAll_ && supports_inspection(name) &&
            !domain_matches(name, "googlevideo.com") && (downloaded_->globalNetworkExceptions ||
                domain_list_matches(name, downloaded_->scopedHostExceptions) ||
                std::ranges::any_of(requestInspectionExceptions_, [&](const auto& rule) { return rule.host == name; }));
        return evaluateException ? ConnectAction::inspect : ConnectAction::block;
    }
    if (domain_matches(name, "googlevideo.com")) return ConnectAction::tunnel;
    if (inspectAll_ && supports_inspection(name)) {
        if (can_skip_youtube_asset_inspection(name, downloaded_) &&
            std::ranges::none_of(inspectedDomains_, [&](const auto& domain) { return domain_matches(name, domain); }))
            return ConnectAction::tunnel;
        if (defaultAllowedSites_ && domain_list_matches(name, defaultAllowedDomains) &&
            !std::ranges::any_of(inspectedDomains_, [&](const auto& domain) { return domain_matches(name, domain); }) &&
            !has_threat_url(name, downloaded_)) return ConnectAction::tunnel;
        return ConnectAction::inspect;
    }
    return ConnectAction::tunnel;
}

BlockDecision FilterPolicy::host_block(std::string_view host) const {
    if (connect_action(host) != ConnectAction::block) return {};
    const auto name = normalize_host(host);
    if (downloaded_) {
        if (const auto rule = domain_rule(name, downloaded_->dangerHosts); !rule.empty()) {
            return {BlockReason::threatHost, source_for(*downloaded_, 'D', std::string(rule), "Threat subscriptions"),
                    "||" + std::string(rule) + "^"};
        }
    }
    if (const auto rule = std::ranges::find_if(advertisingHosts, [&](auto host) { return domain_matches(name, host); });
        rule != advertisingHosts.end()) {
        return {BlockReason::builtIn, "FW3 Guard", "||" + std::string(*rule) + "^"};
    }
    if (downloaded_) {
        if (const auto rule = domain_rule(name, downloaded_->blockedHosts); !rule.empty()) {
            return {BlockReason::subscription, source_for(*downloaded_, 'B', std::string(rule), "Filter subscriptions"),
                    "||" + std::string(rule) + "^"};
        }
    }
    return {};
}

std::string FilterPolicy::element_style(std::string_view host) const {
    if (connect_action(host) != ConnectAction::inspect) return {};
    const auto name = normalize_host(host);
    const bool youtube = name == "www.youtube.com" || name == "m.youtube.com" ||
                         name == "youtube.com" || name == "www.youtube-nocookie.com";
    if (!downloaded_ && !youtube) return {};
    static const DownloadedRules emptyRules{};
    const auto& rules = downloaded_ ? *downloaded_ : emptyRules;
    std::set<std::string_view> included, excluded;
    const auto collect = [&](const auto& filters, auto& result, bool generic, bool specific) {
        const auto add = [&](std::string_view domain) {
            auto rule = std::ranges::lower_bound(filters, domain, std::less<>{}, &PathRule::host);
            while (rule != filters.end() && rule->host == domain) result.insert((rule++)->pathPrefix);
        };
        if (generic) add({});
        if (!specific) return;
        auto suffix = std::string_view(name);
        for (;;) {
            add(suffix);
            const auto dot = suffix.find('.');
            if (dot == suffix.npos) break;
            suffix.remove_prefix(dot + 1);
        }
    };
    collect(rules.shownElements, excluded, true, true);
    if (excluded.contains("!all")) return {};
    collect(rules.hiddenElements, included, false, !excluded.contains("!specific"));
    const auto same_site = [&](const auto& host) { return domain_matches(name, host); };
    if (youtube && youtube_.hideShorts) included.insert(shortsSelectors);
    if (youtube && youtube_.ads && !excluded.contains("!specific")) {
        included.insert({".ytp-timely-shelf-overlay", ".ytp-featured-product",
                         "yt-shopping-timely-shelf-content-view-model", "#movie_player #shopping-timely-shelf"});
    }
    for (const auto& rule : rules.scopedElements) {
        if (std::ranges::any_of(rule.excludedSites, same_site) ||
            (!rule.sites.empty() && !std::ranges::any_of(rule.sites, same_site))) continue;
        if (rule.allow) excluded.insert(rule.selector);
        else if (!excluded.contains(rule.sites.empty() ? "!generic" : "!specific")) included.insert(rule.selector);
    }
    std::string style;
    unsigned batch = 0;
    const auto append = [&](std::string_view selector) {
        if (excluded.contains(selector)) return;
        style += batch ? ",\n" : ":is(";
        style += selector;
        if (++batch == 64) {
            style += "){display:none!important}\n";
            batch = 0;
        }
    };
    // The empty-host range is already sorted and unique. Merge it directly instead of
    // allocating a tree node per generic selector for each document.
    auto specific = included.begin();
    if (!excluded.contains("!generic")) {
        for (const auto& rule : rules.hiddenElements) {
            if (!rule.host.empty()) break;
            const std::string_view selector = rule.pathPrefix;
            while (specific != included.end() && *specific < selector) append(*specific++);
            if (specific != included.end() && *specific == selector) ++specific;
            append(selector);
        }
    }
    while (specific != included.end()) append(*specific++);
    if (batch) style += "){display:none!important}\n";
    return style;
}

bool FilterPolicy::block_path(std::string_view host, std::string_view requestTarget) const {
    return static_cast<bool>(path_block(host, requestTarget));
}

BlockDecision FilterPolicy::path_block(std::string_view host, std::string_view requestTarget, bool secure) const {
    return request_decision(host, requestTarget, secure, {}).block;
}

RequestDecision FilterPolicy::request_decision(std::string_view host, std::string_view requestTarget, bool secure,
                                               const RequestContext& context) const {
    if (!webCache.active() || !downloaded_ || context.method!="GET" || requestTarget.size()>2048 ||
        host.size()>255 || context.initiator.size()>255 || requestTarget.find('?')!=requestTarget.npos)
        return evaluate(host,requestTarget,secure,context);
    std::string material;
    material.reserve(8+host.size()+requestTarget.size()+context.initiator.size());
    material.push_back(static_cast<char>(secure));
    material.push_back(static_cast<char>(context.party));
    const auto resource=static_cast<std::uint16_t>(context.resource);
    material.append(reinterpret_cast<const char*>(&resource),sizeof(resource));
    material.push_back(static_cast<char>(host.size()));
    material.push_back(static_cast<char>(context.initiator.size()));
    material.append(host).append(context.initiator).append(requestTarget);
    const auto key=fingerprint(material);
    if (key.empty()) return evaluate(host,requestTarget,secure,context);
    {
        std::lock_guard lock(memo_.mutex);
        memo_.check_epoch();
        if (auto it=memo_.decisions.find(key);it!=memo_.decisions.end()) {
            ++decisionHits;
            return it->second;
        }
    }
    auto result=evaluate(host,requestTarget,secure,context);
    if (result.rule.size()+result.block.rule.size()<=512) {
        std::lock_guard lock(memo_.mutex);
        if (memo_.decisions.size()>=2048) memo_.decisions.erase(memo_.decisions.begin());
        memo_.decisions.emplace(key,result);
    }
    return result;
}

RequestDecision FilterPolicy::evaluate(std::string_view host,std::string_view requestTarget,bool secure,
                                       const RequestContext& context) const {
    if (!requestTarget.starts_with('/') || connect_action(host) != ConnectAction::inspect) return {};
    const auto name = normalize_host(host);
    const auto path = requestTarget.substr(0, requestTarget.find('?'));
    if (downloaded_ && !downloaded_->dangerUrls.empty() &&
        std::ranges::binary_search(downloaded_->dangerUrls, PathRule{name, std::string(requestTarget)})) {
        return {{BlockReason::threatUrl, source_for(*downloaded_, 'T', name + ' ' + std::string(requestTarget), "Threat subscriptions"),
                 name + std::string(path)}};
    }
    if (const auto rule = std::ranges::find_if(pathRules_, [&](const auto& rule) {
        return rule.host == name && !rule.pathPrefix.empty() && path_matches(path, rule.pathPrefix);
    }); rule != pathRules_.end()) return {{BlockReason::userPath, "Site settings", rule->host + rule->pathPrefix}};
    if (const auto rule = std::ranges::find_if(requestInspectionExceptions_, [&](const auto& rule) {
        return rule.secure == secure && rule.host == name && rule.target == path;
    }); rule != requestInspectionExceptions_.end()) return {{}, "Site settings", inspection_request_url(*rule)};
    if (!downloaded_) return {};
    const auto match = match_network_rules(downloaded_->networkRules, name, requestTarget, secure, context,
                                           downloaded_->networkTokens);
    const auto source = [&](const NetworkRule& rule) -> std::string_view {
        if (rule.source < downloaded_->sourceNames.size()) return downloaded_->sourceNames[rule.source];
        return "Filter subscriptions";
    };
    if (match.block && match.block->important && (!match.allow || !match.allow->important)) {
        return {{BlockReason::path, source(*match.block), match.block->text}};
    }
    if (match.allow) return {{}, source(*match.allow), match.allow->text};
    if (const auto allowed = domain_rule(name, downloaded_->allowedHosts); !allowed.empty()) {
        return {{}, source_for(*downloaded_, 'A', std::string(allowed), "Filter subscriptions"),
                "@@||" + std::string(allowed) + "^"};
    }
    const auto lower = ascii_lower(path);
    if (const auto allowed = first_path_match(name, lower, downloaded_->allowedPaths)) {
        return {{}, source_for(*downloaded_, 'E', allowed->host + ' ' + allowed->pathPrefix, "Filter subscriptions"),
                "@@||" + allowed->host + allowed->pathPrefix};
    }
    if (match.block) return {{BlockReason::path, source(*match.block), match.block->text}};
    if (const auto rule = domain_rule(name, downloaded_->blockedHosts); !rule.empty()) {
        return {{BlockReason::path, source_for(*downloaded_, 'B', std::string(rule), "Filter subscriptions"),
                 "||" + std::string(rule) + "^"}};
    }
    const auto blocked = first_path_match(name, lower, downloaded_->blockedPaths);
    if (!blocked) return {};
    return {{BlockReason::path, source_for(*downloaded_, 'P', blocked->host + ' ' + blocked->pathPrefix, "Filter subscriptions"),
             "||" + blocked->host + blocked->pathPrefix}};
}

std::string FilterPolicy::proxy_auto_config(std::uint16_t port, bool dpiProtection) const {
    const bool feed = enabled_ && downloaded_ && !downloaded_->blockedHosts.empty();
    const bool danger = enabled_ && downloaded_ && !downloaded_->dangerHosts.empty();
    const bool defaults = enabled_ && inspectAll_ && defaultAllowedSites_;
    std::string script;
    if (feed || danger || defaults) write_pac_dictionary(script);
    const bool downloadConflicts = defaults && write_download_routes(script,downloaded_.get(),inspectedDomains_);
    if (feed) {
        write_pac_block_candidates(script, downloaded_->blockedHosts);
        script += "var fw3Allow = fw3Decode('" + encode_domains(downloaded_->allowedHosts) + "');\n";
        if (inspectAll_) {
            constexpr std::string_view media = "googlevideo.com";
            std::vector<std::string_view> directBlocks;
            for (const auto& host : downloaded_->blockedHosts) {
                if (domain_matches(host, media) || (defaults && domain_list_matches(host, defaultAllowedDomains)))
                    directBlocks.emplace_back(host);
            }
            if (domain_list_matches(media, downloaded_->blockedHosts)) directBlocks.push_back(media);
            if (defaults) {
                for (const auto host : defaultAllowedDomains) {
                    if (domain_list_matches(host, downloaded_->blockedHosts)) directBlocks.push_back(host);
                }
            }
            std::ranges::sort(directBlocks);
            const auto unique = std::ranges::unique(directBlocks);
            directBlocks.erase(unique.begin(), unique.end());
            script += "var fw3DirectBlocks = fw3Decode('" + encode_domains(directBlocks) + "');\n";
        }
    }
    if (danger) script += "var fw3Danger = fw3Decode('" + encode_domains(downloaded_->dangerHosts) + "');\n";
    std::vector<std::string_view> dangerUrlHosts;
    if (defaults) {
        static const auto encoded = encode_domains(defaultAllowedDomains);
        script += "var fw3Defaults = fw3Decode('" + encoded + "');\n";
        if (!inspectedDomains_.empty()) {
            script += "var fw3InspectDomains = fw3Decode('" + encode_domains(inspectedDomains_) + "');\n";
        }
        if (downloaded_) {
            for (const auto& rule : downloaded_->dangerUrls) {
                if ((dangerUrlHosts.empty() || dangerUrlHosts.back() != rule.host) &&
                    domain_list_matches(rule.host, defaultAllowedDomains)) dangerUrlHosts.emplace_back(rule.host);
            }
        }
        if (!dangerUrlHosts.empty()) {
            script += "var fw3DangerUrlHosts = fw3Decode('" + encode_domains(dangerUrlHosts) + "');\n";
        }
    }
    const auto proxyRoute = "'PROXY 127.0.0.1:" + std::to_string(port) + "'";
    // A filtering exception still needs the CONNECT tunnel for DPI protection.
    // Leave plain HTTP, nonstandard ports, local names and IP literals alone.
    const std::string exceptionRoute = dpiProtection ? "fw3Exception(url, host)" : "'DIRECT'";
    if (enabled_ && dpiProtection) {
        script += "function fw3Exception(url, host) {\n"
                  "  return /^https:\\/\\/[^/:]+(?::443)?(?:\\/|$)/i.test(url) && /^[a-z0-9.-]+$/.test(host)"
                  " && host.indexOf('.') !== -1 && !/^[0-9.]+$/.test(host)"
                  " && !/\\.(local|localhost|home\\.arpa)$/.test(host) ? " + proxyRoute + " : 'DIRECT';\n}\n";
    }
    script += "function FindProxyForURL(url, host) {\n";
    if (enabled_) {
        script += "  if (url.indexOf('https:') !== 0 && url.indexOf('http:') !== 0) return 'DIRECT';\n"
                  "  host = host.toLowerCase().replace(/\\.$/, '');\n";
        // A broad site exception normally keeps DPI tunneling. For a dedicated
        // download host, continue through danger and custom rules before DIRECT.
        if (defaults) script += "  var download = fw3Download(host);\n  if (!download) {\n";
        const auto writeDomainException = [&script, &exceptionRoute](const std::string& host) {
            script += "  if (host === '" + host + "' || dnsDomainIs(host, '." + host + "')) return " + exceptionRoute + ";\n";
        };
        for (const auto& exception : quickHosts_) {
            if (exception.starts_with(domainExceptionPrefix)) writeDomainException(exception.substr(domainExceptionPrefix.size()));
            else script += "  if (host === '" + exception + "') return " + exceptionRoute + ";\n";
        }
        for (const auto& host : allowedHosts_) writeDomainException(host);
        if (defaults) script += "  }\n";
        const auto proxy = proxyRoute + ";\n";
        const auto inspect = "'PROXY 127.0.0.1:" + std::to_string(port) + "; DIRECT';\n";
        if (feed || danger || defaults) script += "  var reversed = host.split('').reverse().join('');\n";
        if (danger) script += "  if (fw3Matches(fw3Danger, reversed)) return " + proxy;
        for (const auto host : advertisingHosts) {
            const std::string domain(host);
            script += "  if (host === '" + domain + "' || dnsDomainIs(host, '." + domain + "')) return " + proxy;
        }
        for (const auto& rule : pathRules_) {
            script += "  if (host === '" + rule.host + "') return " + inspect;
        }
        if (inspectAll_) {
            if (defaults) {
                script += "  if (download) {\n";
                if (downloadConflicts)
                    script += "    if (fw3Matches(fw3DownloadInspect, reversed)) return " + proxy;
                script += "    return 'DIRECT';\n  }\n";
            }
            for (const auto host : youtubeAssetHosts) {
                if (connect_action(host) == ConnectAction::tunnel)
                    script += "  if (host === '" + std::string(host) + "') return " + exceptionRoute + ";\n";
            }
            const auto direct = feed ? "fw3Matches(fw3DirectBlocks, reversed) && !fw3Matches(fw3Allow, reversed) ? " +
                proxyRoute + " : " + exceptionRoute + ";\n" : exceptionRoute + ";\n";
            script += "  if (host === 'googlevideo.com' || dnsDomainIs(host, '.googlevideo.com')) return " + direct;
            if (defaults) {
                script += "  if (fw3Matches(fw3Defaults, reversed)";
                if (!inspectedDomains_.empty()) script += " && !fw3Matches(fw3InspectDomains, reversed)";
                if (!dangerUrlHosts.empty()) script += " && !fw3Matches(fw3DangerUrlHosts, reversed, true)";
                script += ") return " + direct;
            }
        }
        if (feed) {
            script += "  if (fw3MayBlock(reversed) && !fw3Matches(fw3Allow, reversed)) return " + proxy;
        }
        if (inspectAll_) {
            script += "  if (!/^https?:\\/\\/[^/]+:[0-9]+(?:\\/|$)/.test(url) && /^[a-z0-9.-]+$/.test(host) && host.indexOf('.') !== -1 && !/^[0-9.]+$/.test(host)"
                      " && !/\\.(local|localhost|home\\.arpa)$/.test(host)) return " + inspect;
        }
    }
    script += "  return 'DIRECT';\n}\n";
    return script;
}

} // namespace fw3::guard
