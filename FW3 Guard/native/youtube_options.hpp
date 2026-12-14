#pragma once
#include <string_view>

namespace fw3::guard {
struct YouTubeOptions {
    bool ads = true;
    bool hideShorts = false;
    bool operator==(const YouTubeOptions&) const = default;

    bool parse(std::string_view key, std::string_view value) {
        if (value != "0" && value != "1") return false;
        if (key == "youtube-ads") ads = value == "1";
        else if (key == "youtube-hide-shorts") hideShorts = value == "1";
        else return false;
        return true;
    }
};

// Only hide shelves, navigation and preview cards. Keep the direct Shorts player intact.
inline constexpr std::string_view shortsSelectors =
    "ytd-reel-shelf-renderer,ytm-reel-shelf-renderer,ytd-rich-shelf-renderer[is-shorts],"
    "ytd-rich-section-renderer:has(ytd-rich-shelf-renderer[is-shorts],ytm-shorts-lockup-view-model,yt-shorts-lockup-view-model),"
    ":is(ytd-rich-item-renderer,ytd-video-renderer,ytd-compact-video-renderer,ytd-grid-video-renderer,"
    "yt-lockup-view-model,ytm-video-with-context-renderer,ytm-compact-video-renderer)"
    ":has(a[href^='/shorts/'],ytm-shorts-lockup-view-model,yt-shorts-lockup-view-model),"
    "ytm-shorts-lockup-view-model,yt-shorts-lockup-view-model,"
    ":is(ytd-guide-entry-renderer,ytd-mini-guide-entry-renderer,ytm-pivot-bar-item-renderer)"
    ":has(a:is([href='/shorts'],[href^='/shorts/'],[title='Shorts'],[title='쇼츠'])),"
    "yt-tab-shape[tab-title='Shorts'],yt-tab-shape[tab-title='쇼츠'],"
    "yt-tab-shape:has(a[href$='/shorts'])";
} // namespace fw3::guard
