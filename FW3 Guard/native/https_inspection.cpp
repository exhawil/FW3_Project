#include "https_inspection.hpp"
#include "activity.hpp"
#include "accelerator.hpp"
#include "resource_schedule.hpp"
#include "filtered_head.hpp"
#include <unordered_map>
#include "ai_detection.hpp"
#include "browser_compatibility.hpp"
#include "adblock_detection.hpp"
#include "cloudflare_dns.hpp"
#include "host_name.hpp"
#include "youtube_player.hpp"

#include <ws2tcpip.h>
#include <winhttp.h>
#include <bcrypt.h>
#include "download_scan.hpp"

#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <semaphore>
#include <condition_variable>
#include <utility>

namespace fw3::guard {
namespace {

using HttpHandle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
std::atomic<std::shared_ptr<CloudflareDns>> inspectionResolver;
std::atomic<bool> inspectionDetectorGuard = false;

constexpr std::size_t maxRequestHeader = 16384;
constexpr std::size_t maxDocumentHead = 256 * 1024;
constexpr std::size_t maxYouTubeDocumentPrefix = 1536 * 1024;
constexpr std::size_t maxYouTubePlayer = 2 * 1024 * 1024;

struct WatchTiming {
    using Clock = std::chrono::steady_clock;
    Clock::time_point start = Clock::now();
    int elapsed() const { return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count()); }
    int dns = 0, request = 0, sending = 0, sent = 0, headers = 0, first = 0, body = 0, filtered = 0, published = 0;
    unsigned protocol = 0, attempts = 0;
    unsigned long bytes = 0;
    bool tuned = false;
};

// Use the page's ad-slot containers so the hidden content takes up no space.
constexpr std::string_view naverHomeStyle = R"CSS(<style id="fw3-guard-naver">
#ad_premium_area, #ad_timeboard, #veta_time2, #da_public_left, #da_public_right,
[class*="Layout-module__type_ad_"],
[class^="Layout-module__banner_area_"]:has(> iframe[src*=".veta.naver.com/"]),
#root [class^="Layout-module__content_area_"]:has(> [id^="pc-main-ad-div-"]),
[id^="pc-main-ad-div-"],
#topSearchWrap a.link_headline:is([href^="https://siape.veta.naver.com/"],
  :has(img[src^="https://ssl.pstatic.net/melona/libs/"])),
#whale-banner, .banner_download[aria-label="웨일 브라우저 설치 안내"],
#shortcutArea .shortcut_item:has(> a[href*=".veta.naver.com/"] > i.ico_ad) {
  display: none !important;
}
#root #newsstand { margin-top: 0 !important; }
)CSS";

std::string naver_home_style(const FilterPolicy& policy) {
    std::string style(naverHomeStyle);
    if (policy.connect_action("shopsquare.naver.com") == ConnectAction::block) {
        style += R"CSS(#shopping:has(> iframe[src^="https://shopsquare.naver.com/"]) { display: none !important; }
)CSS";
    }
    if (policy.connect_action("recoshopping.naver.com") == ConnectAction::block) {
        style += R"CSS([class^="Layout-module__banner_area_"]:has(> iframe[src^="https://recoshopping.naver.com/"]) { display: none !important; }
)CSS";
    }
    style += "</style>";
    return style;
}

struct Request {
    std::string_view method;
    std::string_view target;
    std::string_view headers;
    std::string_view firstBodyBytes;
};

class PlainStream {
public:
    explicit PlainStream(SOCKET socket) : socket_(socket) {}
    bool read(std::string& input) const {
        std::array<char, 16384> buffer{};
        const auto received = recv(socket_, buffer.data(), static_cast<int>(buffer.size()), 0);
        if (received <= 0) return false;
        input.append(buffer.data(), static_cast<std::size_t>(received));
        return true;
    }
    bool write(std::string_view bytes) const {
        while (!bytes.empty()) {
            const auto count = static_cast<int>(std::min<std::size_t>(bytes.size(), 32768));
            const auto sent = send(socket_, bytes.data(), count, 0);
            if (sent <= 0) return false;
            bytes.remove_prefix(static_cast<std::size_t>(sent));
        }
        return true;
    }
private:
    SOCKET socket_;
};

Request parse_request(std::string_view bytes) {
    const auto lineEnd = bytes.find("\r\n");
    const auto headerEnd = bytes.find("\r\n\r\n");
    if (lineEnd == bytes.npos || headerEnd == bytes.npos || headerEnd + 4 > maxRequestHeader) return {};
    const auto line = bytes.substr(0, lineEnd);
    const auto firstSpace = line.find(' ');
    if (firstSpace == line.npos) return {};
    const auto secondSpace = line.find(' ', firstSpace + 1);
    if (secondSpace == line.npos || line.substr(secondSpace + 1) != "HTTP/1.1") return {};
    const auto target = line.substr(firstSpace + 1, secondSpace - firstSpace - 1);
    if (!target.starts_with('/') || target.starts_with("//") || target.find_first_of("#\\") != target.npos ||
        !std::ranges::all_of(target, [](unsigned char c) { return c > 32 && c < 127; })) return {};
    const auto method = line.substr(0, firstSpace);
    constexpr std::array<std::string_view, 7> methods{"GET", "HEAD", "POST", "PUT", "PATCH", "DELETE", "OPTIONS"};
    if (std::ranges::find(methods, method) == methods.end()) return {};
    const auto headerBytes = headerEnd == lineEnd ? 0 : headerEnd - lineEnd;
    return {method, target, bytes.substr(lineEnd + 2, headerBytes), bytes.substr(headerEnd + 4)};
}

bool hop_header(std::string_view name) {
    return name == "connection" || name == "keep-alive" || name == "proxy-connection" ||
           name == "proxy-authenticate" || name == "proxy-authorization" || name == "te" ||
           name == "trailer" || name == "transfer-encoding" || name == "upgrade";
}

bool valid_header_line(std::string_view line, std::size_t colon) {
    return colon != line.npos && colon != 0 &&
        std::ranges::all_of(line.substr(0, colon), [](unsigned char c) {
            constexpr std::string_view tokenPunctuation = "!#$%&'*+-.^_`|~";
            return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                tokenPunctuation.find(c) != tokenPunctuation.npos;
        }) &&
        std::ranges::all_of(line.substr(colon + 1), [](unsigned char c) { return c == '\t' || (c >= 32 && c < 127); });
}

struct RequestHeaders {
    std::wstring forwarded;
    std::string initiator;
    ResourceType resource = ResourceType::unknown;
    RequestParty party = RequestParty::unknown;
    DWORD bodyBytes = 0;
    bool expectContinue = false;
    bool acceptsDocument = false, browserNavigation = false, compatibilityGet = false;
    bool classicScript = false, closeAfter = false;
    bool privateRequest = false;
    bool rangeRequest = false;
    bool jsonBody = false;
    bool signedBody = false;
    std::string contentEncoding;
};

bool representation_bound_header(std::string_view name);

std::string_view trim_header_value(std::string_view value) {
    const auto first = value.find_first_not_of(" \t");
    return first == value.npos ? std::string_view{} : value.substr(first, value.find_last_not_of(" \t") - first + 1);
}

bool clean_naver_home(const ConnectRequest& connect, const Request& request) {
    return connect.host == "www.naver.com" && request.method == "GET" &&
           request.target.substr(0, request.target.find('?')) == "/";
}

std::optional<RequestHeaders> make_upstream_headers(std::string_view input, const ConnectRequest& connect,
                                                    bool get, bool naverHome, YouTubePayload videoPayload, bool inspect) {
    std::vector<std::pair<std::string, std::string_view>> fields;
    std::vector<std::string> connectionHeaders;
    RequestHeaders result;
    bool lengthSeen = false;
    bool hostSeen = false;
    std::string destination;
    std::string fetchMode;
    std::string origin;
    bool acceptsHtml = false, activated = false, authorization = false;
    while (!input.empty()) {
        const auto end = input.find("\r\n");
        if (end == input.npos) return std::nullopt;
        const auto line = input.substr(0, end);
        input.remove_prefix(end + 2);
        const auto colon = line.find(':');
        if (!valid_header_line(line, colon)) return std::nullopt;
        const auto name = ascii_lower(line.substr(0, colon));
        auto value = trim_header_value(line.substr(colon + 1));
        if (name == "transfer-encoding" || name == "upgrade") return std::nullopt;
        if (name == "host") {
            if (hostSeen) return std::nullopt;
            const auto authority = ascii_lower(value);
            if (authority != connect.host && authority != connect.host + ":" + std::to_string(connect.port)) {
                return std::nullopt;
            }
            hostSeen = true;
        } else if (name == "content-length") {
            if (lengthSeen || value.empty()) return std::nullopt;
            const auto [endValue, error] = std::from_chars(value.data(), value.data() + value.size(), result.bodyBytes);
            if (error != std::errc{} || endValue != value.data() + value.size()) return std::nullopt;
            lengthSeen = true;
        } else if (name == "expect") {
            if (result.expectContinue || ascii_lower(value) != "100-continue") return std::nullopt;
            result.expectContinue = true;
        } else if (name == "connection") {
            while (!value.empty()) {
                const auto separator = value.find(',');
                connectionHeaders.push_back(ascii_lower(trim_header_value(value.substr(0, separator))));
                if (separator == value.npos) break;
                value.remove_prefix(separator + 1);
            }
        } else if (!hop_header(name) && name != "alt-used") {
            if (name == "sec-fetch-user" && value == "?1") activated = true;
            if (name == "authorization") authorization = true;
            if (name == "sec-fetch-dest") destination = ascii_lower(value);
            if (name == "sec-fetch-mode") fetchMode = ascii_lower(value);
            if (name == "sec-fetch-site") {
                if (value == "same-origin" || value == "same-site" || value == "none") result.party = RequestParty::first;
                else if (value == "cross-site") result.party = RequestParty::third;
            }
            if (name == "referer") result.initiator = filter_initiator(value);
            if (name == "authorization" || name == "cookie" || name == "sec-gpc" ||
                (name == "referer" && detection::running() &&
                 (!value.starts_with("https://") || result.initiator.empty() || value.size()<=8+result.initiator.size() ||
                  !detection::eligible(result.initiator,connect.host,value.substr(8+result.initiator.size())))))
                result.privateRequest = true;
            if (name == "origin") origin = filter_initiator(value);
            if (name == "accept") acceptsHtml = ascii_lower(value).find("text/html") != std::string::npos;
            if (name == "range" || name == "if-range") result.rangeRequest = true;
            fields.emplace_back(name, line);
        }
    }
    if (!hostSeen) return std::nullopt;
    if (result.initiator.empty()) result.initiator = std::move(origin);
    if (result.party == RequestParty::unknown && !result.initiator.empty() && result.initiator == connect.host)
        result.party = RequestParty::first;
    result.compatibilityGet = get && !result.bodyBytes && !result.expectContinue && !result.rangeRequest && !authorization;
    result.browserNavigation = retryable_navigation(get ? "GET" : "", destination, fetchMode, activated,
        result.bodyBytes != 0 || result.expectContinue, result.rangeRequest, authorization);
    result.closeAfter=std::ranges::find(connectionHeaders,"close")!=connectionHeaders.end();
    result.resource = filter_resource(destination, fetchMode);
    result.classicScript = get && destination == "script" && fetchMode == "no-cors";
    result.acceptsDocument = get && (destination == "document" || destination == "iframe" ||
        destination == "frame" || (destination.empty() && (acceptsHtml || naverHome ||
                                                           youtube_document(videoPayload))));
    if (result.resource == ResourceType::unknown && result.acceptsDocument) result.resource = ResourceType::document;
    const bool transform = inspect && (result.acceptsDocument || videoPayload != YouTubePayload::none);
    for (const auto& [name, line] : fields) {
        if (std::ranges::find(connectionHeaders, name) != connectionHeaders.end()) continue;
        const auto value = trim_header_value(line.substr(line.find(':') + 1));
        if (name == "content-type") {
            result.jsonBody = ascii_lower(trim_header_value(value.substr(0, value.find(';')))) == "application/json";
        } else if (name == "content-encoding") {
            result.contentEncoding = result.contentEncoding.empty() ? ascii_lower(value) : "unsupported";
        }
        if (representation_bound_header(name)) result.signedBody = true;
        if (transform && (name == "accept-encoding" || name == "if-none-match" || name == "if-modified-since")) continue;
        result.forwarded.append(line.begin(), line.end());
        result.forwarded += L"\r\n";
    }
    if (transform) result.forwarded += L"Accept-Encoding: identity\r\n";
    return result;
}

void reply(auto& stream, std::string_view status, bool blocked = false) {
    std::string response = "HTTP/1.1 ";
    response.append(status);
    response += "\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Length: 0\r\n";
    if (blocked) response += "X-FW3-Guard: blocked\r\n";
    response += "\r\n";
    stream.write(response);
}

bool representation_bound_header(std::string_view name) {
    return name == "content-range" || name == "digest" || name == "content-digest" || name == "repr-digest" ||
           name == "signature" || name == "signature-input" || name == "content-md5";
}

bool can_clean_response(std::string_view headers, bool json) {
    if (!headers.starts_with("HTTP/1.1 200 ") && !headers.starts_with("HTTP/2 200 ")) return false;
    bool expectedType = false;
    while (!headers.empty()) {
        const auto end = headers.find("\r\n");
        if (end == 0 || end == headers.npos) break;
        const auto line = headers.substr(0, end);
        headers.remove_prefix(end + 2);
        const auto colon = line.find(':');
        if (colon == line.npos) continue;
        const auto name = ascii_lower(line.substr(0, colon));
        const auto value = ascii_lower(trim_header_value(line.substr(colon + 1)));
        if (name == "content-type") {
            const auto media = json ? std::string_view("application/json") : std::string_view("text/html");
            expectedType = trim_header_value(value.substr(0, value.find(';'))) == media &&
                (value.find("charset") == value.npos || value.find("charset=utf-8") != value.npos ||
                 value.find("charset=\"utf-8\"") != value.npos);
        } else if ((name=="cache-control" && value.find("no-transform")!=value.npos) ||
                   (name == "cf-mitigated" && value == "challenge") ||
                   (name == "content-encoding" && value != "identity") ||
                   name == "content-disposition" || representation_bound_header(name)) {
            return false;
        }
    }
    return expectedType;
}

constexpr std::string_view stylesheetPrefix = "/.well-known/fw3-guard/styles/";

struct GeneratedStylesheet {
    std::string css;
    std::string path;
};

bool has_generated_stylesheet(std::string_view host) {
    return webCache.active() || host == "www.youtube.com" || host == "www.naver.com";
}

std::shared_ptr<const GeneratedStylesheet> generated_stylesheet(const FilterPolicy& policy, std::string_view host,
                                                               std::string_view requestedPath = {}) {
    if (!policy.downloaded() || !has_generated_stylesheet(host)) return {};
    struct CachedStylesheet {
        YouTubeOptions youtube;
        std::weak_ptr<const DownloadedRules> rules;
        std::shared_ptr<const GeneratedStylesheet> sheet;
        std::shared_ptr<const GeneratedStylesheet> previous;
    };
    static std::mutex mutex;
    static std::unordered_map<std::string,CachedStylesheet> cache;
    const std::lock_guard lock(mutex);
    const std::string name(host);
    if (cache.size()>=64 && !cache.contains(name)) cache.erase(cache.begin());
    auto& entry = cache[name];
    if (entry.rules.lock()==policy.downloaded() && entry.youtube==policy.youtube() && !requestedPath.empty()) {
        for (const auto& sheet : {entry.sheet, entry.previous}) {
            if (sheet && sheet->path == requestedPath) return sheet;
        }
    }
    if (entry.rules.lock() == policy.downloaded() && entry.youtube == policy.youtube()) return entry.sheet;
    auto sheet = std::make_shared<GeneratedStylesheet>();
    sheet->css = policy.element_style(host);
    std::array<BYTE, 32> digest{};
    if (!sheet->css.empty() && !BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
        reinterpret_cast<PUCHAR>(sheet->css.data()), static_cast<ULONG>(sheet->css.size()), digest.data(),
        static_cast<ULONG>(digest.size()))) {
        constexpr std::string_view hex = "0123456789abcdef";
        sheet->path = stylesheetPrefix;
        for (const auto byte : digest) {
            sheet->path += hex[byte >> 4];
            sheet->path += hex[byte & 15];
        }
        sheet->path += ".css";
    }
    if (!entry.sheet || entry.sheet->path != sheet->path) entry.previous = std::move(entry.sheet);
    entry.youtube = policy.youtube();
    entry.rules = policy.downloaded();
    entry.sheet = sheet;
    return sheet;
}

bool may_link_stylesheet(std::string_view headers) {
    for (auto end = headers.find("\r\n"); end != headers.npos; end = headers.find("\r\n")) {
        const auto line = headers.substr(0, end);
        if (line.empty()) break;
        const auto colon = line.find(':');
        if (ascii_lower(line.substr(0, colon)) == "content-security-policy") {
            const auto policy = ascii_lower(line.substr(colon + 1));
            if (policy.find("style-src") != policy.npos || policy.find("default-src") != policy.npos) return false;
        }
        headers.remove_prefix(end + 2);
    }
    return true;
}

std::string style_hashes(std::string_view markup) {
    BCRYPT_ALG_HANDLE raw = nullptr;
    if (BCryptOpenAlgorithmProvider(&raw, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) return {};
    const auto close = [](void* handle) { BCryptCloseAlgorithmProvider(handle, 0); };
    const std::unique_ptr<void, decltype(close)> algorithm(raw, close);
    std::string hashes;
    while (!markup.empty()) {
        const auto start = markup.find('>');
        const auto end = markup.find("</style>");
        if (!markup.starts_with("<style ") || start == markup.npos || end == markup.npos || start >= end) return {};
        const auto css = markup.substr(start + 1, end - start - 1);
        std::array<BYTE, 32> hash{};
        if (BCryptHash(algorithm.get(), nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(css.data())),
                       static_cast<ULONG>(css.size()), hash.data(), static_cast<ULONG>(hash.size()))) return {};
        char base64[45]{};
        DWORD length = sizeof(base64);
        if (!CryptBinaryToStringA(hash.data(), static_cast<DWORD>(hash.size()), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                                  base64, &length)) return {};
        hashes += " 'sha256-";
        hashes += base64;
        hashes += '\'';
        markup.remove_prefix(end + sizeof("</style>") - 1);
    }
    return hashes;
}

std::string allow_guard_styles(std::string_view policies, std::string_view hashes) {
    std::string result;
    for (;;) {
        const auto comma = policies.find(',');
        const auto policy = policies.substr(0, comma);
        auto rest = policy;
        std::optional<std::string_view> element, style, fallback;
        while (!rest.empty()) {
            const auto separator = rest.find(';');
            const auto directive = trim_header_value(rest.substr(0, separator));
            const auto split = directive.find_first_of(" \t");
            const auto name = ascii_lower(directive.substr(0, split));
            const auto sources = split == directive.npos ? directive.substr(directive.size()) : directive.substr(split);
            if (name == "style-src-elem" && !element) element = sources;
            if (name == "style-src" && !style) style = sources;
            if (name == "default-src" && !fallback) fallback = sources;
            if (separator == rest.npos) break;
            rest.remove_prefix(separator + 1);
        }
        const auto effective = element ? element : style ? style : fallback;
        if (effective && !(effective->find("'unsafe-inline'") != effective->npos &&
            effective->find("'nonce-") == effective->npos && effective->find("'sha") == effective->npos)) {
            if (element) {
                const auto at = static_cast<std::size_t>(element->data() - policy.data()) + element->size();
                result.append(policy.substr(0, at));
                result.append(hashes);
                result.append(policy.substr(at));
            } else {
                result.append(policy);
                result += "; style-src-elem";
                result.append(*effective);
                result.append(hashes);
            }
        } else {
            result.append(policy);
        }
        if (comma == policies.npos) return result;
        result += ',';
        policies.remove_prefix(comma + 1);
    }
}

// Accept a document's prologue and real head boundary. Script data and HTML
// comments can contain strings resembling tags.
std::size_t head_end(std::string_view html) {
    std::size_t cursor = 0;
    bool opened = false;
    while ((cursor = html.find('<', cursor)) != html.npos) {
        if (cursor + 1 == html.size()) return html.npos;
        if (html.substr(cursor).starts_with("<!--")) {
            cursor = html.find("-->", cursor + 4);
            if (cursor == html.npos) return html.npos;
            cursor += 3;
            continue;
        }
        const auto nameEnd = html.find_first_of(" \t\r\n/>", cursor + (html[cursor + 1] == '/' ? 2 : 1));
        if (nameEnd == html.npos) return html.npos;
        const auto tag = html.substr(cursor + 1, nameEnd - cursor - 1);
        auto end = nameEnd;
        char quote = 0;
        for (; end < html.size(); ++end) {
            const char c = html[end];
            if (quote) {
                if (c == quote) quote = 0;
            } else if (c == '\'' || c == '"') quote = c;
            else if (c == '>') break;
        }
        if (end == html.size()) return html.npos;
        if (tag == "/head" && opened) return cursor;
        if (tag == "body" || tag == "template" || tag == "noscript") return html.npos;
        if (tag == "head") opened = true;
        cursor = end + 1;
        if (tag == "script" || tag == "style" || tag == "title") {
            const std::string close = "</" + std::string(tag);
            for (;;) {
                cursor = html.find(close, cursor);
                if (cursor == html.npos || cursor + close.size() >= html.size()) return html.npos;
                if (std::string_view(" \t\r\n>").find(html[cursor + close.size()]) != html.npos) break;
                cursor += close.size();
            }
        }
    }
    return html.npos;
}

std::string read_upstream_headers(HINTERNET request) {
    DWORD bytes = 0;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX,
                        nullptr, &bytes, WINHTTP_NO_HEADER_INDEX);
    if (bytes < sizeof(wchar_t) || bytes > 64 * 1024 || bytes % sizeof(wchar_t)) return {};
    std::wstring raw(bytes / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX,
                             raw.data(), &bytes, WINHTTP_NO_HEADER_INDEX)) return {};
    raw.resize(bytes / sizeof(wchar_t));
    if (!std::ranges::all_of(raw, [](wchar_t c) { return c <= 255; })) return {};
    std::string narrow;
    narrow.reserve(raw.size());
    for (const auto character : raw) narrow.push_back(static_cast<char>(character));
    return narrow;
}

} // namespace

BlockDecision site_response(std::string_view headers, bool navigation) {
    const auto statusLine = headers.substr(0, headers.find("\r\n"));
    const auto space = statusLine.find(' ');
    if (space == statusLine.npos) return {};
    const auto status = statusLine.substr(space + 1);
    if (status != "403" && !status.starts_with("403 ")) return {};
    bool cloudflare = false;
    while (!headers.empty()) {
        const auto end = headers.find("\r\n");
        if (end == headers.npos || end == 0) break;
        const auto line = headers.substr(0, end);
        headers.remove_prefix(end + 2);
        const auto colon = line.find(':');
        if (colon == line.npos) continue;
        const auto name = ascii_lower(line.substr(0, colon));
        const auto value = trim_header_value(line.substr(colon + 1));
        if (name == "cf-mitigated" && ascii_lower(value) == "challenge") {
            return {BlockReason::siteDenied, "Cloudflare HTTP 403", "Cloudflare challenge"};
        }
        if (name == "cf-ray" || (name == "server" && ascii_lower(value) == "cloudflare")) cloudflare = true;
    }
    if (!navigation && !cloudflare) return {};
    return {BlockReason::siteDenied, cloudflare ? "Cloudflare HTTP 403" : "HTTP 403", "Server response"};
}

namespace {

bool needs_identity_response(std::string_view headers) {
    if (headers.starts_with("HTTP/1.1 206 ") || headers.starts_with("HTTP/2 206 ")) return true;
    for (auto end = headers.find("\r\n"); end != headers.npos; end = headers.find("\r\n")) {
        const auto line = headers.substr(0, end);
        if (line.empty()) break;
        const auto colon = line.find(':');
        if (representation_bound_header(ascii_lower(line.substr(0, colon)))) return true;
        headers.remove_prefix(end + 2);
    }
    return false;
}

bool style_changes_policy(std::string_view headers, std::string_view hashes) {
    if (hashes.empty()) return false;
    for (auto end = headers.find("\r\n"); end != headers.npos; end = headers.find("\r\n")) {
        const auto line = headers.substr(0, end);
        if (line.empty()) break;
        const auto colon = line.find(':');
        if (ascii_lower(line.substr(0, colon)) == "content-security-policy") {
            const auto policy = line.substr(colon + 1);
            if (allow_guard_styles(policy, hashes) != policy) return true;
        }
        headers.remove_prefix(end + 2);
    }
    return false;
}

std::string downstream_headers(std::string_view headers, bool cleaned, std::string_view hashes, bool decompressionEnabled,
                               std::string_view stylesheetUrl = {}) {
    const auto firstEnd = headers.find("\r\n");
    const auto statusSpace = headers.substr(0, firstEnd).find(' ');
    if (firstEnd == headers.npos || statusSpace == headers.npos) return {};
    std::string outgoing("HTTP/1.1");
    outgoing.append(headers.substr(statusSpace, firstEnd - statusSpace));
    outgoing += "\r\n";
    headers.remove_prefix(firstEnd + 2);
    while (!headers.empty()) {
        const auto end = headers.find("\r\n");
        if (end == 0 || end == headers.npos) break;
        const auto line = headers.substr(0, end);
        const auto colon = line.find(':');
        if (colon == line.npos || !valid_header_line(line, colon)) return {};
        const auto name = ascii_lower(line.substr(0, colon));
        const bool invalidated = cleaned && (name == "content-length" || name == "etag" || name == "last-modified" ||
                                            name == "cache-control" || name == "expires" || name == "accept-ranges");
        if (cleaned && !hashes.empty() && name == "content-security-policy") {
            outgoing += "Content-Security-Policy:";
            outgoing += allow_guard_styles(line.substr(colon + 1), hashes);
            outgoing += "\r\n";
        } else if (!hop_header(name) && name != "alt-svc" && !invalidated &&
                   !(decompressionEnabled && (name == "content-length" || name == "etag" || name == "accept-ranges"))) {
            outgoing.append(line);
            outgoing += "\r\n";
        }
        headers.remove_prefix(end + 2);
    }
    if (cleaned) outgoing += "Cache-Control: no-store\r\n";
    if (!stylesheetUrl.empty()) {
        outgoing += "Link: <";
        outgoing += stylesheetUrl;
        outgoing += ">; rel=preload; as=style\r\n";
    }
    outgoing += "Connection: close\r\n\r\n";
    return outgoing;
}

struct DocumentBudget { unsigned jobs{}, tls{}; };
void prepare_resources(std::string_view site,head_filter::Hints hints,DocumentBudget& budget);

bool relay_response(auto& stream, HINTERNET request, std::string_view headers, bool head, std::string_view pageStyle,
                    YouTubePayload videoPayload, bool decompressionEnabled, bool streamDocument,
                    std::string_view stylesheetUrl, bool requirePlayableWatch, WatchTiming* timing,
                    detection::Observer& observer, RequestMeter& meter, const CacheKey& cacheKey,
                    const FilterPolicy& policy, std::string_view pruneHost, bool allowHints, const auto& responseStarted) {
    // Leave room for chunk framing within one TLS record.
    std::array<char, 16368> body{};
    std::string firstBytes;
    std::string hashes;
    bool cleaned = false;
    bool stylesheetLinked = false;
    bool headersSent = false;
    std::string earlyHeaders;
    std::size_t forwardedBytes = 0;
    std::size_t insertedAt = 0, insertedLength = 0;
    if (youtube_document(videoPayload) && can_clean_response(headers, true)) {
        videoPayload = YouTubePayload::player;
        pageStyle = {};
        stylesheetUrl = {};
    }
    const bool playerJson = videoPayload == YouTubePayload::player;
    if (requirePlayableWatch && !can_clean_response(headers, true)) return false;
    if ((!pruneHost.empty() || !pageStyle.empty() || !stylesheetUrl.empty() || videoPayload != YouTubePayload::none) && can_clean_response(headers, playerJson)) {
        const auto lowerHeaders = ascii_lower(headers);
        const bool hasHeaderPolicy = lowerHeaders.find("\r\ncontent-security-policy:") != std::string::npos;
        const bool warm=allowHints && !hasHeaderPolicy && lowerHeaders.find("private")==lowerHeaders.npos &&
            lowerHeaders.find("no-store")==lowerHeaders.npos && lowerHeaders.find("set-cookie:")==lowerHeaders.npos;
        const bool incremental=!pruneHost.empty() && !streamDocument && !hasHeaderPolicy &&
            videoPayload==YouTubePayload::none && !head;
        DocumentBudget budget;
        unsigned passes=0;
        std::size_t lastScan=0;
        const bool youtubeDocument = youtube_document(videoPayload);
        const bool shortsDocument = videoPayload == YouTubePayload::shortsDocument;
        const auto plannedHashes = streamDocument && hasHeaderPolicy && !pageStyle.empty() ? style_hashes(pageStyle) : std::string{};
        const bool streamPrefix = streamDocument && !head && !playerJson && !style_changes_policy(headers, plannedHashes);
        const auto begin_stream = [&] {
            const auto outgoing = downstream_headers(headers, true, {}, decompressionEnabled, stylesheetUrl);
            if (outgoing.empty()) return false;
            responseStarted();
            headersSent = true;
            if (incremental && cacheKey) earlyHeaders=outgoing;
            return stream.begin(outgoing);
        };
        if (youtubeDocument && streamPrefix && !begin_stream()) return headersSent;
        const auto style_markup = [&](std::size_t headTag) {
            std::string markup;
            if (headTag == firstBytes.npos || (pageStyle.empty() && stylesheetUrl.empty()) ||
                ascii_lower(std::string_view(firstBytes).substr(0, headTag)).find("content-security-policy") != firstBytes.npos)
                return markup;
            if (hasHeaderPolicy) hashes = streamDocument ? plannedHashes : style_hashes(pageStyle);
            if (hasHeaderPolicy && !pageStyle.empty() && hashes.empty()) return markup;
            markup += pageStyle;
            if (!stylesheetUrl.empty()) {
                markup += "<link id=\"fw3-guard-elements\" rel=\"stylesheet\" href=\"";
                markup += stylesheetUrl;
                markup += "\">";
                stylesheetLinked = true;
            }
            cleaned = true;
            return markup;
        };
        const auto limit = playerJson || shortsDocument ? maxYouTubePlayer : youtubeDocument
            ? maxYouTubeDocumentPrefix : maxDocumentHead;
        bool complete = false;
        std::size_t headTag = std::string::npos;
        std::size_t markerSearch = 0;
        std::size_t playerStart = std::string::npos;
        std::size_t reelsStart = std::string::npos;
        std::size_t headEndCandidate = std::string::npos;
        bool playerComplete = false, reelsComplete = !shortsDocument;
        bool headProcessed = youtubeDocument && pageStyle.empty() && stylesheetUrl.empty();
        while (firstBytes.size() <= limit) {
            DWORD received = 0;
            DWORD want=static_cast<DWORD>(body.size());
            if (incremental && passes<12) {
                DWORD available{};
                if (!WinHttpQueryDataAvailable(request,&available)) return headersSent;
                if (available) want=std::min(want,available);
            }
            if (!WinHttpReadData(request,body.data(),want,&received)) return headersSent;
            if (timing && firstBytes.empty() && received) timing->first = timing->elapsed();
            if (!received) { complete = true; break; }
            firstBytes.append(body.data(), received);
            if (playerJson) continue;
            const auto recent = std::string_view(firstBytes).substr(markerSearch);
            if (!headProcessed && headEndCandidate == firstBytes.npos) {
                const auto found = ascii_lower(recent).find("</head");
                if (found != firstBytes.npos) headEndCandidate = markerSearch + found;
            }
            if (videoPayload == YouTubePayload::none) {
                if (headEndCandidate != firstBytes.npos) headTag = head_end(ascii_lower(firstBytes));
                if (headTag != firstBytes.npos) break;
                if (incremental && headEndCandidate==firstBytes.npos && passes<12 &&
                    (!passes || firstBytes.size()>=lastScan+1024) && firstBytes.find('>',forwardedBytes)!=firstBytes.npos) {
                    ++passes;
                    std::size_t safe=forwardedBytes;
                    head_filter::Hints hints;
                    meter.removed+=prune_head(firstBytes,firstBytes.size(),pruneHost,policy,
                                               warm?&hints:nullptr,forwardedBytes,&safe);
                    lastScan=firstBytes.size();
                    if (!hints.empty()) prepare_resources(pruneHost,std::move(hints),budget);
                    if (safe>forwardedBytes && (headersSent || meter.removed || !pageStyle.empty() ||
                                              !stylesheetUrl.empty() || lowerHeaders.find("no-store")!=lowerHeaders.npos)) {
                        if (!headersSent && !begin_stream()) return headersSent;
                        if (!stream.write(std::string_view(firstBytes).substr(forwardedBytes,safe-forwardedBytes))) return true;
                        if (!forwardedBytes) ++earlyBodies;
                        forwardedBytes=safe;
                    }
                }
            } else if (youtubeDocument) {
                if (playerStart == firstBytes.npos) playerStart = firstBytes.find(initialYouTubePlayer, markerSearch);
                if (shortsDocument && reelsStart == firstBytes.npos) reelsStart = firstBytes.find(initialYouTubeReels, markerSearch);
                const auto scriptComplete = [&](std::size_t start) {
                    return start != firstBytes.npos && firstBytes.find("</script>", std::max(start, markerSearch)) != firstBytes.npos;
                };
                playerComplete = playerComplete || scriptComplete(playerStart);
                reelsComplete = reelsComplete || scriptComplete(reelsStart);
                if (playerComplete && reelsComplete) break;
            }
            const auto overlap = shortsDocument ? initialYouTubeReels.size() - 1 :
                youtubeDocument ? initialYouTubePlayer.size() - 1 : sizeof("</head") - 2;
            markerSearch = firstBytes.size() - std::min(firstBytes.size(), overlap);
            // Keep an overlap for markers split across reads. Changes begin after the forwarded prefix.
            if (streamPrefix) {
                if (youtubeDocument && !headProcessed && headEndCandidate != firstBytes.npos) {
                    const auto boundary = head_end(ascii_lower(firstBytes));
                    if (boundary != firstBytes.npos && boundary >= forwardedBytes &&
                        boundary <= std::min({playerStart, reelsStart, markerSearch})) {
                        if (!stream.write(std::string_view(firstBytes).substr(forwardedBytes, boundary - forwardedBytes)) ||
                            !stream.write(style_markup(boundary))) return true;
                        forwardedBytes = boundary;
                        headProcessed = true;
                    }
                }
                const auto safeEnd = std::min({headProcessed ? firstBytes.npos : headEndCandidate, playerStart, reelsStart, markerSearch});
                if (safeEnd > forwardedBytes) {
                    if (!headersSent && !begin_stream()) return headersSent;
                    if (!stream.write(std::string_view(firstBytes).substr(forwardedBytes, safeEnd - forwardedBytes))) return true;
                    forwardedBytes = safeEnd;
                }
            }
        }
        if (!pruneHost.empty() && (!forwardedBytes || incremental) && headTag!=firstBytes.npos && headTag>=forwardedBytes) {
            head_filter::Hints hints;
            const auto cut=prune_head(firstBytes,headTag,pruneHost,policy,warm ? &hints : nullptr,forwardedBytes);
            meter.removed+=cut;
            if (!hints.empty()) prepare_resources(pruneHost,std::move(hints),budget);
            headTag-=cut;
            cleaned=meter.removed!=0;
        }
        if (!headProcessed && !playerJson && (!pageStyle.empty() || !stylesheetUrl.empty())) {
            if (headTag == firstBytes.npos && youtubeDocument) {
                headTag = head_end(ascii_lower(firstBytes));
            }
            if (headTag < forwardedBytes) headTag = firstBytes.npos;
            const auto markup = style_markup(headTag);
            if (!markup.empty()) {
                insertedAt = headTag;
                insertedLength = markup.size();
                firstBytes.insert(headTag, markup);
            }
        }
        if (timing) {
            timing->body = timing->elapsed();
            timing->bytes = static_cast<unsigned long>(firstBytes.size());
        }
        if (requirePlayableWatch && (!complete || !playable_youtube_watch_response(firstBytes))) return false;
        if ((playerJson && complete) || (youtubeDocument && lowerHeaders.find("'sha") == std::string::npos)) {
            cleaned = prune_youtube_ads(firstBytes, videoPayload, requirePlayableWatch) || cleaned;
        }
        if (timing) timing->filtered = timing->elapsed();
    }
    std::unique_ptr<CachedAsset> candidate;
    if (!headersSent) {
        const auto outgoing = downstream_headers(headers, cleaned, hashes, decompressionEnabled,
                                                 stylesheetLinked ? stylesheetUrl : std::string_view{});
        if (outgoing.empty()) return false;
        responseStarted();
        if (!stream.begin(outgoing) || head) return true;
        if (cacheKey && cleaned && meter.removed) earlyHeaders=outgoing;
        if (timing) timing->published = timing->elapsed();
    }
    if (cacheKey && cleaned && meter.removed && firstBytes.size()<=AssetCache::maxObject) {
        candidate=AssetCache::prepare(headers,earlyHeaders,static_cast<std::size_t>(meter.removed),
                                       meter.start,GetTickCount64());
        if (candidate) candidate->body=firstBytes;
    }
    if (firstBytes.size() > forwardedBytes && !stream.write(std::string_view(firstBytes).substr(forwardedBytes))) return true;
    observer.feed_original(firstBytes, insertedAt, insertedLength);
    for (;;) {
        DWORD received = 0;
        if (!WinHttpReadData(request, body.data(), static_cast<DWORD>(body.size()), &received) ||
            (received && !stream.write({body.data(), received}))) return true;
        if (!received) {
            observer.finish();
            if (!stream.complete()) return true;
            if (candidate) meter.stored=webCache.put(cacheKey,std::move(candidate),GetTickCount64());
            return true;
        }
        if (candidate) {
            if (candidate->body.size()+received > AssetCache::maxObject) candidate.reset();
            else candidate->body.append(body.data(),received);
        }
        observer.feed({body.data(), received});
    }
}

bool send_body(HINTERNET upstream, auto& stream, const Request& incoming, const RequestHeaders& headers) {
    auto part = incoming.firstBodyBytes;
    auto remaining = headers.bodyBytes;
    std::string buffer;
    while (remaining) {
        if (part.empty()) {
            buffer.clear();
            if (!stream.read(buffer)) return false;
            part = buffer;
        }
        if (part.size() > remaining) return false;
        DWORD written = 0;
        if (!WinHttpWriteData(upstream, part.data(), static_cast<DWORD>(part.size()), &written) || !written) return false;
        part.remove_prefix(written);
        remaining -= written;
    }
    return true;
}

std::atomic<std::shared_ptr<void>> dpiSession, directSession;

HttpHandle make_upstream_session(const wchar_t* proxy = nullptr) {
    HttpHandle session(WinHttpOpen(nullptr, proxy ? WINHTTP_ACCESS_TYPE_NAMED_PROXY : WINHTTP_ACCESS_TYPE_NO_PROXY, proxy,
                                   WINHTTP_NO_PROXY_BYPASS, 0), WinHttpCloseHandle);
    if (session && !WinHttpSetTimeouts(session.get(), 3000, 5000, 5000, 5000)) session.reset();
    return session;
}

bool configure_upstream(HINTERNET request, std::wstring& resolutionName, bool secure, bool http2) {
    DWORD disabled = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    if (!WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)) ||
        (secure && !resolutionName.empty() && !WinHttpSetOption(request, WINHTTP_OPTION_RESOLUTION_HOSTNAME, resolutionName.data(),
                                      static_cast<DWORD>((resolutionName.size() + 1) * sizeof(wchar_t))))) return false;
    if (http2) {
        DWORD protocols = WINHTTP_PROTOCOL_FLAG_HTTP2;
        WinHttpSetOption(request, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &protocols, sizeof(protocols));
    }
    return true;
}

std::atomic_bool networkReset{false};
std::atomic_uint64_t prefetched{}, prepared{}, reused{};
std::atomic_bool warming{false}, tlsEnabled{true};
std::mutex warmMutex;
std::condition_variable warmIdle;
unsigned running{};
struct WarmEntry {
    ULONGLONG when{};
    unsigned port{};
    std::string pattern;
    bool attempted{}, used{};
};
std::unordered_map<std::string,ResourceHistory> patterns;
NetworkQuality quality;
void observe_network(ULONGLONG start,bool success) {
    if (!warming) return;
    const std::lock_guard lock(warmMutex);
    quality.observe(static_cast<unsigned>(GetTickCount64()-start),success);
}
std::unordered_map<std::string,WarmEntry> preparedHosts;
static const bool tracePrep=GetEnvironmentVariableW(L"FW3_TEST_PREP",nullptr,0)!=0;
static const bool dnsOnly=[] {
    wchar_t value[12]{};
    return GetEnvironmentVariableW(L"FW3_TEST_PREP",value,12)==3 && std::wstring_view(value)==L"dns";
}();
void publish_network() {
    const auto dns=inspectionResolver.load();
    if (!dns) return;
    TrafficStats stats{};
    stats.dnsSwitches=dns->switches;
    stats.dnsBackup=dns->backupQueries;
    stats.dnsQueries=dns->queries;
    stats.dnsHits=dns->hits;
    stats.joined=dns->joined;
    stats.refreshed=dns->refreshed;
    stats.prefetched=prefetched;
    stats.tlsPrepared=prepared;
    stats.tlsReused=reused;
    update_network_stats(stats);
}
unsigned source_port(HINTERNET request) {
    WINHTTP_CONNECTION_INFO info{};
    info.cbSize=sizeof(info);
    DWORD size=sizeof(info);
    if (!WinHttpQueryOption(request,WINHTTP_OPTION_CONNECTION_INFO,&info,&size)) return 0;
    auto& addr=info.LocalAddress;
    if (addr.ss_family==AF_INET) return ntohs(reinterpret_cast<const sockaddr_in*>(&addr)->sin_port);
    if (addr.ss_family==AF_INET6) return ntohs(reinterpret_cast<const sockaddr_in6*>(&addr)->sin6_port);
    return 0;
}
struct ProtocolSample {
    inline static std::mutex mutex;
    inline static std::unordered_map<unsigned,unsigned> streams;
    unsigned port{};
    explicit ProtocolSample(HINTERNET request) {
        DWORD protocol=0,size=sizeof(protocol);
        if (!request || !WinHttpQueryOption(request,WINHTTP_OPTION_HTTP_PROTOCOL_USED,&protocol,&size) ||
            !(protocol&WINHTTP_PROTOCOL_FLAG_HTTP2)) return;
        ++h2Responses;
        if ((port=source_port(request))) {
            std::lock_guard lock(mutex);
            if (streams[port]++) ++h2Multiplexed;
        }
    }
    ~ProtocolSample() {
        if (!port) return;
        std::lock_guard lock(mutex);
        if (!--streams[port]) streams.erase(port);
    }
};
void check_reuse(std::string_view host,HINTERNET request) {
    if (!warming || !head_filter::static_cdn(host)) return;
    const auto port=source_port(request);
    if (!port) return;
    bool hit=false;
    {
        std::lock_guard lock(warmMutex);
        auto it=preparedHosts.find(std::string(host));
        if (it!=preparedHosts.end() && it->second.port==port && GetTickCount64()-it->second.when<30000) {
            it->second.port=0;
            it->second.used=true;
            if (auto found=patterns.find(it->second.pattern);found!=patterns.end())
                found->second.observe(true,GetTickCount64());
            hit=true;
            ++reused;
        }
    }
    if (tracePrep) std::fprintf(stderr,"resource %.*s port=%u reused=%d\n",int(host.size()),host.data(),port,int(hit));
    if (hit) publish_network();
}
struct Preparation {
    head_filter::Hint hint;
    std::shared_ptr<CloudflareDns> dns;
    std::shared_ptr<void> session;
    bool relay;
};
void prepare_one(const Preparation& job) {
    if (!warming || job.dns!=inspectionResolver.load()) return;
    const auto& host=job.hint.host;
    const auto addresses=job.dns->resolve(host,DnsRecordType::ipv4);
    if (addresses.addresses.empty()) return;
    ++prefetched;
    if (tracePrep) std::fprintf(stderr,"DNS %s\n",host.c_str());
    if (dnsOnly || !tlsEnabled || !job.hint.tls || !job.session || !warming || job.dns!=inspectionResolver.load()) return;
    const auto& ip=addresses.addresses.front();
    std::wstring resolution;
    if (!job.relay) resolution.assign(ip.begin(),ip.end());
    const std::wstring name(host.begin(),host.end());
    HttpHandle connection(WinHttpConnect(job.session.get(),name.c_str(),443,0),WinHttpCloseHandle);
    if (!connection) return;
    // WinHttpConnect alone is lazy. Never forward page headers, credentials or resource paths.
    HttpHandle request(WinHttpOpenRequest(connection.get(),L"HEAD",L"/",nullptr,nullptr,nullptr,
                       WINHTTP_FLAG_SECURE|WINHTTP_FLAG_ESCAPE_DISABLE),WinHttpCloseHandle);
    if (!request || !configure_upstream(request.get(),resolution,true,true) ||
        !WinHttpSetTimeouts(request.get(),1000,1500,1500,1500) ||
        !WinHttpSendRequest(request.get(),nullptr,0,nullptr,0,0,0) ||
        !WinHttpReceiveResponse(request.get(),nullptr)) return;
    const auto port=source_port(request.get());
    if (tracePrep) std::fprintf(stderr,"prepared %s port=%u\n",host.c_str(),port);
    std::lock_guard lock(warmMutex);
    if (auto it=preparedHosts.find(host); it!=preparedHosts.end() && job.dns==inspectionResolver.load()) {
        it->second.port=port;
        ++prepared;
    }
}
void CALLBACK prepare_callback(PTP_CALLBACK_INSTANCE,void* data) {
    std::unique_ptr<Preparation> job(static_cast<Preparation*>(data));
    try { prepare_one(*job); publish_network(); } catch (...) {}
    std::lock_guard lock(warmMutex);
    if (!--running) warmIdle.notify_all();
}
void prepare_resources(std::string_view site,head_filter::Hints hints,DocumentBudget& budget) {
    std::lock_guard lock(warmMutex);
    if (!warming || !webCache.active()) return;
    const auto now=GetTickCount64();
    const auto dns=inspectionResolver.load();
    if (!dns) return;
    // Only rank current, policy-approved candidates. Never speculate from history alone.
    struct Ranked { head_filter::Hint hint; std::string key; unsigned score; };
    std::vector<Ranked> ranked;
    for (auto& hint:hints) {
        auto it=preparedHosts.find(hint.host);
        if (it!=preparedHosts.end()) {
            auto& previous=it->second;
            if (now-previous.when<30000) continue;
            if (previous.attempted && !previous.used) {
                if (auto found=patterns.find(previous.pattern);found!=patterns.end())
                    found->second.observe(false,now);
                previous.attempted=false;
            }
        }
        auto key=fingerprint(std::string(site)+"\n"+hint.host);
        if (key.empty()) continue;
        if (patterns.size()>=512 && !patterns.contains(key)) patterns.erase(patterns.begin());
        const auto& history=patterns[key];
        if (hint.tls && history.retryAt>now) { hint.tls=false; ++skippedWarmups; }
        const auto score=history.score(hint.priority);
        ranked.push_back({std::move(hint),std::move(key),score});
    }
    std::stable_sort(ranked.begin(),ranked.end(),[](const auto& a,const auto& b){return a.score>b.score;});
    for (auto& candidate:ranked) {
        if (running>=quality.slots() || budget.jobs>=quality.slots()) { ++skippedWarmups; continue; }
        auto& hint=candidate.hint;
        if (hint.tls && budget.tls>=quality.tls_slots()) { hint.tls=false; ++skippedWarmups; }
        hint.tls=hint.tls && tlsEnabled && !dnsOnly;
        if (preparedHosts.size()>=128 && !preparedHosts.contains(hint.host)) preparedHosts.erase(preparedHosts.begin());
        preparedHosts[hint.host]={now,0,candidate.key,hint.tls,false};
        ++budget.jobs;
        if (hint.tls) ++budget.tls;
        auto relay=dpiSession.load();
        auto job=new Preparation{std::move(hint),dns,relay?relay:directSession.load(),bool(relay)};
        TP_CALLBACK_ENVIRON env{};
        InitializeThreadpoolEnvironment(&env);
        SetThreadpoolCallbackPriority(&env,TP_CALLBACK_PRIORITY_LOW);
        if (TrySubmitThreadpoolCallback(prepare_callback,job,&env)) ++running;
        else delete job;
        DestroyThreadpoolEnvironment(&env);
    }
}

struct WatchReply {
    std::string headers;
    std::string body;
};

WatchReply fetch_watch_reply(HINTERNET connection, const std::wstring& target, std::wstring resolution,
                             const std::wstring& forwarding, std::string_view payload, WatchTiming* timing = nullptr) {
    const HttpHandle request(WinHttpOpenRequest(connection, L"POST", target.c_str(), nullptr, WINHTTP_NO_REFERER,
                                               WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE | WINHTTP_FLAG_ESCAPE_DISABLE),
                             WinHttpCloseHandle);
    if (!request || !configure_upstream(request.get(), resolution, true, true)) return {};
    DWORD gzip = WINHTTP_DECOMPRESSION_FLAG_GZIP;
    WinHttpSetOption(request.get(), WINHTTP_OPTION_DECOMPRESSION, &gzip, sizeof(gzip));
    const auto size = static_cast<DWORD>(payload.size());
    if (timing) timing->sending = timing->elapsed();
    if (!WinHttpSendRequest(request.get(), forwarding.c_str(), static_cast<DWORD>(forwarding.size()),
                            const_cast<char*>(payload.data()), size, size, 0)) return {};
    if (timing) timing->sent = timing->elapsed();
    if (!WinHttpReceiveResponse(request.get(), nullptr)) return {};
    auto headers = read_upstream_headers(request.get());
    if (timing) timing->headers = timing->elapsed();
    if (!can_clean_response(headers, true)) return {};

    std::array<char, 16384> buffer{};
    std::string body;
    while (body.size() <= maxYouTubePlayer) {
        DWORD received = 0;
        if (!WinHttpReadData(request.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &received)) return {};
        if (timing && body.empty() && received) timing->first = timing->elapsed();
        if (!received) {
            if (timing) {
                timing->body = timing->elapsed();
                timing->bytes = static_cast<unsigned long>(body.size());
            }
            return {std::move(headers), std::move(body)};
        }
        body.append(buffer.data(), received);
    }
    return {};
}

bool relay_split_watch(auto& stream, HINTERNET connection, const std::wstring& target, const std::wstring& resolution,
                       const std::wstring& forwarding, const std::string& combined, const YouTubeWatchRequests& split,
                       WatchTiming* timing, const auto& responseStarted) {
    // Share the existing connection pool while bounding the additional workers across playback requests.
    static std::counting_semaphore<4> nextSlots(4);
    if (!nextSlots.try_acquire()) return false;
    struct ReleaseSlot { ~ReleaseSlot() { nextSlots.release(); } } slot;
    std::future<WatchReply> next;
    try {
        next = std::async(std::launch::async, [&] {
            return fetch_watch_reply(connection, target, resolution, forwarding, split.next);
        });
    } catch (const std::system_error&) {
        return false;
    }
    auto reply = fetch_watch_reply(connection, target, resolution, forwarding, split.player, timing);
    const auto item = youtube_watch_reply_item(reply.body, true);
    if (timing) timing->filtered = timing->elapsed();
    if (item.empty()) return false;
    const auto headers = downstream_headers(reply.headers, true, {}, true);
    const auto prefixEnd = reply.body.find('[');
    if (headers.empty() || prefixEnd == reply.body.npos) return false;
    responseStarted();
    if (!stream.write(headers) || !stream.write(std::string_view(reply.body).substr(0, prefixEnd + 1)) ||
        !stream.write(item) || !stream.write(",\n")) return true;
    if (timing) timing->published = timing->elapsed();

    auto recommendations = youtube_watch_reply_item(next.get().body, false);
    if (recommendations.empty()) {
        recommendations = youtube_watch_reply_item(fetch_watch_reply(connection, target, resolution, forwarding, combined).body, false);
    }
    if (!stream.write(recommendations.empty() ? std::string_view("{}") : std::string_view(recommendations))) return true;
    stream.write("]");
    if (timing) std::fprintf(stderr,
        "watch split dns=%d request=%d sending=%d sent=%d headers=%d first=%d body=%d filtered=%d published=%d bytes=%lu metadata_done=%d\n",
        timing->dns, timing->request, timing->sending, timing->sent, timing->headers, timing->first,
        timing->body, timing->filtered, timing->published, timing->bytes, timing->elapsed());
    return true;
}

std::string upstream_error(DWORD error, std::string_view phase) {
    std::string stage(phase);
    switch (error) {
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: stage = "DNS"; break;
    case ERROR_WINHTTP_CANNOT_CONNECT: stage = "TCP connect"; break;
    case ERROR_WINHTTP_CONNECTION_ERROR: stage += " connection reset"; break;
    case ERROR_WINHTTP_TIMEOUT: stage += " timeout"; break;
    case ERROR_WINHTTP_SECURE_FAILURE:
    case ERROR_WINHTTP_SECURE_CERT_DATE_INVALID:
    case ERROR_WINHTTP_SECURE_CERT_CN_INVALID:
    case ERROR_WINHTTP_SECURE_INVALID_CA:
    case ERROR_WINHTTP_SECURE_CERT_REVOKED:
        stage = "Upstream TLS/certificate"; break;
    case ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED: stage = "Client certificate required"; break;
    case ERROR_WINHTTP_SECURE_CHANNEL_ERROR: stage = "Upstream TLS"; break;
    }
    return stage + " (" + std::to_string(error) + ")";
}

bool relay_upstream(auto& stream, const ConnectRequest& connect, const Request& incoming,
                    const RequestHeaders& headers, const FilterPolicy& policy, YouTubePayload videoPayload, bool secure,
                    const RequestDecision& decision, bool inspect, std::string& failureStage, RequestMeter& meter) {
    AssetFlight flight;
    CacheKey cacheKey;
    std::shared_ptr<const CachedAsset> pending;
    auto serveFiltered=[&](const CachedAsset& hit) {
        meter.hit=true;
        meter.saved=hit.body.size();
        meter.removed=hit.removed;
        record_request(connect.host,incoming.target,secure,{{},"FW3 Guard","Filtered HTML cache"});
        if (stream.begin(hit.response_headers(GetTickCount64())) && stream.write(hit.body)) stream.complete();
        return true;
    };
    if (secure && connect.port==443 && inspect && webCache.active() && videoPayload==YouTubePayload::none &&
        incoming.method=="GET" && !headers.bodyBytes && headers.acceptsDocument && !headers.privateRequest &&
        !headers.rangeRequest && incoming.target.find_first_of("?;")==incoming.target.npos) {
        cacheKey=webCache.key(connect.host,incoming.target,incoming.headers,current_request_app());
        // A request started under an older policy must not populate a new policy's cache.
        if (cacheKey) cacheKey.variant+=std::to_string(reinterpret_cast<std::uintptr_t>(&policy));
        if (cacheKey) {
            const auto now=GetTickCount64();
            if (auto hit=webCache.find(cacheKey,now)) {
                if (hit->validator.empty()) return serveFiltered(*hit);
                pending=std::move(hit);
            } else if (flight.join(cacheKey)) {
                if (auto shared=webCache.find(cacheKey,GetTickCount64()); shared && shared->validator.empty()) {
                    ++assetJoined;
                    return serveFiltered(*shared);
                }
            }
        }
    } else if (secure && incoming.method!="GET" && incoming.method!="HEAD" && incoming.method!="OPTIONS")
        webCache.invalidate(connect.host,incoming.target);
    static const bool trace = GetEnvironmentVariableW(L"FW3_TEST_WATCH_TRACE", nullptr, 0) != 0;
    const bool watch = connect.host == "www.youtube.com" && incoming.method == "POST" &&
        incoming.target.substr(0, incoming.target.find('?')) == "/youtubei/v1/get_watch";
    auto time = trace && watch ? std::optional<WatchTiming>(WatchTiming{}) : std::nullopt;
    const std::wstring host(connect.host.begin(), connect.host.end());
    const std::wstring method(incoming.method.begin(), incoming.method.end());
    const std::wstring target(incoming.target.begin(), incoming.target.end());
    const auto session = directSession.load();
    failureStage = "WinHTTP session";
    if (!session) return false;
    // Keep WinHTTP responsible for TLS, pooling, HTTP/2 and certificate validation.
    const auto relay = secure && connect.port == 443 ? dpiSession.load() : nullptr;
    auto addresses = relay ? std::vector<std::string>{""} : inspection_addresses(connect.host);
    if (time) time->dns = time->elapsed();
    if (addresses.empty()) {
        failureStage = "DNS no address";
        return false;
    }
    const bool safe = retryable_read(incoming.method, incoming.target, headers.bodyBytes || headers.expectContinue,
                                     headers.rangeRequest, headers.privateRequest || headers.signedBody);
    // A single shared budget across address selection, send and receive.
    const auto deadline = GetTickCount64() + 5500;
    auto canRetry = [&](DWORD error) {
        return safe && GetTickCount64() < deadline && (error == ERROR_WINHTTP_CANNOT_CONNECT ||
            error == ERROR_WINHTTP_TIMEOUT || error == ERROR_WINHTTP_CONNECTION_ERROR);
    };

    const auto plainHeaders = secure ? std::wstring{} : L"Host: " + host + L"\r\n" + headers.forwarded;
    const auto& forwarding = secure ? headers.forwarded : plainHeaders;
    const bool naverHome = inspect && clean_naver_home(connect, incoming);
    const bool useHttp2 = secure && (webCache.active() || headers.acceptsDocument || is_naver_resource_host(connect.host) ||
                                     is_youtube_resource_host(connect.host));
    const bool streamDocument = youtube_document(videoPayload) || naverHome;
    // YouTube's read-only player RPCs can be retried with identity encoding using the same small request body.
    const bool bufferPlayerRequest = videoPayload == YouTubePayload::player && !headers.expectContinue &&
        headers.bodyBytes <= 64 * 1024 && !headers.rangeRequest;
    std::string playerRequest;
    if (bufferPlayerRequest) {
        playerRequest = incoming.firstBodyBytes;
        while (playerRequest.size() < headers.bodyBytes && stream.read(playerRequest)) {}
        if (playerRequest.size() != headers.bodyBytes) return false;
    }
    const bool tuneWatch = watch && inspect && bufferPlayerRequest && headers.jsonBody && !headers.signedBody &&
        (headers.contentEncoding.empty() || headers.contentEncoding == "identity" || headers.contentEncoding == "gzip");
    auto tunedWatch = tuneWatch ? tune_youtube_watch_request(playerRequest, headers.contentEncoding == "gzip") : std::string{};
    const auto split = tunedWatch.empty() ? YouTubeWatchRequests{} :
        split_youtube_watch_request(playerRequest, tunedWatch, headers.contentEncoding == "gzip");
    if (time) time->request = time->elapsed();
    const bool compressResponse = bufferPlayerRequest || ((streamDocument || (webCache.active() && inspect &&
        headers.acceptsDocument && incoming.method=="GET" && !headers.privateRequest)) &&
        !headers.rangeRequest && headers.bodyBytes == 0);
    for (unsigned attempt = 0; attempt < (safe ? 2u : 1u); ++attempt) {
        const auto& address = addresses[attempt % addresses.size()];
        std::wstring resolutionName(address.begin(), address.end());
        const HttpHandle connection(WinHttpConnect(relay ? relay.get() : session.get(), secure ? host.c_str() : resolutionName.c_str(),
                                                   connect.port, 0), WinHttpCloseHandle);
        if (!connection) {
            const auto error = GetLastError();
            failureStage = upstream_error(error, "Connect");
            if (canRetry(error)) continue;
            return false;
        }
        if (!split.player.empty() && !split.next.empty() &&
            relay_split_watch(stream, connection.get(), target, resolutionName, forwarding, tunedWatch, split,
                              time ? &*time : nullptr, [&] {
                                  record_request(connect.host, incoming.target, secure, decision);
                              })) return true;
        bool offerCompression = compressResponse;
        for (;;) {
            const HttpHandle request(WinHttpOpenRequest(connection.get(), method.c_str(), target.c_str(), nullptr,
                                                       WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                       (secure ? WINHTTP_FLAG_SECURE : 0) | WINHTTP_FLAG_ESCAPE_DISABLE),
                                     WinHttpCloseHandle);
            failureStage = "WinHTTP request setup";
            if (!request) return false;
            if (!configure_upstream(request.get(), resolutionName, secure, useHttp2)) return false;
            DWORD gzip = WINHTTP_DECOMPRESSION_FLAG_GZIP;
            const bool decoding = offerCompression && WinHttpSetOption(request.get(), WINHTTP_OPTION_DECOMPRESSION, &gzip, sizeof(gzip));
            auto& requestBody = tunedWatch.empty() ? playerRequest : tunedWatch;
            const auto bodyBytes = bufferPlayerRequest ? static_cast<DWORD>(requestBody.size()) : headers.bodyBytes;
            if (time) {
                ++time->attempts;
                time->tuned = !tunedWatch.empty();
                time->sending = time->elapsed();
            }
            if (pending) {
                const auto& tag=pending->validator;
                const auto condition=L"If-None-Match: "+std::wstring(tag.begin(),tag.end());
                if (!WinHttpAddRequestHeaders(request.get(),condition.c_str(),DWORD(-1),WINHTTP_ADDREQ_FLAG_ADD))
                    pending.reset();
            }
            const auto requestStart=GetTickCount64();
            if (!WinHttpSendRequest(request.get(), forwarding.c_str(), static_cast<DWORD>(forwarding.size()),
                                    requestBody.empty() ? nullptr : requestBody.data(),
                                    static_cast<DWORD>(requestBody.size()), bodyBytes, 0)) {
                const auto error = GetLastError();
                if (!tunedWatch.empty() && error != ERROR_WINHTTP_CANNOT_CONNECT) {
                    tunedWatch.clear();
                    offerCompression = compressResponse;
                    continue;
                }
                meter.wait+=GetTickCount64()-requestStart;
                if (incoming.method=="GET") observe_network(requestStart,false);
                failureStage = upstream_error(error, "Request send");
                if (canRetry(error)) break;
                return false;
            }
            failureStage = "Request body";
            if (headers.expectContinue && headers.bodyBytes &&
                !stream.write("HTTP/1.1 100 Continue\r\n\r\n")) return false;
            if (!bufferPlayerRequest && !send_body(request.get(), stream, incoming, headers)) return false;
            if (time) time->sent = time->elapsed();
            const bool received = WinHttpReceiveResponse(request.get(), nullptr) != FALSE;
            const auto receiveError = received ? ERROR_SUCCESS : GetLastError();
            meter.wait+=GetTickCount64()-requestStart;
            if (incoming.method=="GET") observe_network(requestStart,received);
            ProtocolSample sample(received && useHttp2 ? request.get() : nullptr);
            const auto responseHeaders = received ? read_upstream_headers(request.get()) : std::string{};
            if (time) {
                time->headers = time->elapsed();
                DWORD size = sizeof(time->protocol);
                WinHttpQueryOption(request.get(), WINHTTP_OPTION_HTTP_PROTOCOL_USED, &time->protocol, &size);
            }
            if (responseHeaders.empty()) {
                failureStage = received ? "Response headers" : upstream_error(receiveError, "Response");
                if (!received && canRetry(receiveError)) break;
                if (tunedWatch.empty()) return false;
                tunedWatch.clear();
                offerCompression = compressResponse;
                continue;
            }
            // Waiting requests can only reuse explicitly public filtered documents.
            if (cacheKey) {
                auto fields=ascii_lower(responseHeaders);
                if (fields.find("public")==fields.npos || fields.find("max-age=")==fields.npos ||
                    fields.find("no-store")!=fields.npos || fields.find("private")!=fields.npos ||
                    fields.find("\r\nset-cookie:")!=fields.npos) flight.release();
            }
            if (secure) check_reuse(connect.host,request.get());
            if (pending) {
                const bool unchanged=responseHeaders.starts_with("HTTP/1.1 304 ") || responseHeaders.starts_with("HTTP/2 304 ");
                if (unchanged && pending->validated(responseHeaders) && webCache.find(cacheKey,GetTickCount64())==pending)
                    return serveFiltered(*pending);
                pending.reset();
                webCache.invalidate(connect.host,incoming.target);
                cacheKey=webCache.key(connect.host,incoming.target,incoming.headers,current_request_app());
                if (cacheKey) cacheKey.variant+=std::to_string(reinterpret_cast<std::uintptr_t>(&policy));
                if (unchanged) continue;
            }
            if (relay) {
                const auto stage = relay_failure(responseHeaders);
                if (!stage.empty()) {
                    failureStage = stage;
                    return false;
                }
            }
            failureStage = "Response body";
            if (decoding && needs_identity_response(responseHeaders)) {
                offerCompression = false;
                continue;
            }
            // A new CONNECT lets the browser perform its own TLS handshake. Do
            // not follow the retry in WinHTTP, change the URL or replay a body.
            auto denial = site_response(responseHeaders, headers.acceptsDocument);
            if (denial.source == cloudflare403) {
                using Trigger = BrowserCompatibility::Trigger;
                if (!secure || !inspect || connect.port != 443 || !headers.compatibilityGet)
                    denial.source = unsafeSource;
                else if (!policy.permits_temporary_tunnel(connect.host))
                    denial.source = policySource;
                else
                    denial.source = browserCompatibility.observe(connect.host, current_request_app(), GetTickCount64(),
                        headers.browserNavigation ? Trigger::navigation :
                        denial.rule == "Cloudflare challenge" ? Trigger::challenge : Trigger::response);
            }
            // Only a user-activated navigation may redirect. All other responses
            // are delivered unchanged and the next CONNECT consumes the new setting.
            if (denial.source == compatibilitySource) {
                denial.rule = "Browser TLS retry";
                record_block(connect.host, denial);
                record_request(connect.host, incoming.target, true, {denial});
                std::string redirect = "HTTP/1.1 307 Temporary Redirect\r\nLocation: https://";
                redirect.append(connect.host).append(incoming.target);
                redirect += "\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Length: 0\r\n\r\n";
                stream.write(redirect);
                return true;
            }
            std::string style;
            std::string stylesheetUrl;
            if (inspect && headers.acceptsDocument && can_clean_response(responseHeaders, false)) {
                const auto sheet = secure && (streamDocument || webCache.active()) ? generated_stylesheet(policy, connect.host) : nullptr;
                if (sheet && (streamDocument || sheet->css.size()>=4096) && !sheet->path.empty() && may_link_stylesheet(responseHeaders) &&
                    !policy.path_block(connect.host, sheet->path)) {
                    stylesheetUrl = "https://" + connect.host + sheet->path;
                } else {
                    const auto rules = sheet ? sheet->css : policy.element_style(connect.host);
                    if (!rules.empty()) style = "<style id=\"fw3-guard-elements\">\n" + rules + "</style>";
                }
                if (naverHome) style += naver_home_style(policy);
            }
            if (inspect && incoming.method=="GET" && !headers.rangeRequest && !headers.bodyBytes &&
                videoPayload==YouTubePayload::none && !denial) {
                const auto length=download::eligible_size(incoming.target,responseHeaders);
                if (length && length<=download::limit && download::slots.try_acquire()) {
                    struct Release { ~Release() {download::slots.release();} } release;
                    auto outgoing=downstream_headers(responseHeaders,false,{},decoding);
                    if (outgoing.empty()) return false;
                    std::string content(length,0);
                    DWORD receivedBytes=0;
                    while (receivedBytes<length) {
                        DWORD n{};
                        if (!WinHttpReadData(request.get(),content.data()+receivedBytes,length-receivedBytes,&n) || !n)
                            return false;
                        receivedBytes+=n;
                    }
                    if (download::scan(content)) {
                        BlockDecision malware{BlockReason::threatUrl,"Windows AMSI","Download"};
                        record_block(connect.host,malware);
                        record_request(connect.host,incoming.target,secure,{malware});
                        reply(stream,"403 Forbidden",true);
                    } else {
                        record_request(connect.host,incoming.target,secure,decision);
                        if (stream.begin(outgoing) && stream.write(content)) stream.complete();
                    }
                    return true;
                }
                if (length) ++download::skipped;
            }
            detection::Observer observer;
            if (detection::running() && secure && inspect && incoming.method=="GET" && !headers.privateRequest &&
                !headers.rangeRequest && !headers.bodyBytes && videoPayload==YouTubePayload::none &&
                (headers.resource==ResourceType::image || headers.resource==ResourceType::document)) {
                const auto lower=ascii_lower(responseHeaders);
                const bool doc=headers.resource==ResourceType::document;
                const bool valid=doc?can_clean_response(responseHeaders,false):
                    (lower.starts_with("http/1.1 200 ") || lower.starts_with("http/2 200 ")) &&
                    lower.find("\r\ncontent-type: image/")!=lower.npos && lower.find("content-encoding:")==lower.npos;
                if (valid && lower.find("no-store")==lower.npos && lower.find("private")==lower.npos &&
                    lower.find("set-cookie:")==lower.npos && lower.find("content-disposition:")==lower.npos)
                    observer.begin(doc?connect.host:headers.initiator,connect.host,incoming.target,doc);
            }
            const bool relayed = relay_response(stream, request.get(), responseHeaders, incoming.method == "HEAD", style, videoPayload,
                                                decoding, streamDocument, stylesheetUrl, !tunedWatch.empty(),
                                                time ? &*time : nullptr, observer, meter, cacheKey, policy,
                                                inspect && secure && webCache.active() && headers.acceptsDocument &&
                                                videoPayload==YouTubePayload::none && incoming.method=="GET" &&
                                                !headers.rangeRequest ? std::string_view(connect.host) : std::string_view{},
                                                !headers.privateRequest && !headers.signedBody && policy.client_mode()==AppMode::standard, [&] {
                                                    if (denial) {
                                                        record_block(connect.host, denial);
                                                        record_request(connect.host, incoming.target, secure, {denial});
                                                    } else {
                                                        record_request(connect.host, incoming.target, secure, decision);
                                                    }
                                                });
            if (time && (relayed || tunedWatch.empty())) std::fprintf(stderr,
                "watch dns=%d request=%d sending=%d sent=%d headers=%d first=%d body=%d filtered=%d published=%d bytes=%lu protocol=%u attempts=%u tuned=%d\n",
                time->dns, time->request, time->sending, time->sent, time->headers, time->first, time->body,
                time->filtered, time->published, time->bytes, time->protocol, time->attempts, time->tuned);
            if (relayed || tunedWatch.empty()) return relayed;
            tunedWatch.clear();
            offerCompression = compressResponse;
        }
    }
    return false;
}

// Only complete responses can transition back to reading a request.
std::counting_semaphore<12> idleSlots(12);
struct Persistence {
    bool reserved{}, ready{};
    void reset() {
        if (reserved) idleSlots.release();
        reserved=ready=false;
    }
    ~Persistence() { reset(); }
};

template<typename Stream> struct MeasuredStream {
    Stream& base;
    RequestMeter& meter;
    Persistence* persist{};
    bool chunked=false;
    std::uint64_t remaining{};
    bool read(std::string& input) { return base.read(input); }
    bool raw(std::string_view data) {
        if (!base.write(data)) return false;
        meter.bytes+=data.size();
        return true;
    }
    bool begin(std::string_view headers) {
        if (!persist || !headers.starts_with("HTTP/1.1 200 ") || !headers.ends_with("\r\n\r\n") ||
            !idleSlots.try_acquire()) return raw(headers);
        persist->reserved=true;
        bool length=false;
        std::string out;
        auto rest=headers;
        while (rest.size()>2) {
            const auto end=rest.find("\r\n");
            if (!end || end==rest.npos) return false;
            const auto line=rest.substr(0,end);
            rest.remove_prefix(end+2);
            const auto colon=line.find(':');
            const auto name=ascii_lower(line.substr(0,colon));
            if (name=="connection") continue;
            if (name=="transfer-encoding") return false;
            if (name=="content-length") {
                if (length || colon==line.npos) return false;
                const auto field=trim_header_value(line.substr(colon+1));
                const auto [last,error]=std::from_chars(field.data(),field.data()+field.size(),remaining);
                if (error!=std::errc{} || last!=field.data()+field.size()) return false;
                length=true;
            }
            out.append(line).append("\r\n");
        }
        chunked=!length;
        if (chunked) out+="Transfer-Encoding: chunked\r\n";
        out+="Connection: keep-alive\r\nKeep-Alive: timeout=2\r\n\r\n";
        return raw(out);
    }
    bool write(std::string_view data) {
        if (data.empty()) return true;
        if (!persist || !persist->reserved) return raw(data);
        if (!chunked) {
            if (data.size()>remaining) return false;
            remaining-=data.size();
            return raw(data);
        }
        char hex[24];
        const auto result=std::to_chars(hex,hex+sizeof(hex),data.size(),16);
        std::string frame;
        frame.reserve(data.size()+24);
        frame.append(hex,result.ptr).append("\r\n").append(data).append("\r\n");
        return raw(frame);
    }
    bool complete() {
        if (!persist || !persist->reserved) return true;
        if (remaining || (chunked && !raw("0\r\n\r\n"))) return false;
        persist->ready=true;
        return true;
    }
};

void relay_web_request(auto& transport, const ConnectRequest& connect, std::string_view bytes,
                       const FilterPolicy& policy, bool secure, bool inspect = true, Persistence* persistence=nullptr) {
    RequestMeter measurement;
    MeasuredStream stream{transport,measurement};
    const auto request = parse_request(bytes);
    const auto videoPayload = secure && policy.youtube().ads ? youtube_payload(connect.host, request.method, request.target) : YouTubePayload::none;
    const auto headers = request.method.empty() ? std::nullopt
        : make_upstream_headers(request.headers, connect, request.method == "GET", clean_naver_home(connect, request),
                                videoPayload, inspect);
    if (!headers || request.firstBodyBytes.size() > headers->bodyBytes) {
        reply(stream, "400 Bad Request");
        return;
    }
    if (persistence && request.method=="GET" && !headers->closeAfter && !headers->bodyBytes &&
        !headers->expectContinue && !headers->rangeRequest && videoPayload==YouTubePayload::none)
        stream.persist=persistence;
    const auto policyReason=inspect && (telemetryEnabled || hasVotes) ?
        activity_block(connect.host,current_request_app()):std::string_view{};
    const auto decision = !policyReason.empty() ?
        RequestDecision{{BlockReason::builtIn,policyReason,connect.host}} :
        !inspect && policy.client_mode()==AppMode::bypass ? RequestDecision{{},"App policy","Bypass"} : policy.request_decision(connect.host, request.target, secure,
        {headers->initiator, headers->resource, headers->party, request.method});
    if (decision.block) {
        record_block(connect.host, decision.block);
        record_request(connect.host, request.target, secure, decision);
        reply(stream, "403 Forbidden", true);
        return;
    }
    if (secure && inspect && request.method=="GET" && headers->resource==ResourceType::image &&
        !headers->privateRequest && !headers->rangeRequest && !headers->bodyBytes && decision.source.empty() &&
        detection::blocked(headers->initiator,connect.host,request.target)) {
        const BlockDecision ad{BlockReason::userPath,"Guard AI","User-confirmed image"};
        record_block(connect.host,ad);
        record_request(connect.host,request.target,true,{ad});
        reply(stream,"403 Forbidden",true);
        return;
    }
    if (inspect && inspectionDetectorGuard.load() && headers->classicScript && known_adblock_detector(request.target)) {
        record_request(connect.host, request.target, secure, {{}, "FW3 Guard", "Ad-block detection script response"});
        const auto script = adblock_detector_response();
        auto response = "HTTP/1.1 200 OK\r\nContent-Type: application/javascript; charset=utf-8\r\n"
                        "X-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: "
                        + std::to_string(script.size()) + "\r\n\r\n";
        response += script;
        stream.write(response);
        return;
    }
    if (secure && has_generated_stylesheet(connect.host) && request.method == "GET" && headers->bodyBytes == 0 &&
               request.target.starts_with(stylesheetPrefix)) {
        record_request(connect.host, request.target, secure, decision);
        if (const auto sheet = generated_stylesheet(policy, connect.host, request.target); sheet && request.target == sheet->path) {
            const auto response = "HTTP/1.1 200 OK\r\nContent-Type: text/css; charset=utf-8\r\n"
                "X-Content-Type-Options: nosniff\r\nCross-Origin-Resource-Policy: same-origin\r\n"
                "Cache-Control: private, max-age=31536000, immutable\r\n"
                "Connection: close\r\nContent-Length: " + std::to_string(sheet->css.size()) + "\r\n\r\n";
            if (stream.begin(response) && stream.write(sheet->css)) stream.complete();
        } else reply(stream, "404 Not Found");
    } else if (std::string stage; !relay_upstream(stream, connect, request, *headers, policy, videoPayload, secure, decision, inspect, stage, measurement)) {
        const BlockDecision failure{BlockReason::inspectionFailure, stage};
        record_block(connect.host, failure);
        record_request(connect.host, request.target, secure, {failure});
        reply(stream, "502 Bad Gateway");
    }
}

} // namespace

std::vector<std::string> inspection_addresses(std::string_view host) {
    const auto resolver = inspectionResolver.load();
    if (!resolver) return {};
    auto result=recover_lookup([&](DnsRecordType type) { return resolver->resolve(host, type); });
    publish_network();
    return std::move(result.addresses);
}

bool configure_dpi_relay(std::uint16_t port) {
    std::shared_ptr<void> session;
    if (port) {
        const auto proxy = L"127.0.0.1:" + std::to_wstring(port);
        session = make_upstream_session(proxy.c_str());
        if (!session) return false;
    }
    dpiSession.store(std::move(session));
    return true;
}

void network_changed() noexcept { networkReset=true; }
void stop_preparation() {
    std::unique_lock lock(warmMutex);
    warming=false;
    warmIdle.wait(lock,[]{return !running;});
}
bool configure_inspection_dns(const NetworkSettings& settings,bool startup) {
    static std::string endpoint,backup;
    const auto alternate=std::ranges::find(settings.resolvers,settings.backupResolver)!=settings.resolvers.end()?
        settings.backupResolver:std::string{};
    const bool reset=networkReset.exchange(false) || startup || endpoint!=settings.activeResolver || backup!=alternate;
    std::lock_guard lock(warmMutex);
    if (reset) {
        endpoint=settings.activeResolver;
        backup=alternate;
        if (auto session=make_upstream_session()) directSession.store(std::move(session));
        inspectionResolver.store(std::make_shared<CloudflareDns>(endpoint,backup));
        preparedHosts.clear();
        patterns.clear();
        quality={};
    }
    if (!startup && !reset) { preparedHosts.clear(); patterns.clear(); }
    tlsEnabled=settings.tlsPreparation;
    warming=settings.acceleration;
    webCache.reset(settings.acceleration);
    inspectionDetectorGuard.store(settings.defuseDetectors);
    return reset;
}

bool inspect_http(SOCKET socket, std::string_view received, const FilterPolicy& policy) {
    const auto first = received.find(' ');
    if (first == received.npos) return false;
    const auto remainder = received.substr(first + 1);
    if (!remainder.starts_with("http://")) return false;
    const auto end = remainder.find(' ');
    if (end == remainder.npos) return false;
    const auto target = remainder.substr(7, end - 7);
    const auto separator = target.find_first_of("/?");
    const auto authority = target.substr(0, separator);
    const auto lastBracket = authority.find(']');
    const bool hasPort = authority.find(':', lastBracket == authority.npos ? 0 : lastBracket + 1) != authority.npos;
    const auto connection = parse_connect_request("CONNECT " + std::string(authority) + (hasPort ? "" : ":80") +
                                                  " HTTP/1.1\r\n\r\n");
    PlainStream stream(socket);
    if (connection.status != ConnectParseStatus::ready) {
        reply(stream, "400 Bad Request");
        return true;
    }
    const auto mode=policy.client_mode();
    const auto action = policy.app_action(connection.host,mode,false);
    if (action == ConnectAction::block) {
        const auto decision = mode==AppMode::blocked ? BlockDecision{BlockReason::userPath,"App policy","Network blocked"} : policy.host_block(connection.host);
        record_block(connection.host, decision);
        record_request(connection.host, separator == target.npos ? std::string_view("/") : target.substr(separator),
                       false, {decision});
        reply(stream, "403 Forbidden", true);
    }
    else if (connection.port == 80 && (action == ConnectAction::inspect ||
             (valid_hostname(connection.host) && connection.host.find('.') != connection.host.npos &&
              connection.host.find_first_not_of("0123456789.") != connection.host.npos))) {
        auto origin = std::string(received.substr(0, first + 1));
        if (separator == target.npos || target[separator] == '?') origin += '/';
        if (separator != target.npos) origin += target.substr(separator);
        origin += remainder.substr(end);
        relay_web_request(stream, connection, origin, policy, false, action == ConnectAction::inspect);
    } else reply(stream, "501 Not Implemented");
    return true;
}

InspectionCertificate::InspectionCertificate(std::string_view thumbprint) {
    std::array<BYTE, 20> hash{};
    DWORD hashBytes = static_cast<DWORD>(hash.size());
    if (thumbprint.size() != hash.size() * 2 ||
        !CryptStringToBinaryA(thumbprint.data(), static_cast<DWORD>(thumbprint.size()), CRYPT_STRING_HEXRAW,
                             hash.data(), &hashBytes, nullptr, nullptr) || hashBytes != hash.size()) return;
    store_ = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0,
                          CERT_SYSTEM_STORE_CURRENT_USER | CERT_STORE_OPEN_EXISTING_FLAG | CERT_STORE_READONLY_FLAG,
                          L"MY");
    if (!store_) return;
    const CRYPT_HASH_BLOB blob{hashBytes, hash.data()};
    certificate_ = CertFindCertificateInStore(store_, X509_ASN_ENCODING, 0, CERT_FIND_SHA1_HASH, &blob, nullptr);
    DWORD propertyBytes = 0;
    if (certificate_ && !CertGetCertificateContextProperty(certificate_, CERT_KEY_PROV_INFO_PROP_ID,
                                                           nullptr, &propertyBytes)) {
        CertFreeCertificateContext(certificate_);
        certificate_ = nullptr;
    }
}

InspectionCertificate::~InspectionCertificate() {
    if (certificate_) CertFreeCertificateContext(certificate_);
    if (store_) CertCloseStore(store_, 0);
}

bool certificate_matches_host(PCCERT_CONTEXT certificate, std::string_view host) {
    if (!certificate || CertVerifyTimeValidity(nullptr, certificate->pCertInfo) != 0) return false;
    const auto extension = CertFindExtension(szOID_SUBJECT_ALT_NAME2, certificate->pCertInfo->cExtension,
                                             certificate->pCertInfo->rgExtension);
    if (!extension) return false;
    CERT_ALT_NAME_INFO* names = nullptr;
    DWORD bytes = 0;
    if (!CryptDecodeObjectEx(X509_ASN_ENCODING, X509_ALTERNATE_NAME, extension->Value.pbData,
                             extension->Value.cbData, CRYPT_DECODE_ALLOC_FLAG, nullptr, &names, &bytes)) return false;
    const auto hostname = normalize_host(host);
    const std::wstring expected(hostname.begin(), hostname.end());
    const auto matched = names->cAltEntry == 1 && names->rgAltEntry[0].dwAltNameChoice == CERT_ALT_NAME_DNS_NAME &&
        names->rgAltEntry[0].pwszDNSName &&
        CompareStringOrdinal(names->rgAltEntry[0].pwszDNSName, -1, expected.c_str(), -1, TRUE) == CSTR_EQUAL;
    LocalFree(names);
    return matched;
}

bool inspection_certificate_is_trusted(std::string_view id, std::string_view host) {
    const InspectionCertificate identity(id);
    const auto cert = identity.get();
    if (!certificate_matches_host(cert, host)) return false;
    PCCERT_CHAIN_CONTEXT raw = nullptr;
    LPSTR eku = const_cast<LPSTR>(szOID_PKIX_KP_SERVER_AUTH);
    CERT_CHAIN_PARA parameters{};
    parameters.cbSize = sizeof(parameters);
    parameters.RequestedUsage.Usage = {1, &eku};
    if (!CertGetCertificateChain(nullptr, cert, nullptr, cert->hCertStore, &parameters,
                                 CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL, nullptr, &raw)) return false;
    const std::unique_ptr<const CERT_CHAIN_CONTEXT, decltype(&CertFreeCertificateChain)> chain(raw, CertFreeCertificateChain);
    const auto normalized = normalize_host(host);
    std::wstring hostname(normalized.begin(), normalized.end());
    SSL_EXTRA_CERT_CHAIN_POLICY_PARA ssl{};
    ssl.cbSize = sizeof(ssl);
    ssl.dwAuthType = AUTHTYPE_SERVER;
    ssl.pwszServerName = hostname.data();
    CERT_CHAIN_POLICY_PARA options{};
    options.cbSize = sizeof(options);
    options.pvExtraPolicyPara = &ssl;
    CERT_CHAIN_POLICY_STATUS status{};
    status.cbSize = sizeof(status);
    return CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain.get(), &options, &status) &&
           status.dwError == ERROR_SUCCESS;
}

void inspect_https(SOCKET client, const ConnectRequest& connect, std::string_view initialBytes,
                   const FilterPolicy& policy, PCCERT_CONTEXT certificate, const std::function<bool()>& current) {
    SecureServerStream tls(client);
    const auto handshake = tls.handshake(certificate, initialBytes);
    if (handshake != HandshakeResult::established) {
        if (handshake == HandshakeResult::noHandshake) return;
        std::string_view source = "Client TLS handshake";
        if (handshake == HandshakeResult::certificateRejected) {
            source = "Client rejected Guard certificate";
            if (connect.port == 443 && policy.permits_temporary_tunnel(connect.host)) {
                const auto result = browserCompatibility.observe(connect.host, current_request_app(),
                    GetTickCount64(), BrowserCompatibility::Trigger::certificate);
                if (result == certificateTunnelSource) source = result;
            }
        }
        const BlockDecision failure{BlockReason::inspectionFailure, source};
        record_block(connect.host, failure);
        record_request(connect.host, {}, true, {failure});
        return;
    }
    Persistence persist;
    for (unsigned i=0;i<48;++i) {
        std::string incoming;
        const auto until=GetTickCount64()+(i?2000:3000);
        do {
            const auto now=GetTickCount64();
            if (now>=until) return;
            const DWORD timeout=static_cast<DWORD>(until-now);
            if (setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout)) ||
                !tls.read(incoming)) return;
        } while (incoming.size()<maxRequestHeader && incoming.find("\r\n\r\n")==incoming.npos);
        persist.reset();
        if (i && !current()) break;
        if (i) ++reusedClients;
        const DWORD timeout=3000;
        setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout));
        relay_web_request(tls,connect,incoming,policy,true,true,
                          i<47 && webCache.active() && current() ? &persist : nullptr);
        if (!persist.ready || !current()) break;
    }
    tls.finish();
}

} // namespace fw3::guard
