#include "youtube_player.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <vector>

namespace fw3::guard {
namespace {
constexpr std::array playerHosts{"www.youtube.com", "m.youtube.com", "music.youtube.com",
                                 "www.youtube-nocookie.com", "youtubei.googleapis.com"};

struct Member {
    std::string_view key;
    std::string_view text;
    std::string_view value;
};

class JsonReader {
public:
    explicit JsonReader(std::string_view input) : remaining_(input) {}

    [[nodiscard]] std::optional<std::vector<Member>> members() {
        std::vector<Member> fields;
        if (!object(0, &fields)) return std::nullopt;
        return fields;
    }

    [[nodiscard]] std::optional<std::vector<std::string_view>> items() {
        std::vector<std::string_view> entries;
        if (!take('[')) return std::nullopt;
        if (take(']')) return entries;
        do {
            whitespace();
            const auto start = remaining_;
            if (entries.size() >= 2048 || !value(0)) return std::nullopt;
            entries.push_back(start.substr(0, start.size() - remaining_.size()));
        } while (take(','));
        if (!take(']')) return std::nullopt;
        return entries;
    }

    [[nodiscard]] std::size_t consumed(std::string_view input) const { return input.size() - remaining_.size(); }
    [[nodiscard]] std::string_view tail() const { return remaining_; }

private:
    void whitespace() {
        const auto first = remaining_.find_first_not_of(" \t\r\n");
        remaining_.remove_prefix(first == remaining_.npos ? remaining_.size() : first);
    }

    bool take(char token) {
        whitespace();
        if (!remaining_.starts_with(token)) return false;
        remaining_.remove_prefix(1);
        return true;
    }

    std::optional<std::string_view> string() {
        if (!take('"')) return std::nullopt;
        const auto start = remaining_;
        while (!remaining_.empty()) {
            const auto c = static_cast<unsigned char>(remaining_.front());
            remaining_.remove_prefix(1);
            if (c < 32) return std::nullopt;
            if (c == '"') return start.substr(0, start.size() - remaining_.size() - 1);
            if (c != '\\') continue;
            if (remaining_.empty()) return std::nullopt;
            const char escaped = remaining_.front();
            remaining_.remove_prefix(1);
            if (escaped == 'u') {
                if (remaining_.size() < 4 || remaining_.substr(0, 4).find_first_not_of("0123456789abcdefABCDEF") !=
                    remaining_.npos) return std::nullopt;
                remaining_.remove_prefix(4);
            } else if (std::string_view("\"\\/bfnrt").find(escaped) == remaining_.npos) return std::nullopt;
        }
        return std::nullopt;
    }

    bool digits() {
        const auto length = remaining_.find_first_not_of("0123456789");
        if (length == 0 || remaining_.empty()) return false;
        remaining_.remove_prefix(length == remaining_.npos ? remaining_.size() : length);
        return true;
    }

    bool number() {
        if (remaining_.starts_with('-')) remaining_.remove_prefix(1);
        if (remaining_.starts_with('0')) remaining_.remove_prefix(1);
        else if (!digits()) return false;
        if (remaining_.starts_with('.')) {
            remaining_.remove_prefix(1);
            if (!digits()) return false;
        }
        if (remaining_.starts_with('e') || remaining_.starts_with('E')) {
            remaining_.remove_prefix(1);
            if (remaining_.starts_with('+') || remaining_.starts_with('-')) remaining_.remove_prefix(1);
            return digits();
        }
        return true;
    }

    bool object(unsigned depth, std::vector<Member>* fields = nullptr) {
        if (!take('{')) return false;
        if (take('}')) return true;
        do {
            whitespace();
            const auto start = remaining_;
            const auto key = string();
            if (!key || !take(':')) return false;
            whitespace();
            const auto valueStart = remaining_;
            if (!value(depth + 1)) return false;
            if (fields) {
                if (fields->size() >= 2048) return false;
                fields->push_back({*key, start.substr(0, start.size() - remaining_.size()),
                                   valueStart.substr(0, valueStart.size() - remaining_.size())});
            }
        } while (take(','));
        return take('}');
    }

    bool value(unsigned depth) {
        if (depth >= 96) return false;
        whitespace();
        if (remaining_.starts_with('{')) return object(depth);
        if (take('[')) {
            if (take(']')) return true;
            do {
                if (!value(depth + 1)) return false;
            } while (take(','));
            return take(']');
        }
        if (remaining_.starts_with('"')) return string().has_value();
        for (const std::string_view literal : {"null", "true", "false"}) {
            if (remaining_.starts_with(literal)) {
                remaining_.remove_prefix(literal.size());
                return true;
            }
        }
        return number();
    }

    std::string_view remaining_;
};

std::string_view trim_left(std::string_view value) {
    const auto start = value.find_first_not_of(" \t\r\n");
    return start == value.npos ? std::string_view{} : value.substr(start);
}

bool ad_member(std::string_view key) {
    return key == "adPlacements" || key == "playerAds" || key == "adSlots";
}

bool player_shape(const std::vector<Member>& fields) {
    return std::ranges::any_of(fields, [](const auto& field) {
        return field.key == "playabilityStatus" || field.key == "videoDetails" || field.key == "streamingData";
    });
}

std::optional<std::string> rewrite_json(std::string_view input, unsigned depth);

std::optional<std::string> rewrite_object(const std::vector<Member>& fields, unsigned depth, bool player) {
    bool changed = false;
    std::string rewritten = "{";
    constexpr std::array wrappers{"playerResponse", "endpoint", "watchEndpoint", "unserializedPrefetchData", "response"};
    for (const auto& field : fields) {
        if (player && ad_member(field.key)) {
            changed = true;
            continue;
        }
        if (rewritten.size() > 1) rewritten += ',';
        if (depth && std::ranges::find(wrappers, field.key) != wrappers.end()) {
            if (const auto replacement = rewrite_json(field.value, depth - 1)) {
                rewritten += field.text.substr(0, field.text.size() - field.value.size());
                rewritten += *replacement;
                changed = true;
                continue;
            }
        }
        rewritten += field.text;
    }
    rewritten += '}';
    if (!changed) return std::nullopt;
    return rewritten;
}

std::optional<std::string> rewrite_json(std::string_view input, unsigned depth) {
    JsonReader parser(input);
    if (trim_left(input).starts_with('{')) {
        const auto fields = parser.members();
        if (!fields || !trim_left(parser.tail()).empty()) return std::nullopt;
        return rewrite_object(*fields, depth, player_shape(*fields));
    }
    const auto items = parser.items();
    if (!depth || !items || !trim_left(parser.tail()).empty()) return std::nullopt;
    bool changed = false;
    std::string rewritten = "[";
    for (const auto entry : *items) {
        if (rewritten.size() > 1) rewritten += ',';
        if (const auto replacement = rewrite_json(entry, depth - 1)) {
            rewritten += *replacement;
            changed = true;
        } else {
            rewritten += entry;
        }
    }
    rewritten += ']';
    if (!changed) return std::nullopt;
    return rewritten;
}

bool prune_initial_script(std::string& response, std::size_t offset) {
    const std::string_view input = std::string_view(response).substr(offset);
    JsonReader parser(input);
    const auto fields = parser.members();
    if (!fields) return false;
    const auto tail = trim_left(parser.tail());
    if (!tail.starts_with(';') || !trim_left(tail.substr(1)).starts_with("</script>")) return false;
    const auto replacement = rewrite_object(*fields, 0, player_shape(*fields));
    if (!replacement) return false;
    response.replace(offset, parser.consumed(input), *replacement);
    return true;
}
} // namespace

YouTubePayload youtube_payload(std::string_view host, std::string_view method, std::string_view target) {
    if (std::ranges::find(playerHosts, host) == playerHosts.end()) return YouTubePayload::none;
    const auto path = target.substr(0, target.find('?'));
    constexpr std::array playerPaths{"/youtubei/v1/player", "/youtubei/v1/get_watch",
                                     "/youtubei/v1/next", "/youtubei/v1/resolve_url"};
    if (method == "POST" && std::ranges::find(playerPaths, path) != playerPaths.end()) return YouTubePayload::player;
    if (method == "GET" && path == "/playlist") return YouTubePayload::document;
    if (method == "GET" && host != "youtubei.googleapis.com" && (path == "/watch" || path.starts_with("/embed/") ||
        path.starts_with("/shorts/") || path.starts_with("/feed/") || path.starts_with("/@") ||
        path == "/results" || path == "/")) return YouTubePayload::document;
    return YouTubePayload::none;
}

bool prune_youtube_ads(std::string& response, YouTubePayload payload) {
    if (payload == YouTubePayload::player) {
        const auto input = trim_left(response);
        auto json = input;
        if (json.starts_with(")]}'")) json = trim_left(json.substr(4));
        const auto replacement = rewrite_json(json, 6);
        if (!replacement) return false;
        response.replace(static_cast<std::size_t>(json.data() - response.data()), json.size(), *replacement);
        return true;
    }
    if (payload != YouTubePayload::document) return false;
    std::size_t offset = 0;
    while ((offset = response.find(initialYouTubePlayer, offset)) != response.npos) {
        const auto start = response.rfind('<', offset);
        if (start != response.npos) {
            const auto tag = std::string_view(response).substr(start, offset - start);
            const auto opening = tag.find('>');
            if ((tag.starts_with("<script ") || tag.starts_with("<script>")) && opening != tag.npos &&
                trim_left(tag.substr(opening + 1)).empty() &&
                prune_initial_script(response, offset + initialYouTubePlayer.size())) {
                return true;
            }
        }
        offset += initialYouTubePlayer.size();
    }
    return false;
}

} // namespace fw3::guard
