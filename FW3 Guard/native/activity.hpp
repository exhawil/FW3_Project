#pragma once
#include <array>
#include <atomic>
#include <algorithm>
#include <string_view>
#include <cstdint>
#include <vector>
#include <optional>
#include <map>
#include <memory>
#include "accelerator.hpp"

namespace fw3::guard {
struct Activity {
    std::array<wchar_t,513> app{};
    std::array<char,254> host{};
    std::uint64_t first{},last{},burst{},interval{},serial{};
    unsigned requests{},background{},failures{},blocked{},regular{},threats{};
    bool newApp{},newHost{};
    void observe(std::uint64_t now,bool bg,bool failure,bool denied,bool danger) {
        if (!requests) first=now;
        ++requests;
        background+=bg;
        failures+=failure;
        blocked+=denied;
        threats+=danger;
        last=now;
        if (!burst) {burst=now;return;}
        if (now<=burst || now-burst<5000) return;
        const auto delta=now-burst;
        burst=now;
        const auto tolerance=std::max<std::uint64_t>(1000,interval/10);
        if (!interval || delta>interval+tolerance || delta+tolerance<interval) {
            regular=1;interval=delta;
        } else {
            ++regular;interval=(interval*3+delta)/4;
        }
    }
};
struct ActivityTable {
    std::uint64_t sequence{};
    std::array<Activity,512> entries{};
    Activity& lookup(std::wstring_view app,std::string_view host) {
        Activity* oldest=&entries.front();
        bool newApp=true,newHost=true;
        for (auto& row:entries) {
            if (!row.requests) {oldest=&row;break;}
            bool sameHost=std::string_view(row.host.data())==host;
            bool sameApp=std::wstring_view(row.app.data())==app;
            if (sameApp && sameHost) return row;
            newApp&=!sameApp;
            newHost&=!sameHost;
            if (row.last<oldest->last) oldest=&row;
        }
        *oldest={};
        oldest->serial=++sequence;
        oldest->newHost=newHost;
        oldest->newApp=newApp;
        std::copy_n(app.begin(),(std::min)(app.size(),oldest->app.size()-1),oldest->app.begin());
        std::copy_n(host.begin(),(std::min)(host.size(),oldest->host.size()-1),oldest->host.begin());
        return *oldest;
    }
};
struct ActivitySnapshot {
    unsigned mode{};
    std::uint64_t generation{},sequence{};
    std::vector<Activity> rows;
};
void configure_activity(unsigned mode);
void notify_activity();
inline constexpr wchar_t activityEvent[]=L"Local\\FW3.Guard.Activity.Update.v1";
std::optional<ActivitySnapshot> read_activity(bool notices=false);
inline std::atomic_bool telemetryEnabled{};
inline bool tracker(std::string_view host) {
    for (std::string_view suffix:{"google-analytics.com","analytics.google.com","app-measurement.com",
            "api.segment.io","api.mixpanel.com","browser.events.data.microsoft.com","telemetry.mozilla.org",
            "telemetry.dropbox.com","analytics.tiktok.com","bat.bing.com","static.hotjar.com"})
        if (host==suffix || (host.size()>suffix.size() && host.ends_with(suffix) && host[host.size()-suffix.size()-1]=='.')) return true;
    return false;
}
using Votes=std::map<std::string,int>;
inline std::atomic<std::shared_ptr<const Votes>> learned;
inline std::atomic_bool hasVotes{};
inline std::string pair_key(std::wstring_view exe,std::string_view host) {
    if (exe.empty() || host.empty()) return {};
    std::string input(reinterpret_cast<const char*>(exe.data()),exe.size()*sizeof(wchar_t));
    input.push_back(0);
    input.append(host);
    std::string result;
    constexpr char hex[]="0123456789abcdef";
    for (unsigned char c:fingerprint(input)) { result+=hex[c>>4];result+=hex[c&15]; }
    return result;
}
inline void publish_votes(const Votes& votes) {
    learned.store(votes.empty()?nullptr:std::make_shared<const Votes>(votes));
    hasVotes=!votes.empty();
}
// A positive preference only suppresses the optional telemetry filter.
// It never skips TLS inspection or overrides threat and administrator rules.
inline std::string_view activity_block(std::string_view host,std::wstring_view exe) {
    const auto rules=learned.load();
    if (rules && !exe.empty()) {
        auto it=rules->find(pair_key(exe,host));
        if (it!=rules->end()) {
            if (it->second<=-2) return "Learned app policy";
            if (it->second>=2) return {};
        }
    }
    return telemetryEnabled && tracker(host)?"Telemetry":"";
}
inline bool suspicious_name(std::string_view host) {
    auto label=host.substr(0,host.find('.'));
    if (host.find("xn--")!=host.npos && host.find("login")!=host.npos) return true;
    return (label.size()>=24 && std::count_if(label.begin(),label.end(),[](char c){return c>='0'&&c<='9';})>=8) ||
           (std::count(host.begin(),host.end(),'.')>=5 && host.find("verify")!=host.npos);
}
}
