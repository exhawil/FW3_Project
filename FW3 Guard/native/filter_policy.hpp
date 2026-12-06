#pragma once

#include "filter_feed.hpp"
#include "block_history.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fw3::guard {

enum class ConnectAction { tunnel, block, inspect };
inline constexpr std::size_t maxPacBytes = 1024 * 1024;

struct DefaultAllowedSite {
    std::string_view domain;
    std::wstring_view service;
};

[[nodiscard]] std::span<const DefaultAllowedSite> default_allowed_sites();

class FilterPolicy {
public:
    FilterPolicy(std::vector<std::string> allowedHosts, std::vector<PathRule> pathRules,
                 bool enabled = true, std::shared_ptr<const DownloadedRules> downloaded = {}, bool inspectAll = false);

    [[nodiscard]] FilterPolicy with_downloaded(std::shared_ptr<const DownloadedRules> rules) const;
    [[nodiscard]] FilterPolicy with_quick_exceptions(std::vector<std::string> hosts) const;
    [[nodiscard]] FilterPolicy with_default_allowed_sites(bool enabled) const;
    [[nodiscard]] bool uses_default_allowed_sites() const { return defaultAllowedSites_; }
    [[nodiscard]] const std::vector<std::string>& quick_hosts() const { return quickHosts_; }
    [[nodiscard]] const std::shared_ptr<const DownloadedRules>& downloaded() const { return downloaded_; }
    [[nodiscard]] ConnectAction connect_action(std::string_view host) const;
    [[nodiscard]] BlockDecision host_block(std::string_view host) const;
    [[nodiscard]] BlockDecision path_block(std::string_view host, std::string_view requestTarget) const;
    [[nodiscard]] bool block_path(std::string_view host, std::string_view requestTarget) const;
    [[nodiscard]] std::string element_style(std::string_view host) const;
    [[nodiscard]] bool inspects_all() const { return inspectAll_; }
    [[nodiscard]] std::string proxy_auto_config(std::uint16_t port) const;

private:
    std::vector<std::string> allowedHosts_;
    std::vector<std::string> quickHosts_;
    std::vector<PathRule> pathRules_;
    bool enabled_;
    std::shared_ptr<const DownloadedRules> downloaded_;
    bool inspectAll_;
    bool defaultAllowedSites_ = true;
};

} // namespace fw3::guard
