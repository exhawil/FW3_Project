#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>

namespace fw3::transfer::remote {

// Both clocks are monotonic. Only their difference and the source cadence matter.
class RemotePlayout {
public:
    static constexpr std::int64_t frameIntervalUs = 1'000'000 / 60;
    static constexpr std::int64_t budgetUs = 50'000;

    std::int64_t deadline(std::int64_t source, std::int64_t ready, std::int64_t budget = budgetUs) {
        if (!previousSource_ || source < previousSource_ || source - previousSource_ > 250'000) {
            count_ = 0;
            activeBudget_ = budget;
            floor_ = ready - source;
            windowFloor_ = floor_;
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
        return std::min(source + floor_ + activeBudget_, ready + activeBudget_);
    }

private:
    std::int64_t previousSource_{}, floor_{}, windowFloor_{}, activeBudget_{};
    unsigned count_{};
};

} // namespace fw3::transfer::remote
