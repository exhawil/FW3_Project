#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>

namespace fw3::transfer::remote {

inline constexpr unsigned char timedFrameMessageId = 27;
using FrameMeasurements = std::array<std::uint32_t, 6>;
enum FrameMeasurement { capturedCount, skippedCount, captureElapsedUs, encodeUs, queueUs, previousSendUs };

struct TimedFrameHeader {
    FrameMeasurements measurements;
    std::int64_t sendStartUs;

    [[nodiscard]] bool valid() const noexcept { return sendStartUs >= 0 && sendStartUs <= INT64_MAX / 2; }
    [[nodiscard]] std::int64_t capture_time() const noexcept {
        return sendStartUs - measurements[encodeUs] - measurements[queueUs];
    }
};

static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(FrameMeasurements) == 24 && sizeof(TimedFrameHeader) == 32);

// Callers verify the record length before reading its prefix.
inline TimedFrameHeader read_timed_frame_header(const void* payload) noexcept {
    TimedFrameHeader header;
    std::memcpy(&header, payload, sizeof(header));
    return header;
}

} // namespace fw3::transfer::remote
