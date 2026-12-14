#pragma once
#include "youtube_options.hpp"

#include "filter_feed.hpp"
#include "block_history.hpp"
#include "inspection_exception.hpp"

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
    [[nodiscard]] FilterPolicy with_inspected_domains(std::vector<std::string> domains) const;
    [[nodiscard]] FilterPolicy with_app_inspection_exceptions(std::vector<AppInspectionException> exceptions) const;
    [[nodiscard]] FilterPolicy with_request_inspection_exceptions(std::vector<RequestInspectionException> exceptions) const;
    [[nodiscard]] YouTubeOptions youtube() const { return youtube_; }
    [[nodiscard]] FilterPolicy with_youtube(YouTubeOptions options) const {
        auto copy = *this;
        copy.youtube_ = options;
        return copy;
    }
    [[nodiscard]] bool uses_default_allowed_sites() const { return defaultAllowedSites_; }
    [[nodiscard]] const std::vector<std::string>& inspected_domains() const { return inspectedDomains_; }
    [[nodiscard]] const std::vector<AppInspectionException>& app_inspection_exceptions() const { return appInspectionExceptions_; }
    [[nodiscard]] const std::vector<RequestInspectionException>& request_inspection_exceptions() const { return requestInspectionExceptions_; }
    [[nodiscard]] bool permits_temporary_tunnel(std::string_view host) const;
    [[nodiscard]] bool has_app_inspection_exception(std::string_view host) const;
    [[nodiscard]] bool skips_inspection_for_app(std::string_view host, std::wstring_view executable) const;
    [[nodiscard]] const std::vector<std::string>& quick_hosts() const { return quickHosts_; }
    [[nodiscard]] const std::shared_ptr<const DownloadedRules>& downloaded() const { return downloaded_; }
    [[nodiscard]] ConnectAction connect_action(std::string_view host) const;
    [[nodiscard]] BlockDecision host_block(std::string_view host) const;
    [[nodiscard]] BlockDecision path_block(std::string_view host, std::string_view requestTarget, bool secure = true) const;
    [[nodiscard]] RequestDecision request_decision(std::string_view host, std::string_view requestTarget,
                                                   bool secure, const RequestContext& context) const;
    [[nodiscard]] bool block_path(std::string_view host, std::string_view requestTarget) const;
    [[nodiscard]] std::string element_style(std::string_view host) const;
    [[nodiscard]] bool inspects_all() const { return inspectAll_; }
    [[nodiscard]] std::string proxy_auto_config(std::uint16_t port, bool dpiProtection = false) const;

private:
    std::vector<std::string> allowedHosts_;
    std::vector<std::string> quickHosts_;
    std::vector<std::string> inspectedDomains_;
    std::vector<AppInspectionException> appInspectionExceptions_;
    std::vector<RequestInspectionException> requestInspectionExceptions_;
    std::vector<PathRule> pathRules_;
    bool enabled_;
    std::shared_ptr<const DownloadedRules> downloaded_;
    bool inspectAll_;
    bool defaultAllowedSites_ = true;
    YouTubeOptions youtube_;
};

} // namespace fw3::guard
