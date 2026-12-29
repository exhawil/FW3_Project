#pragma once

#include <bitset>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace fw3::guard {

enum class ResourceType : std::uint16_t {
    unknown = 0, document = 1, frame = 2, script = 4, image = 8, stylesheet = 16,
    font = 32, media = 64, xhr = 128, object = 256, other = 512, ping = 1024
};
enum class RequestParty : std::uint8_t { unknown, first, third };

struct RequestContext {
    std::string_view initiator;
    ResourceType resource = ResourceType::unknown;
    RequestParty party = RequestParty::unknown;
    std::string_view method = "GET";
};

struct NetworkRule {
    std::string key;
    std::string pattern;
    std::string text;
    std::vector<std::string> sites;
    std::vector<std::string> excludedSites;
    std::vector<std::string> destinations;
    std::vector<std::string> excludedDestinations;
    unsigned source;
    std::uint16_t types = 0, excludedTypes = 0;
    RequestParty party = RequestParty::unknown;
    bool allow = false, important = false, matchCase = false, exactEnd = false;
    bool documentScope = false;
    std::uint8_t methods{}, excludedMethods{};
    RequestParty strictParty = RequestParty::unknown;
    auto operator<=>(const NetworkRule&) const = default;
};

// Negative lookups only. Hash collisions still require an exact rule lookup.
class NetworkTokenIndex {
    std::bitset<65536> bits_;
public:
    void rebuild(const std::vector<NetworkRule>& rules);
    [[nodiscard]] bool may_contain(std::string_view token) const;
    bool operator==(const NetworkTokenIndex&) const = default;
};

struct NetworkMatch {
    const NetworkRule* block = nullptr;
    const NetworkRule* allow = nullptr;
};

[[nodiscard]] bool import_network_rule(std::string_view line, unsigned source, std::vector<NetworkRule>& rules);
[[nodiscard]] NetworkMatch match_network_rules(const std::vector<NetworkRule>& rules, std::string_view host,
    std::string_view target, bool secure, const RequestContext& context, const NetworkTokenIndex& index);
[[nodiscard]] ResourceType filter_resource(std::string_view destination, std::string_view mode);
[[nodiscard]] std::string filter_initiator(std::string_view address);

} // namespace fw3::guard
