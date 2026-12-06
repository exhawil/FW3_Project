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
    explicit operator bool() const { return reason != BlockReason::none; }
};

struct BlockEntry {
    std::uint64_t time = 0;
    unsigned hits = 0;
    BlockReason reason = BlockReason::none;
    std::string host;
    std::string source;

    bool operator==(const BlockEntry&) const = default;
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
[[nodiscard]] std::vector<BlockEntry> recent_blocks();
[[nodiscard]] std::optional<std::vector<BlockEntry>> try_recent_blocks();
[[nodiscard]] std::vector<std::string> quick_exceptions();
[[nodiscard]] bool set_quick_exception(std::string_view host, bool enabled);
[[nodiscard]] bool replace_quick_exception(std::string_view previous, std::string_view replacement);
} // namespace fw3::guard
