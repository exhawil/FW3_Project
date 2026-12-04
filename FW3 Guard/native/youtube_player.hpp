#pragma once

#include <string>
#include <string_view>

namespace fw3::guard {

enum class YouTubePayload { none, document, player };
inline constexpr std::string_view initialYouTubePlayer = "var ytInitialPlayerResponse = ";

[[nodiscard]] YouTubePayload youtube_payload(std::string_view host, std::string_view method, std::string_view target);
[[nodiscard]] bool prune_youtube_ads(std::string& response, YouTubePayload payload);

} // namespace fw3::guard
