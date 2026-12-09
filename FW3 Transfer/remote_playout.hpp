#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>

namespace fw3::transfer::remote {

// Both clocks are monotonic. Only their difference and the source cadence matter.
class RemotePlayout {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::int64_t frameIntervalUs = (1'000'000 + 30) / 60;
    static constexpr std::int64_t budgetUs = 50'000;

    Clock::time_point presentation_time(std::int64_t source, Clock::time_point received, std::int64_t budget = budgetUs) {
        const auto ready = std::chrono::duration_cast<std::chrono::microseconds>(received.time_since_epoch()).count();
        const auto due = std::chrono::microseconds(deadline(source, ready, budget));
        return Clock::time_point(std::chrono::duration_cast<Clock::duration>(due));
    }

    static bool fresh(Clock::time_point due, Clock::time_point decoded) {
        return due == Clock::time_point{} || decoded <= due + std::chrono::microseconds(16'667);
    }

    std::int64_t deadline(std::int64_t source, std::int64_t ready, std::int64_t budget = budgetUs) {
        const auto gap = source - previousSource_;
        if (!count_ || gap <= 0 || gap > 250'000) {
            count_ = 0;
            activeBudget_ = budget;
            floor_ = ready - source;
            windowFloor_ = floor_;
            sourcePhase_ = source;
            averageInterval_ = frameIntervalUs;
        } else {
            // Advance by more than one slot when the source actually missed frames.
            const auto slots = std::max(std::int64_t{1}, (gap + frameIntervalUs / 2) / frameIntervalUs);
            averageInterval_ += (gap / slots - averageInterval_) / 16;
            sourcePhase_ += slots * frameIntervalUs;
            const auto error = source - sourcePhase_;
            if (error < -frameIntervalUs / 2 || error > frameIntervalUs / 2)
                sourcePhase_ = source;
            else
                sourcePhase_ += std::clamp(error / 32, std::int64_t{-250}, std::int64_t{250});
        }
        previousSource_ = source;
        activeBudget_ += std::clamp(budget - activeBudget_, std::int64_t{-750}, std::int64_t{750});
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
        if (!activeBudget_) return ready;
        // Leave room to round an early capture to the display cadence without
        // exceeding the configured hold. Keep genuinely slower sources on their own clock.
        const bool regular = averageInterval_ >= frameIntervalUs - 1'000 && averageInterval_ <= frameIntervalUs + 1'000;
        if (!regular) {
            sourcePhase_ = source;
            return std::min(source + floor_ + activeBudget_, ready + activeBudget_);
        }
        const auto slack = std::min(activeBudget_ / 4, frameIntervalUs / 4);
        return std::min(sourcePhase_ + floor_ + activeBudget_ - slack, ready + activeBudget_);
    }

private:
    std::int64_t previousSource_{}, floor_{}, windowFloor_{}, activeBudget_{};
    std::int64_t sourcePhase_{}, averageInterval_{};
    unsigned count_{};
};

} // namespace fw3::transfer::remote
