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
        unsigned original{}, submitted{};
        std::optional<unsigned> output;
    };

    void reset(Clock::time_point now) {
        started_ = now;
        presentations_.clear();
        outputRefreshes_.clear();
        original_ = 0;
    }

    void presented(Clock::time_point at, bool original) {
        if (at == Clock::time_point{} || at < started_) return;
        expire(at);
        presentations_.push_back({at, original});
        original_ += original;
    }

    void output_refresh(Clock::time_point at) {
        if (at < started_) return;
        expire_output(at);
        outputRefreshes_.push_back(at);
    }

    void reset_output() { outputRefreshes_.clear(); }

    std::optional<Rates> sample(Clock::time_point now) {
        expire(now);
        expire_output(now);
        if (now - started_ < std::chrono::seconds(1)) return std::nullopt;
        Rates rates{original_, static_cast<unsigned>(presentations_.size()), std::nullopt};
        if (!outputRefreshes_.empty()) rates.output = static_cast<unsigned>(outputRefreshes_.size());
        return rates;
    }

private:
    void expire_output(Clock::time_point now) {
        const auto cutoff = now - std::chrono::seconds(1);
        while (!outputRefreshes_.empty() && outputRefreshes_.front() <= cutoff)
            outputRefreshes_.pop_front();
    }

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
    std::deque<Clock::time_point> outputRefreshes_;
    unsigned original_{};
};

} // namespace fw3::transfer::remote
