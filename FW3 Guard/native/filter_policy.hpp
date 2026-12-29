#pragma once
#include "youtube_options.hpp"

#include "filter_feed.hpp"
#include "block_history.hpp"
#include "inspection_exception.hpp"

#include <cstdint>
#include <span>
#include <mutex>
#include <unordered_map>
#include <memory>
#include "accelerator.hpp"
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

namespace head_filter {
struct Hint { std::string host; bool tls; unsigned priority=1; };
using Hints=std::vector<Hint>;
struct Plan {
    std::vector<std::pair<std::size_t,std::size_t>> cuts;
    Hints hints;
};
}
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
    FilterPolicy with_apps(std::vector<AppPolicy> apps) const {
        auto copy=*this;
        copy.apps_=std::move(apps);
        return copy;
    }
    const auto& apps() const { return apps_; }
    AppMode client_mode() const {
        return apps_.empty()?AppMode::standard:app_mode(apps_,current_request_app());
    }
    ConnectAction app_action(std::string_view host, AppMode mode, bool secure) const;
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

    // Every policy copy has its own memo. Decision source views belong to its immutable rules.
    struct Memo {
        mutable std::mutex mutex;
        mutable std::uint64_t epoch{};
        mutable std::unordered_map<std::string,RequestDecision> decisions;
        mutable std::unordered_map<std::string,head_filter::Plan> plans;
        Memo()=default;
        Memo(const Memo&) {}
        Memo& operator=(const Memo&) { decisions.clear(); plans.clear(); return *this; }
        void check_epoch() const {
            const auto now=accelerationEpoch.load();
            if (epoch!=now) { decisions.clear(); plans.clear(); epoch=now; }
        }
    };
    const Memo& memo() const { return memo_; }
private:
    Memo memo_;
    RequestDecision evaluate(std::string_view host,std::string_view target,bool secure,const RequestContext& context) const;
    std::vector<AppPolicy> apps_;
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
