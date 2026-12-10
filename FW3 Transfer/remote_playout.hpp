#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>

namespace fw3::transfer::remote {

// Both clocks are monotonic. Only their difference and the source cadence matter.
class RemotePlayout {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::int64_t frameIntervalUs = (1'000'000 + 30) / 60;
    static constexpr std::int64_t budgetUs = 50'000;

    explicit RemotePlayout(unsigned fps = 60) noexcept : intervalUs_(fps == 30 ? 33'333 : frameIntervalUs) {}

    Clock::time_point presentation_time(std::uint32_t source, Clock::time_point received, std::int64_t budget = budgetUs) {
        const auto ready = std::chrono::duration_cast<std::chrono::microseconds>(received.time_since_epoch()).count();
        const auto due = std::chrono::microseconds(deadline(source, ready, budget));
        return Clock::time_point(std::chrono::duration_cast<Clock::duration>(due));
    }

    static bool fresh(Clock::time_point due, Clock::time_point decoded) {
        return due == Clock::time_point{} || decoded <= due + std::chrono::microseconds(frameIntervalUs);
    }

    std::int64_t deadline(std::uint32_t sample, std::int64_t ready, std::int64_t budget = budgetUs) {
        // The capture counter wraps every 2^32 microseconds.
        const auto gap = static_cast<std::int64_t>(static_cast<std::uint32_t>(sample - previousSample_));
        const bool continuous = count_ && gap > 0 && gap <= 250'000;
        const auto source = continuous ? previousSource_ + gap : static_cast<std::int64_t>(sample);
        previousSample_ = sample;
        if (!continuous) {
            count_ = 0;
            lateWindow_.reset();
            activeBudget_ = budget;
            floor_ = ready - source;
            windowFloor_ = floor_;
            sourcePhase_ = source;
            averageInterval_ = intervalUs_;
        } else {
            // Advance by more than one slot when the source actually missed frames.
            const auto slots = std::max(std::int64_t{1}, (gap + intervalUs_ / 2) / intervalUs_);
            averageInterval_ += (gap / slots - averageInterval_) / 16;
            sourcePhase_ += slots * intervalUs_;
            const auto error = source - sourcePhase_;
            if (error < -intervalUs_ / 2 || error > intervalUs_ / 2)
                sourcePhase_ = source;
            else
                sourcePhase_ += std::clamp(error / 32, std::int64_t{-250}, std::int64_t{250});
        }
        previousSource_ = source;
        // Honor a reduced delay immediately and add delay gradually to preserve the cadence.
        activeBudget_ = std::min(budget, activeBudget_ + 750);
        const auto offset = ready - source;
        windowFloor_ = std::min(windowFloor_, offset);
        if (++count_ <= 60) {
            // Allow codec startup to settle before choosing a delay from recent frames.
            if (count_ == 30) windowFloor_ = offset;
            if (count_ == 60) {
                floor_ = windowFloor_;
                windowFloor_ = offset;
            }
            return ready;
        }
        if (count_ == 180) {
            // Follow slow clock drift without moving the time line in response to a single late burst.
            floor_ += std::clamp(windowFloor_ - floor_, std::int64_t{-400}, std::int64_t{400});
            windowFloor_ = offset;
            count_ = 60;
        }
        if (!activeBudget_) {
            lateWindow_.reset();
            return ready;
        }
        if (offset - floor_ <= activeBudget_ + frameIntervalUs) {
            lateWindow_.reset();
        } else {
            // Recover when frames keep arriving late at their normal pace. A burst of queued
            // frames advances the source clock without advancing the receiver clock as far.
            if (!lateWindow_) lateWindow_ = LateWindow{source, ready, offset};
            auto& late = *lateWindow_;
            late.floor = std::min(late.floor, offset);
            const auto localSpan = ready - late.ready;
            const auto sourceSpan = source - late.source;
            if (localSpan >= 250'000 && sourceSpan >= 250'000) {
                const auto difference = localSpan - sourceSpan;
                if (difference >= -2 * frameIntervalUs && difference <= 2 * frameIntervalUs) {
                    floor_ = late.floor;
                    windowFloor_ = offset;
                    count_ = 60;
                    lateWindow_.reset();
                } else {
                    late = {source, ready, offset};
                }
            }
        }
        // Leave room to round an early capture to the display cadence without
        // exceeding the configured hold. Keep genuinely slower sources on their own clock.
        const bool regular = averageInterval_ >= intervalUs_ - 1'000 && averageInterval_ <= intervalUs_ + 1'000;
        if (!regular) {
            sourcePhase_ = source;
            return std::min(source + floor_ + activeBudget_, ready + activeBudget_);
        }
        const auto slack = std::min(activeBudget_ / 4, intervalUs_ / 4);
        return std::min(sourcePhase_ + floor_ + activeBudget_ - slack, ready + activeBudget_);
    }

private:
    std::int64_t intervalUs_;
    struct LateWindow { std::int64_t source, ready, floor; };
    std::optional<LateWindow> lateWindow_;
    std::int64_t previousSource_{}, floor_{}, windowFloor_{}, activeBudget_{};
    std::int64_t sourcePhase_{}, averageInterval_{};
    unsigned count_{};
    std::uint32_t previousSample_{};
};

} // namespace fw3::transfer::remote
