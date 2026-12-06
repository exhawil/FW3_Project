#include "filter_policy.hpp"
#include "default_allowed_sites.hpp"
#include "host_name.hpp"

#include <algorithm>
#include <array>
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

constexpr auto defaultAllowedDomains = [] {
    std::array<std::string_view, std::size(defaultAllowedSites)> domains;
    std::ranges::transform(defaultAllowedSites, domains.begin(), &DefaultAllowedSite::domain);
    std::ranges::sort(domains);
    return domains;
}();
static_assert(std::ranges::adjacent_find(defaultAllowedDomains) == defaultAllowedDomains.end());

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
    const auto found = std::ranges::lower_bound(rules.origins, RuleOrigin{kind, key, 0});
    if (found != rules.origins.end() && found->kind == kind && found->key == key && found->source < rules.sourceNames.size()) {
        return rules.sourceNames[found->source];
    }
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
        !domain_list_matches(name, downloaded_->allowedHosts)) return ConnectAction::block;
    if (domain_matches(name, "googlevideo.com")) return ConnectAction::tunnel;
    if (inspectAll_ && valid_hostname(name) && name.find('.') != name.npos && !name.ends_with(".local") &&
        !name.ends_with(".localhost") && !name.ends_with(".home.arpa") &&
        !std::ranges::all_of(name, [](char c) { return (c >= '0' && c <= '9') || c == '.'; })) {
        if (defaultAllowedSites_ && domain_list_matches(name, defaultAllowedDomains) &&
            (!downloaded_ || !std::ranges::binary_search(downloaded_->dangerUrls, std::string_view(name),
                                                       std::less<>{}, &PathRule::host))) return ConnectAction::tunnel;
        return ConnectAction::inspect;
    }
    return ConnectAction::tunnel;
}

BlockDecision FilterPolicy::host_block(std::string_view host) const {
    if (connect_action(host) != ConnectAction::block) return {};
    const auto name = normalize_host(host);
    if (downloaded_) {
        if (const auto rule = domain_rule(name, downloaded_->dangerHosts); !rule.empty()) {
            return {BlockReason::threatHost, source_for(*downloaded_, 'D', std::string(rule), "Threat subscriptions")};
        }
    }
    if (std::ranges::any_of(advertisingHosts, [&](auto rule) { return domain_matches(name, rule); })) {
        return {BlockReason::builtIn, "FW3 Guard"};
    }
    if (downloaded_) {
        if (const auto rule = domain_rule(name, downloaded_->blockedHosts); !rule.empty()) {
            return {BlockReason::subscription, source_for(*downloaded_, 'B', std::string(rule), "Filter subscriptions")};
        }
    }
    return {};
}

std::string FilterPolicy::element_style(std::string_view host) const {
    if (!downloaded_ || connect_action(host) != ConnectAction::inspect) return {};
    const auto name = normalize_host(host);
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
    collect(downloaded_->shownElements, excluded, true, true);
    if (excluded.contains("!all")) return {};
    collect(downloaded_->hiddenElements, included, !excluded.contains("!generic"), !excluded.contains("!specific"));
    std::string style;
    unsigned batch = 0;
    for (const auto selector : included) {
        if (excluded.contains(selector)) continue;
        style += batch ? ",\n" : ":is(";
        style += selector;
        if (++batch == 64) {
            style += "){display:none!important}\n";
            batch = 0;
        }
    }
    if (batch) style += "){display:none!important}\n";
    return style;
}

bool FilterPolicy::block_path(std::string_view host, std::string_view requestTarget) const {
    return static_cast<bool>(path_block(host, requestTarget));
}

BlockDecision FilterPolicy::path_block(std::string_view host, std::string_view requestTarget) const {
    if (!requestTarget.starts_with('/') || connect_action(host) != ConnectAction::inspect) return {};
    const auto name = normalize_host(host);
    if (downloaded_ && std::ranges::binary_search(downloaded_->dangerUrls, PathRule{name, std::string(requestTarget)})) {
        return {BlockReason::threatUrl, source_for(*downloaded_, 'T', name + ' ' + std::string(requestTarget), "Threat subscriptions")};
    }
    const auto path = requestTarget.substr(0, requestTarget.find('?'));
    if (std::ranges::any_of(pathRules_, [&](const auto& rule) {
        return rule.host == name && !rule.pathPrefix.empty() && path_matches(path, rule.pathPrefix);
    })) return {BlockReason::userPath, "Site settings"};
    if (!downloaded_) return {};
    const auto lower = ascii_lower(path);
    const auto blocked = first_path_match(name, lower, downloaded_->blockedPaths);
    if (!blocked || first_path_match(name, lower, downloaded_->allowedPaths)) return {};
    return {BlockReason::path, source_for(*downloaded_, 'P', blocked->host + ' ' + blocked->pathPrefix, "Filter subscriptions")};
}

std::string FilterPolicy::proxy_auto_config(std::uint16_t port) const {
    const bool feed = enabled_ && downloaded_ && !downloaded_->blockedHosts.empty();
    const bool danger = enabled_ && downloaded_ && !downloaded_->dangerHosts.empty();
    const bool defaults = enabled_ && inspectAll_ && defaultAllowedSites_;
    std::string script;
    if (feed || danger || defaults) write_pac_dictionary(script);
    if (feed) {
        script += "var fw3Block = fw3Decode('" + encode_domains(downloaded_->blockedHosts) + "');\n";
        script += "var fw3Allow = fw3Decode('" + encode_domains(downloaded_->allowedHosts) + "');\n";
    }
    if (danger) script += "var fw3Danger = fw3Decode('" + encode_domains(downloaded_->dangerHosts) + "');\n";
    std::vector<std::string_view> dangerUrlHosts;
    if (defaults) {
        static const auto encoded = encode_domains(defaultAllowedDomains);
        script += "var fw3Defaults = fw3Decode('" + encoded + "');\n";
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
    script += "function FindProxyForURL(url, host) {\n";
    if (enabled_) {
        script += "  if (url.indexOf('https:') !== 0 && url.indexOf('http:') !== 0) return 'DIRECT';\n"
                  "  host = host.toLowerCase().replace(/\\.$/, '');\n";
        const auto writeDomainException = [&script](const std::string& host) {
            script += "  if (host === '" + host + "' || dnsDomainIs(host, '." + host + "')) return 'DIRECT';\n";
        };
        for (const auto& exception : quickHosts_) {
            if (exception.starts_with(domainExceptionPrefix)) writeDomainException(exception.substr(domainExceptionPrefix.size()));
            else script += "  if (host === '" + exception + "') return 'DIRECT';\n";
        }
        for (const auto& host : allowedHosts_) writeDomainException(host);
        const auto proxy = "'PROXY 127.0.0.1:" + std::to_string(port) + "';\n";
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
        if (feed) {
            script += "  if (fw3Matches(fw3Block, reversed) && !fw3Matches(fw3Allow, reversed)) return " + proxy;
        }
        if (inspectAll_) {
            script += "  if (host === 'googlevideo.com' || dnsDomainIs(host, '.googlevideo.com')) return 'DIRECT';\n";
            if (defaults) {
                script += "  if (fw3Matches(fw3Defaults, reversed)";
                if (!dangerUrlHosts.empty()) script += " && !fw3Matches(fw3DangerUrlHosts, reversed, true)";
                script += ") return 'DIRECT';\n";
            }
            script += "  if (!/^https?:\\/\\/[^/]+:[0-9]+(?:\\/|$)/.test(url) && /^[a-z0-9.-]+$/.test(host) && host.indexOf('.') !== -1 && !/^[0-9.]+$/.test(host)"
                      " && !/\\.(local|localhost|home\\.arpa)$/.test(host)) return " + inspect;
        }
    }
    script += "  return 'DIRECT';\n}\n";
    return script;
}

} // namespace fw3::guard
