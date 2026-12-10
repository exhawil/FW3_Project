#pragma once

#include <chrono>
#include <deque>
#include <optional>

namespace fw3::transfer::remote {

class FpsMeter {
public:
    using Clock = std::chrono::steady_clock;
    using RefreshTicks = std::chrono::duration<long long, std::ratio<1, 60>>;

    struct Rates {
        unsigned original{}, displayed{};
    };

    void reset(Clock::time_point now) {
        started_ = now;
        presentations_.clear();
        original_ = 0;
    }

    void presented(Clock::time_point at, bool original) {
        if (at == Clock::time_point{} || at < started_) return;
        expire(at);
        presentations_.push_back({at, original});
        original_ += original;
    }

    std::optional<Rates> sample(Clock::time_point now) {
        expire(now);
        if (now - started_ < std::chrono::seconds(1)) return std::nullopt;
        return Rates{original_, static_cast<unsigned>(presentations_.size())};
    }

private:
    void expire(Clock::time_point now) {
        const auto cutoff = now - std::chrono::seconds(1);
        while (!presentations_.empty() && presentations_.front().at <= cutoff) {
            original_ -= presentations_.front().original;
            presentations_.pop_front();
        }
    }

    struct Presentation {
        Clock::time_point at;
        bool original;
    };
    Clock::time_point started_{};
    std::deque<Presentation> presentations_;
    unsigned original_{};
};

} // namespace fw3::transfer::remote
