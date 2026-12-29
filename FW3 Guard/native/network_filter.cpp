#include "network_filter.hpp"
#include "host_name.hpp"

#include <array>

namespace fw3::guard {
namespace {
constexpr std::size_t tokenLength = 5;

std::uint16_t token_hash(std::string_view token) {
    std::uint32_t hash = 0;
    for (unsigned char c : token) hash = hash * 131u + c;
    return static_cast<std::uint16_t>(hash ^ (hash >> 16));
}

bool alnum(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

bool separator(char c) {
    return !alnum(c) && c != '_' && c != '-' && c != '.' && c != '%';
}

std::string_view next_field(std::string_view& text, char delim) {
    const auto pos = text.find(delim);
    const auto head = text.substr(0, pos);
    text = pos == text.npos ? std::string_view{} : text.substr(pos + 1);
    return head;
}

ResourceType rule_type(std::string_view option) {
    using Type = ResourceType;
    constexpr std::array names{
        std::pair{"document", Type::document}, std::pair{"doc", Type::document},
        std::pair{"subdocument", Type::frame}, std::pair{"frame", Type::frame},
        std::pair{"script", Type::script}, std::pair{"image", Type::image}, std::pair{"stylesheet", Type::stylesheet},
        std::pair{"css", Type::stylesheet}, std::pair{"font", Type::font}, std::pair{"media", Type::media},
        std::pair{"xmlhttprequest", Type::xhr}, std::pair{"xhr", Type::xhr}, std::pair{"object", Type::object},
        std::pair{"other", Type::other}, std::pair{"ping", Type::ping}, std::pair{"beacon", Type::ping}
    };
    const auto found = std::ranges::find_if(names, [&](const auto& item) { return item.first == option; });
    return found == names.end() ? Type::unknown : found->second;
}

std::uint8_t method_flag(std::string_view method) {
    constexpr std::array methods{"GET","HEAD","POST","PUT","PATCH","DELETE","OPTIONS","CONNECT"};
    for (unsigned i=0;i<methods.size();++i)
        if (method==methods[i]) return static_cast<std::uint8_t>(1u<<i);
    return 0;
}
bool parse_options(std::string_view options, NetworkRule& rule) {
    while (!options.empty()) {
        auto option = next_field(options, ',');
        const bool exclude = option.starts_with('~');
        if (exclude) option.remove_prefix(1);
        if (const auto type = rule_type(option); type != ResourceType::unknown) {
            (exclude ? rule.excludedTypes : rule.types) |= static_cast<std::uint16_t>(type);
            if (!exclude && type == ResourceType::document) rule.documentScope = true;
        } else if (!exclude && option.starts_with("method=")) {
            option.remove_prefix(7);
            if (option.empty() || option.ends_with('|') || rule.methods || rule.excludedMethods) return false;
            while (!option.empty()) {
                auto part=next_field(option,'|');
                const bool negative=part.starts_with('~');
                if (negative) part.remove_prefix(1);
                std::string method(part);
                for (auto& c:method) if (c>='a' && c<='z') c-=32;
                const auto flag=method_flag(method);
                if (!flag) return false;
                (negative?rule.excludedMethods:rule.methods)|=flag;
            }
            if (rule.methods && rule.excludedMethods) return false;
        } else if (option=="strict1p" || option=="strict3p") {
            rule.strictParty=((option=="strict1p")!=exclude)?RequestParty::first:RequestParty::third;
        } else if (option == "third-party" || option == "3p") {
            rule.party = exclude ? RequestParty::first : RequestParty::third;
        } else if (option == "first-party" || option == "1p") {
            rule.party = exclude ? RequestParty::third : RequestParty::first;
        } else if (!exclude && (option.starts_with("domain=") || option.starts_with("from=") ||
                               option.starts_with("to=") || option.starts_with("denyallow="))) {
            const bool destination = option.starts_with("to=") || option.starts_with("denyallow=");
            const bool denyallow = option.starts_with("denyallow=");
            auto domains = option.substr(option.find('=') + 1);
            if (domains.empty()) return false;
            while (!domains.empty()) {
                auto domain = next_field(domains, '|');
                const bool negative = domain.starts_with('~');
                if (negative) domain.remove_prefix(1);
                const auto name = normalize_host(domain);
                if (!valid_hostname(name) || (denyallow && negative)) return false;
                auto& list = destination ? ((negative || denyallow) ? rule.excludedDestinations : rule.destinations) :
                    (negative ? rule.excludedSites : rule.sites);
                list.push_back(name);
            }
        } else if (!exclude && option == "important") rule.important = true;
        else if (!exclude && option == "match-case") rule.matchCase = true;
        else if (!exclude && option == "all") {}
        else return false;
    }
    rule.documentScope = rule.documentScope && rule.allow && !rule.methods && !rule.excludedMethods && rule.strictParty==RequestParty::unknown;
    return true;
}

std::string_view index_token(std::string_view pattern) {
    std::string_view best;
    for (std::size_t begin = 0, end = 0; end <= pattern.size(); ++end) {
        if (end != pattern.size() && alnum(pattern[end])) continue;
        if (end - begin > best.size()) best = pattern.substr(begin, end - begin);
        begin = end + 1;
    }
    return best.size() < tokenLength ? std::string_view{} : best.substr(0, tokenLength);
}

bool wildcard_matches(std::string_view pattern, std::string_view value) {
    std::size_t p = 0, v = 0, resumePattern = 0, resumeValue = 0;
    unsigned budget = 16384;
    while (v < value.size() && budget--) {
        if (p == pattern.size()) return true;
        if (pattern[p] == '*') {
            resumePattern = ++p;
            resumeValue = v;
        } else if (pattern[p] == value[v] || (pattern[p] == '^' && separator(value[v]))) {
            ++p;
            ++v;
        } else if (resumePattern) {
            p = resumePattern;
            v = ++resumeValue;
        } else return false;
    }
    if (v < value.size()) return false;
    while (p < pattern.size() && (pattern[p] == '*' || pattern[p] == '^')) ++p;
    return p == pattern.size();
}

bool rule_matches(const NetworkRule& rule, std::string_view value) {
    if (rule.exactEnd && rule.pattern.find_first_of("*^") == rule.pattern.npos) return value == rule.pattern;
    if (rule.exactEnd) {
        // Preserve an end anchor by matching against an explicit end marker.
        if (value.find('\x01') != value.npos) return false;
        std::string terminated(value);
        terminated += '\x01';
        return wildcard_matches(rule.pattern, terminated);
    }
    if (rule.pattern.find_first_of("*^") == rule.pattern.npos) return value.starts_with(rule.pattern);
    return wildcard_matches(rule.pattern, value);
}

bool matches_context(const NetworkRule& rule, const RequestContext& request) {
    if (rule.methods || rule.excludedMethods) {
        const auto method=method_flag(request.method);
        if (!method || (rule.methods && !(method&rule.methods)) || (method&rule.excludedMethods)) return false;
    }
    if (rule.party != RequestParty::unknown && rule.party != request.party) return false;
    const auto type = static_cast<std::uint16_t>(request.resource);
    if ((!type && (rule.types || rule.excludedTypes)) || (rule.types && !(type & rule.types)) ||
        (rule.excludedTypes & type)) return false;
    if (request.initiator.empty()) return rule.sites.empty() && rule.excludedSites.empty();
    if (std::ranges::any_of(rule.excludedSites, [&](const auto& host) { return domain_matches(request.initiator, host); }))
        return false;
    return rule.sites.empty() || std::ranges::any_of(rule.sites, [&](const auto& host) {
        return domain_matches(request.initiator, host);
    });
}

bool matches_destination(const NetworkRule& rule, std::string_view host, std::string_view source={}) {
    if (rule.strictParty!=RequestParty::unknown &&
        (source.empty() || (host==source)!=(rule.strictParty==RequestParty::first))) return false;
    const auto matches = [host](const auto& suffix) { return domain_matches(host, suffix); };
    return !std::ranges::any_of(rule.excludedDestinations, matches) &&
        (rule.destinations.empty() || std::ranges::any_of(rule.destinations, matches));
}

void select_match(NetworkMatch& result, const NetworkRule& rule) {
    auto& selected = rule.allow ? result.allow : result.block;
    if (!selected || (rule.important && !selected->important)) selected = &rule;
}
}

bool import_network_rule(std::string_view line, unsigned source, std::vector<NetworkRule>& rules) {
    if (line.empty() || line.size() > 1024 || line.find_first_of(" \t\r\n#\\") != line.npos ||
        line.starts_with('!') || line.starts_with('[')) return false;
    NetworkRule rule{};
    rule.source = source;
    rule.text = line;
    rule.allow = line.starts_with("@@");
    if (rule.allow) line.remove_prefix(2);
    const auto options = line.find('$');
    if (options != line.npos) {
        if (!parse_options(line.substr(options + 1), rule)) return false;
        line = line.substr(0, options);
    }
    if (line.empty() || (line.size() > 1 && line.starts_with('/') && line.ends_with('/'))) return false;
    if (line.ends_with('|')) {
        rule.exactEnd = true;
        line.remove_suffix(1);
    }
    if (line.starts_with("||")) {
        line.remove_prefix(2);
        const auto split = line.find_first_of("/^:*?");
        const auto name = normalize_host(line.substr(0, split));
        if (!valid_hostname(name) || name.find('.') == name.npos) return false;
        rule.key = name;
        line = split == line.npos ? std::string_view{} : line.substr(split);
        if (line.starts_with(':')) return false;
        if (rule.documentScope && (!line.empty() && line != "^")) rule.documentScope = false;
    } else {
        rule.documentScope = false;
        const bool anchored = line.starts_with('|');
        if (anchored) line.remove_prefix(1);
        if (line.empty() || line.find('|') != line.npos || (line.starts_with('/') && line.ends_with('/') &&
                                                          line.find_first_of("()[]+{}") != line.npos)) return false;
        const auto token = index_token(line);
        if (token.empty()) return false;
        rule.key = "!" + ascii_lower(token);
        if (!anchored) rule.pattern = "*";
    }
    rule.pattern += rule.matchCase ? std::string(line) : ascii_lower(line);
    if (rule.exactEnd && rule.pattern.find_first_of("*^") != rule.pattern.npos) rule.pattern += '\x01';
    rules.push_back(std::move(rule));
    return true;
}

void NetworkTokenIndex::rebuild(const std::vector<NetworkRule>& rules) {
    bits_.reset();
    for (const auto& rule : rules) {
        if (!rule.key.starts_with('!')) break;
        bits_.set(token_hash(std::string_view(rule.key).substr(1)));
    }
}

bool NetworkTokenIndex::may_contain(std::string_view token) const {
    return bits_[token_hash(token)];
}

NetworkMatch match_network_rules(const std::vector<NetworkRule>& rules, std::string_view host,
                                 std::string_view target, bool secure, const RequestContext& context,
                                 const NetworkTokenIndex& index) {
    NetworkMatch result;
    if (rules.empty()) return result;
    const bool generic = rules.front().key.starts_with('!');
    std::string url;
    if (generic) {
        url.reserve(8 + host.size() + target.size());
        url.append(secure ? "https://" : "http://").append(host).append(target);
    }
    const auto lower = ascii_lower(generic ? std::string_view(url) : target);
    const auto lowerTarget = std::string_view(lower).substr(lower.size() - target.size());
    const auto visit = [&](std::string_view key, const auto& callback) {
        auto match = std::ranges::lower_bound(rules, key, std::less<>{}, &NetworkRule::key);
        while (match != rules.end() && match->key == key) callback(*match++);
    };
    for (auto suffix = host;;) {
        visit(suffix, [&](const auto& rule) {
            if (matches_destination(rule, host, context.initiator) && matches_context(rule, context) &&
                rule_matches(rule, rule.matchCase ? target : lowerTarget))
                select_match(result, rule);
        });
        const auto dot = suffix.find('.');
        if (dot == suffix.npos) break;
        suffix.remove_prefix(dot + 1);
    }
    for (auto site = context.initiator; !site.empty();) {
        visit(site, [&](const auto& rule) {
            if (rule.allow && rule.documentScope && rule.types == static_cast<std::uint16_t>(ResourceType::document) &&
                matches_destination(rule, context.initiator) &&
                matches_context(rule, {context.initiator, ResourceType::document, context.party})) select_match(result, rule);
        });
        const auto dot = site.find('.');
        if (dot == site.npos) break;
        site.remove_prefix(dot + 1);
    }
    if (generic) {
        std::array<char, tokenLength + 1> key{};
        key[0] = '!';
        for (std::size_t i = 0; i + tokenLength <= lower.size(); ++i) {
            const auto token = std::string_view(lower).substr(i, tokenLength);
            if (!index.may_contain(token) || !std::ranges::all_of(token, alnum)) continue;
            std::ranges::copy(token, key.begin() + 1);
            visit({key.data(), key.size()}, [&](const auto& rule) {
                if (matches_destination(rule, host, context.initiator) && matches_context(rule, context) &&
                    rule_matches(rule, rule.matchCase ? url : lower))
                    select_match(result, rule);
            });
        }
    }
    return result;
}

ResourceType filter_resource(std::string_view destination, std::string_view mode) {
    if (destination == "iframe" || destination == "frame") return ResourceType::frame;
    if (destination == "audio" || destination == "video" || destination == "track") return ResourceType::media;
    if (destination == "style") return ResourceType::stylesheet;
    if (destination == "worker" || destination == "sharedworker" || destination == "serviceworker") return ResourceType::script;
    if (destination == "empty" && (mode == "cors" || mode == "same-origin")) return ResourceType::xhr;
    return rule_type(destination);
}

std::string filter_initiator(std::string_view address) {
    if (address.starts_with("https://")) address.remove_prefix(8);
    else if (address.starts_with("http://")) address.remove_prefix(7);
    else return {};
    const auto authority = address.substr(0, address.find_first_of("/#?"));
    if (authority.find('@') != authority.npos) return {};
    const auto name = normalize_host(authority.substr(0, authority.find(':')));
    return valid_hostname(name) ? name : std::string{};
}
} // namespace fw3::guard
