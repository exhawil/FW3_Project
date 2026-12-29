#pragma once

#include <array>
#include <chrono>
#include <bit>
#include <cstdint>
#include <cstring>

namespace fw3::transfer::remote {

// A later frame replaces both pending checks. After two idle notifications
// the sender has no video timer until another encoded frame arrives.
class IdleFrameCheckpoints {
    using Time = std::chrono::steady_clock::time_point;
    Time due_{Time::max()}, second_{Time::max()};
public:
    void sent(Time now) noexcept {
        due_ = now + std::chrono::milliseconds(50);
        second_ = now + std::chrono::milliseconds(120);
    }
    [[nodiscard]] Time deadline(Time other) const noexcept {
        return due_ < other ? due_ : other;
    }
    [[nodiscard]] bool take(Time now) noexcept {
        if (now < due_) return false;
        due_ = second_ > now ? second_ : Time::max();
        second_ = Time::max();
        return true;
    }
};

inline constexpr unsigned char timedFrameMessageId = 27;
using FrameMeasurements = std::array<std::uint32_t, 6>;
enum FrameMeasurement { capturedCount, skippedCount, captureElapsedUs, encodeUs, queueUs, previousSendUs };

struct TimedFrameHeader {
    FrameMeasurements measurements;
    std::int64_t sendStartUs;

    [[nodiscard]] bool valid() const noexcept { return sendStartUs >= 0 && sendStartUs <= INT64_MAX / 2; }
    [[nodiscard]] std::uint32_t capture_time() const noexcept {
        return measurements[captureElapsedUs];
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
