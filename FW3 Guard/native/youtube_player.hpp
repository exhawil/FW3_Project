#pragma once

#include <string>
#include <string_view>

namespace fw3::guard {

enum class YouTubePayload { none, document, shortsDocument, player };
inline constexpr std::string_view initialYouTubePlayer = "var ytInitialPlayerResponse = ";
inline constexpr std::string_view initialYouTubeReels = "var ytInitialReelWatchSequenceResponse = ";
constexpr bool youtube_document(YouTubePayload payload) {
    return payload == YouTubePayload::document || payload == YouTubePayload::shortsDocument;
}

[[nodiscard]] YouTubePayload youtube_payload(std::string_view host, std::string_view method, std::string_view target);
[[nodiscard]] bool is_youtube_resource_host(std::string_view host);
[[nodiscard]] bool prune_youtube_ads(std::string& response, YouTubePayload payload, bool tunedWatch = false);
[[nodiscard]] std::string tune_youtube_watch_request(std::string_view body, bool gzip);
[[nodiscard]] bool playable_youtube_watch_response(std::string_view body);

struct YouTubeWatchRequests {
    std::string player;
    std::string next;
};

[[nodiscard]] YouTubeWatchRequests split_youtube_watch_request(std::string_view original, std::string_view tuned, bool gzip);
[[nodiscard]] std::string youtube_watch_reply_item(std::string_view body, bool player);

} // namespace fw3::guard
