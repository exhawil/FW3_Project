#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fw3::guard {
enum class BlockReason : std::uint8_t { none, builtIn, subscription, path, userPath, threatHost, threatUrl, inspectionFailure, siteDenied };

struct BlockDecision {
    BlockReason reason = BlockReason::none;
    std::string_view source;
    std::string rule;
    explicit operator bool() const { return reason != BlockReason::none; }
};

// Preserve the history file/CLI reason codes, including existing AI userPath entries.
enum class EventKind { pass, guardBlock, siteDenied, connectionFailure, aiBlock };
constexpr EventKind event_kind(BlockReason reason, std::string_view source) {
    if (reason == BlockReason::none) return EventKind::pass;
    if (reason == BlockReason::siteDenied) return EventKind::siteDenied;
    if (reason == BlockReason::inspectionFailure) return EventKind::connectionFailure;
    if (reason == BlockReason::userPath && source == "Guard AI") return EventKind::aiBlock;
    return EventKind::guardBlock;
}

[[nodiscard]] BlockDecision site_response(std::string_view headers, bool navigation);

struct RequestDecision {
    BlockDecision block;
    std::string_view source;
    std::string rule;
};

struct TrafficStats {
    std::uint64_t requests{}, hits{}, saved{}, removed{}, bytes{}, blocked{}, failures{}, stored{};
    std::uint64_t dnsQueries{}, dnsHits{}, joined{}, refreshed{}, prefetched{}, tlsPrepared{}, tlsReused{};
    std::uint64_t scanned{},infected{},scanErrors{},scanSkipped{};
    std::uint64_t dnsSwitches{},dnsBackup{},merged{},http2{},overlap{};
    std::uint64_t clientReuse{}, early{}, plans{}, decisions{}, skipped{};
};
TrafficStats traffic_stats();
void update_network_stats(const TrafficStats& stats);
struct RequestMeter {
    std::uint64_t start{}, wait{}, bytes{}, saved{}, removed{};
    bool hit{}, stored{};
    RequestMeter();
    ~RequestMeter();
};
struct RequestLogEntry {
    std::uint64_t id = 0, time = 0;
    std::string host, target, source, rule;
    BlockReason reason = BlockReason::none;
    bool secure = true;
    std::wstring app;
    std::uint64_t elapsedMs{}, upstreamMs{}, bytes{};
};

struct RequestLogCursor {
    std::uint64_t generation = 0;
    std::uint64_t sequence = 0;
    bool operator==(const RequestLogCursor&) const = default;
};

struct BlockEntry {
    std::uint64_t time = 0;
    unsigned hits = 0;
    BlockReason reason = BlockReason::none;
    std::string host;
    std::string source;
    std::wstring executable;

    std::wstring_view app_name() const {
        const auto separator = executable.find_last_of(L"\\/");
        return std::wstring_view(executable).substr(separator == executable.npos ? 0 : separator + 1);
    }

    bool operator==(const BlockEntry&) const = default;
};

class BlockHistoryClient {
public:
    using ExecutableLookup = std::wstring (*)(std::uintptr_t);
    BlockHistoryClient(std::uintptr_t context, ExecutableLookup lookup) noexcept;
    ~BlockHistoryClient();
    BlockHistoryClient(const BlockHistoryClient&) = delete;
    BlockHistoryClient& operator=(const BlockHistoryClient&) = delete;
    [[nodiscard]] std::wstring_view executable() noexcept;
private:
    BlockHistoryClient* previous_;
    std::uintptr_t context_;
    ExecutableLookup lookup_;
    std::wstring executable_;
    bool resolved_ = false;
};

class BlockHistorySession {
public:
    BlockHistorySession() noexcept;
    ~BlockHistorySession();
    BlockHistorySession(const BlockHistorySession&) = delete;
    BlockHistorySession& operator=(const BlockHistorySession&) = delete;
private:
    bool open_ = false;
};

void record_block(std::string_view host, BlockDecision decision) noexcept;
// Stable ASCII sources keep history and CLI records readable across versions.
inline constexpr std::string_view cloudflare403 = "Cloudflare HTTP 403";
inline constexpr std::string_view compatibilitySource = "Cloudflare HTTP 403 (auto)";
inline constexpr std::string_view challengeSource = "Cloudflare HTTP 403 (auto challenge)";
inline constexpr std::string_view repeatedSource = "Cloudflare HTTP 403 (auto repeated)";
inline constexpr std::string_view activeSource = "Cloudflare HTTP 403 (already active)";
inline constexpr std::string_view waitingSource = "Cloudflare HTTP 403 (awaiting repeat)";
inline constexpr std::string_view disabledSource = "Cloudflare HTTP 403 (disabled)";
inline constexpr std::string_view unknownAppSource = "Cloudflare HTTP 403 (app unknown)";
inline constexpr std::string_view policySource = "Cloudflare HTTP 403 (policy)";
inline constexpr std::string_view unsafeSource = "Cloudflare HTTP 403 (request excluded)";
inline constexpr std::string_view fullSource = "Cloudflare HTTP 403 (capacity)";
constexpr bool activated_compatibility(std::string_view source) {
    return source == compatibilitySource || source == challengeSource || source == repeatedSource;
}
[[nodiscard]] std::wstring_view current_request_app() noexcept;
[[nodiscard]] std::vector<BlockEntry> recent_blocks();
[[nodiscard]] std::optional<std::vector<BlockEntry>> try_recent_blocks();
[[nodiscard]] std::vector<std::string> quick_exceptions();
[[nodiscard]] bool set_quick_exception(std::string_view host, bool enabled);
[[nodiscard]] bool replace_quick_exception(std::string_view previous, std::string_view replacement);
void record_request(std::string_view host, std::string_view target, bool secure, const RequestDecision& decision) noexcept;
// A cursor renews capture even when no rows changed. In that case no snapshot is returned.
[[nodiscard]] std::optional<std::vector<RequestLogEntry>> read_request_log(bool capture, RequestLogCursor* cursor = nullptr);
} // namespace fw3::guard
