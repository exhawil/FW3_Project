#include "youtube_player.hpp"
#include "host_name.hpp"

#include <libdeflate.h>

#include <algorithm>
#include <array>
#include <memory>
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
        while (!remaining_.empty()) {
            const char c = remaining_.front();
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n') break;
            remaining_.remove_prefix(1);
        }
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
        return field.value.starts_with('{') &&
            (field.key == "playabilityStatus" || field.key == "videoDetails" || field.key == "streamingData");
    });
}

std::vector<Member> object_fields(std::string_view object) {
    JsonReader reader(object);
    auto fields = reader.members();
    if (!fields || !trim_left(reader.tail()).empty()) return {};
    return std::move(*fields);
}

std::string_view member_value(const std::vector<Member>& fields, std::string_view key) {
    const auto member = std::ranges::find(fields, key, &Member::key);
    return member == fields.end() ? std::string_view{} : member->value;
}

std::string_view member_value(std::string_view object, std::string_view key) {
    return member_value(object_fields(object), key);
}

std::string_view player_json(std::string_view body) {
    auto json = trim_left(body);
    if (json.starts_with(")]}'")) json = trim_left(json.substr(4));
    return json;
}

std::string tune_watch_json(std::string_view body) {
    const auto root = trim_left(body);
    const auto player = member_value(root, "playerRequest");
    const auto video = member_value(player.empty() ? root : player, "videoId");
    const auto standardWatch = [](std::string_view playlist) {
        // YouTube attaches generated mixes to recommendations. Leave explicit playlists alone.
        return playlist.empty() || playlist.starts_with(R"("RD)");
    };
    if (video.size() != 13 || video.front() != '"' || video.back() != '"' ||
        video.substr(1, 11).find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != video.npos ||
        !standardWatch(member_value(root, "playlistId")) || !standardWatch(member_value(player, "playlistId"))) return {};
    const auto context = member_value(root, "context");
    if (member_value(member_value(context, "client"), "clientName") != R"("WEB")") return {};

    // YouTube currently recognizes this playback parameter on the desktop watch RPC.
    constexpr std::string_view parameter = R"("eAFgAQ")";
    struct Edit { std::size_t offset; std::size_t length; std::string_view text; };
    std::vector<Edit> edits;
    for (const auto object : {root, player, member_value(root, "playbackContext"), member_value(player, "playbackContext")}) {
        if (!object.starts_with('{')) continue;
        const auto existing = member_value(object, "params");
        if (!existing.empty()) {
            edits.push_back({static_cast<std::size_t>(existing.data() - body.data()), existing.size(), parameter});
        } else {
            const auto end = object.find_last_not_of(" \t\r\n");
            const auto empty = trim_left(object.substr(1, end - 1)).empty();
            edits.push_back({static_cast<std::size_t>(object.data() - body.data()) + end, 0,
                             empty ? R"("params":"eAFgAQ")" : R"(,"params":"eAFgAQ")"});
        }
    }
    std::ranges::sort(edits, std::greater{}, &Edit::offset);
    std::string modified(body);
    for (const auto& edit : edits) modified.replace(edit.offset, edit.length, edit.text);
    return modified;
}

std::optional<std::string> prune_reel_entries(std::string_view entries) {
    if (entries.find("\"isAd\"") == entries.npos) return std::nullopt;
    JsonReader reader(entries);
    const auto items = reader.items();
    if (!items || !trim_left(reader.tail()).empty()) return std::nullopt;
    bool changed = false;
    std::string result = "[";
    for (const auto item : *items) {
        const auto command = member_value(item, "command");
        const auto endpoint = member_value(command, "reelWatchEndpoint");
        const auto ad = member_value(endpoint, "adClientParams");
        if (member_value(ad, "isAd") == "true") {
            changed = true;
            continue;
        }
        if (result.size() > 1) result += ',';
        result += item;
    }
    if (!changed) return std::nullopt;
    result += ']';
    return result;
}

std::optional<std::string> restore_watch_audio(std::string_view config) {
    const auto audio = member_value(config, "audioConfig");
    JsonReader reader(audio);
    const auto fields = reader.members();
    if (!fields || !trim_left(reader.tail()).empty() || std::ranges::none_of(*fields, [](const Member& field) {
        return field.key == "muteOnStart" && field.value == "true";
    })) return std::nullopt;

    // The tuned playback context is also used for muted previews. Let the main player use its saved state.
    std::string rewritten = "{";
    for (const auto& field : *fields) {
        if (field.key == "muteOnStart") continue;
        if (rewritten.size() > 1) rewritten += ',';
        rewritten += field.text;
    }
    rewritten += '}';
    std::string result(config);
    result.replace(static_cast<std::size_t>(audio.data() - config.data()), audio.size(), rewritten);
    return result;
}

std::optional<std::string> rewrite_json(std::string_view input, unsigned depth, bool tunedWatch);

std::optional<std::string> rewrite_object(const std::vector<Member>& fields, unsigned depth, bool player, bool tunedWatch = false) {
    bool changed = false;
    std::string rewritten = "{";
    constexpr std::array wrappers{"playerResponse", "endpoint", "watchEndpoint", "unserializedPrefetchData", "response",
                                  "reelWatchSequenceResponse"};
    for (const auto& field : fields) {
        if (player && ad_member(field.key) && field.value.starts_with('[')) {
            changed = true;
            continue;
        }
        if (rewritten.size() > 1) rewritten += ',';
        std::optional<std::string> replacement;
        if (field.key == "entries") replacement = prune_reel_entries(field.value);
        else if (player && tunedWatch && field.key == "playerConfig") replacement = restore_watch_audio(field.value);
        else if (depth && std::ranges::find(wrappers, field.key) != wrappers.end()) replacement = rewrite_json(field.value, depth - 1, tunedWatch);
        if (replacement) {
            rewritten += field.text.substr(0, field.text.size() - field.value.size());
            rewritten += *replacement;
            changed = true;
        } else {
            rewritten += field.text;
        }
    }
    rewritten += '}';
    if (!changed) return std::nullopt;
    return rewritten;
}

// This is only a rejection test. The parser still checks the structure and scope of each key.
bool rewrite_candidate(std::string_view input, bool tunedWatch) {
    return input.find("\"adPlacements\"") != input.npos || input.find("\"playerAds\"") != input.npos ||
        input.find("\"adSlots\"") != input.npos || input.find("\"isAd\"") != input.npos ||
        (tunedWatch && input.find("\"muteOnStart\"") != input.npos);
}

std::optional<std::string> rewrite_json(std::string_view input, unsigned depth, bool tunedWatch) {
    if (!rewrite_candidate(input, tunedWatch)) return std::nullopt;
    JsonReader parser(input);
    if (trim_left(input).starts_with('{')) {
        const auto fields = parser.members();
        if (!fields || !trim_left(parser.tail()).empty()) return std::nullopt;
        return rewrite_object(*fields, depth, player_shape(*fields), tunedWatch);
    }
    const auto items = parser.items();
    if (!depth || !items || !trim_left(parser.tail()).empty()) return std::nullopt;
    bool changed = false;
    std::string rewritten = "[";
    for (const auto entry : *items) {
        if (rewritten.size() > 1) rewritten += ',';
        if (const auto replacement = rewrite_json(entry, depth - 1, tunedWatch)) {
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

bool rewrite_initial_json(std::string& response, std::size_t offset) {
    const auto end = response.find("</script>", offset);
    if (end == response.npos) return false;
    const auto input = std::string_view(response).substr(offset, end - offset);
    if (!rewrite_candidate(input, false)) return false;
    JsonReader parser(input);
    const auto fields = parser.members();
    if (!fields) return false;
    const auto tail = trim_left(parser.tail());
    // YouTube may append referrer metadata after the assignment in the same script.
    if (!tail.starts_with(';')) return false;
    const auto replacement = rewrite_object(*fields, 1, player_shape(*fields));
    if (!replacement) return false;
    response.replace(offset, parser.consumed(input), *replacement);
    return true;
}

std::optional<unsigned> hex_value(std::string_view text) {
    unsigned value = 0;
    for (const char c : text) {
        value *= 16;
        if (c >= '0' && c <= '9') value += c - '0';
        else if (c >= 'a' && c <= 'f') value += c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') value += c - 'A' + 10;
        else return std::nullopt;
    }
    return value;
}

void append_utf8(std::string& text, unsigned value) {
    if (value < 0x80) { text += static_cast<char>(value); return; }
    if (value >= 0x10000) {
        text += static_cast<char>(0xf0 | (value >> 18));
        text += static_cast<char>(0x80 | ((value >> 12) & 0x3f));
    } else if (value >= 0x800) {
        text += static_cast<char>(0xe0 | (value >> 12));
    } else {
        text += static_cast<char>(0xc0 | (value >> 6));
        text += static_cast<char>(0x80 | (value & 0x3f));
        return;
    }
    text += static_cast<char>(0x80 | ((value >> 6) & 0x3f));
    text += static_cast<char>(0x80 | (value & 0x3f));
}

bool rewrite_encoded_reels(std::string& response, std::size_t offset) {
    const auto input = std::string_view(response).substr(offset);
    if (!input.starts_with('\'')) return false;
    std::string json;
    for (std::size_t i = 1; i < input.size(); ++i) {
        const auto c = input[i];
        if (c == '\'') {
            const auto tail = trim_left(input.substr(i + 1));
            if (!tail.starts_with(';') || !trim_left(tail.substr(1)).starts_with("</script>")) return false;
            const auto rewritten = rewrite_json(json, 2, false);
            if (!rewritten) return false;
            std::string literal = "'";
            constexpr std::string_view hex = "0123456789abcdef";
            for (const unsigned char byte : *rewritten) {
                if (byte == '<' || byte == '\'' || byte == '\\' || byte < 32) {
                    literal += "\\x";
                    literal += hex[byte >> 4];
                    literal += hex[byte & 15];
                } else literal += static_cast<char>(byte);
            }
            literal += '\'';
            response.replace(offset, i + 1, literal);
            return true;
        }
        if (c != '\\') {
            if (c == '\n' || c == '\r') return false;
            json += c;
            continue;
        }
        if (++i == input.size()) return false;
        const auto escape = input[i];
        if (escape == '\\' || escape == '\'' || escape == '"' || escape == '/') { json += escape; continue; }
        const unsigned length = escape == 'x' ? 2 : escape == 'u' ? 4 : 0;
        if (!length || input.size() - i <= length) return false;
        auto value = hex_value(input.substr(i + 1, length));
        if (!value) return false;
        i += length;
        if (*value >= 0xd800 && *value <= 0xdfff) {
            if (*value > 0xdbff || input.size() - i <= 6 || input.substr(i + 1, 2) != "\\u") return false;
            const auto low = hex_value(input.substr(i + 3, 4));
            if (!low || *low < 0xdc00 || *low > 0xdfff) return false;
            value = 0x10000 + ((*value - 0xd800) << 10) + (*low - 0xdc00);
            i += 6;
        }
        append_utf8(json, *value);
    }
    return false;
}

bool prune_initial_assignment(std::string& response, std::string_view marker, bool encoded) {
    std::size_t offset = 0;
    while ((offset = response.find(marker, offset)) != response.npos) {
        const auto start = response.rfind('<', offset);
        if (start != response.npos) {
            const auto tag = std::string_view(response).substr(start, offset - start);
            const auto opening = tag.find('>');
            if ((tag.starts_with("<script ") || tag.starts_with("<script>")) && opening != tag.npos &&
                trim_left(tag.substr(opening + 1)).empty()) {
                const auto data = offset + marker.size();
                if ((encoded && rewrite_encoded_reels(response, data)) || rewrite_initial_json(response, data)) return true;
            }
        }
        offset += marker.size();
    }
    return false;
}
} // namespace

YouTubePayload youtube_payload(std::string_view host, std::string_view method, std::string_view target) {
    if (std::ranges::find(playerHosts, host) == playerHosts.end()) return YouTubePayload::none;
    const auto path = target.substr(0, target.find('?'));
    constexpr std::array playerPaths{"/youtubei/v1/player", "/youtubei/v1/get_watch",
                                     "/youtubei/v1/next", "/youtubei/v1/resolve_url", "/youtubei/v1/reel/reel_item_watch"};
    if (method == "POST" && std::ranges::find(playerPaths, path) != playerPaths.end()) return YouTubePayload::player;
    if ((method == "GET" || method == "POST") && path == "/youtubei/v1/reel/reel_watch_sequence") return YouTubePayload::player;
    if (method == "GET" && path == "/playlist") return YouTubePayload::document;
    if (method == "GET" && host != "youtubei.googleapis.com" && path.starts_with("/shorts/")) return YouTubePayload::shortsDocument;
    if (method == "GET" && host != "youtubei.googleapis.com" && (path == "/watch" || path.starts_with("/embed/") ||
        path.starts_with("/feed/") || path.starts_with("/@") ||
        path == "/results" || path == "/")) return YouTubePayload::document;
    return YouTubePayload::none;
}

bool is_youtube_resource_host(std::string_view host) {
    return std::ranges::find(playerHosts, host) != playerHosts.end() || domain_matches(host, "ytimg.com") ||
        host == "yt3.ggpht.com" || host == "yt3.googleusercontent.com";
}

bool prune_youtube_ads(std::string& response, YouTubePayload payload, bool tunedWatch) {
    if (payload == YouTubePayload::player) {
        const auto json = player_json(response);
        const auto replacement = rewrite_json(json, 6, tunedWatch);
        if (!replacement) return false;
        response.replace(static_cast<std::size_t>(json.data() - response.data()), json.size(), *replacement);
        return true;
    }
    if (!youtube_document(payload)) return false;
    const bool prunedPlayer = prune_initial_assignment(response, initialYouTubePlayer, false);
    const bool prunedReels = payload == YouTubePayload::shortsDocument && prune_initial_assignment(response, initialYouTubeReels, true);
    return prunedPlayer || prunedReels;
}

static std::string decode_watch_request(std::string_view body) {
    const std::unique_ptr<libdeflate_decompressor, decltype(&libdeflate_free_decompressor)> decompressor(
        libdeflate_alloc_decompressor(), libdeflate_free_decompressor);
    if (!decompressor) return {};
    std::string decoded(128 * 1024, '\0');
    std::size_t consumed = 0;
    std::size_t written = 0;
    if (libdeflate_gzip_decompress_ex(decompressor.get(), body.data(), body.size(), decoded.data(), decoded.size(),
                                     &consumed, &written) != LIBDEFLATE_SUCCESS || consumed != body.size()) return {};
    decoded.resize(written);
    return decoded;
}

static std::string encode_watch_request(std::string_view body) {
    const std::unique_ptr<libdeflate_compressor, decltype(&libdeflate_free_compressor)> compressor(
        libdeflate_alloc_compressor(1), libdeflate_free_compressor);
    if (!compressor) return {};
    std::string encoded(libdeflate_gzip_compress_bound(compressor.get(), body.size()), '\0');
    const auto written = libdeflate_gzip_compress(compressor.get(), body.data(), body.size(), encoded.data(), encoded.size());
    encoded.resize(written);
    return encoded;
}

std::string tune_youtube_watch_request(std::string_view body, bool gzip) {
    const auto decoded = gzip ? decode_watch_request(body) : std::string{};
    const auto modified = tune_watch_json(gzip ? std::string_view(decoded) : body);
    return gzip && !modified.empty() ? encode_watch_request(modified) : modified;
}

bool playable_youtube_watch_response(std::string_view body) {
    const auto json = player_json(body);
    const auto playable = [](std::string_view object) {
        auto player = object_fields(object);
        const auto response = member_value(player, "playerResponse");
        if (!response.empty()) player = object_fields(response);
        if (member_value(member_value(player, "playabilityStatus"), "status") != R"("OK")") return false;
        const auto streams = object_fields(member_value(player, "streamingData"));
        const auto abr = member_value(streams, "serverAbrStreamingUrl");
        const auto hasFormats = [](std::string_view formats) {
            return formats.starts_with('[') && trim_left(formats.substr(1)).starts_with('{');
        };
        return (abr.starts_with('"') && abr.size() > 2) || hasFormats(member_value(streams, "formats")) ||
            hasFormats(member_value(streams, "adaptiveFormats"));
    };
    if (!json.starts_with('[')) return playable(json);
    JsonReader reader(json);
    const auto batch = reader.items();
    return batch && trim_left(reader.tail()).empty() && std::ranges::any_of(*batch, playable);
}

YouTubeWatchRequests split_youtube_watch_request(std::string_view original, std::string_view tuned, bool gzip) {
    const auto originalJson = gzip ? decode_watch_request(original) : std::string{};
    const auto tunedJson = gzip ? decode_watch_request(tuned) : std::string{};
    JsonReader reader(gzip ? std::string_view(originalJson) : original);
    JsonReader tunedReader(gzip ? std::string_view(tunedJson) : tuned);
    const auto fields = reader.members();
    const auto tunedFields = tunedReader.members();
    if (!fields || !tunedFields || !trim_left(reader.tail()).empty() || !trim_left(tunedReader.tail()).empty()) return {};
    const auto player = std::ranges::find(*fields, "playerRequest", &Member::key);
    const auto next = std::ranges::find(*fields, "watchNextRequest", &Member::key);
    if (player == fields->end() || next == fields->end()) return {};
    const auto video = member_value(player->value, "videoId");
    if (video.empty() || video != member_value(next->value, "videoId") ||
        std::ranges::count(*fields, "playerRequest", &Member::key) != 1 ||
        std::ranges::count(*fields, "watchNextRequest", &Member::key) != 1) return {};
    const auto without = [&](const std::vector<Member>& source, std::string_view key) {
        std::string request = "{";
        for (const auto& field : source) {
            if (field.key == key) continue;
            if (request.size() > 1) request += ',';
            request += field.text;
        }
        request += '}';
        return gzip ? encode_watch_request(request) : request;
    };
    return {without(*tunedFields, "watchNextRequest"), without(*fields, "playerRequest")};
}

std::string youtube_watch_reply_item(std::string_view body, bool player) {
    JsonReader reader(player_json(body));
    const auto batch = reader.items();
    if (!batch || !trim_left(reader.tail()).empty()) return {};
    for (const auto item : *batch) {
        if (player ? !member_value(item, "playerResponse").empty() && playable_youtube_watch_response(item)
                   : member_value(item, "watchNextResponse").starts_with('{')) {
            auto filtered = std::string(item);
            (void)prune_youtube_ads(filtered, YouTubePayload::player, player);
            return filtered;
        }
    }
    return {};
}

} // namespace fw3::guard
