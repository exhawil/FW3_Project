#pragma once

#include "remote_gamepad.hpp"

#include <chrono>
#include <optional>

namespace fw3::transfer::remote {

// Protected by the viewer writer's mutex. Button edges must survive a busy link.
// Analog samples share one outstanding slot until a button changes.
class GamepadQueue {
public:
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;

    bool push(const GamepadReport& report) noexcept {
        if (latest() == report) return false;
        if (count_ && same_buttons(latest(), report)) {
            last() = report;
            const auto& before = count_ == 1 ? sent_ : entries_[(head_ + count_ - 2) % entries_.size()];
            if (before == report) --count_;
        } else {
            // On overload drop stale history, release held controls and restore current state.
            if (count_ == entries_.size()) {
                head_ = count_ = 0;
                if (sent_ != GamepadReport{}) entries_[count_++] = {};
                if (report == GamepadReport{}) return true;
            }
            ++count_;
            last() = report;
        }
        return true;
    }

    [[nodiscard]] bool held() const noexcept { return sent_ != GamepadReport{}; }

    [[nodiscard]] Time deadline() const noexcept {
        if (!count_) return refresh_;
        const auto& next = entries_[head_];
        if (next == GamepadReport{} || !same_buttons(sent_, next))
            return Time::min();
        return analogDue_;
    }

    std::optional<GamepadReport> take(Time now) noexcept {
        if (now < deadline()) return {};
        if (count_) {
            sent_ = entries_[head_];
            head_ = (head_ + 1) % entries_.size();
            --count_;
        }
        analogDue_ = now + std::chrono::milliseconds(8);
        // The host driver releases a held report after one second without traffic.
        refresh_ = held() ? now + std::chrono::milliseconds(250) : Time::max();
        return sent_;
    }

private:
    static bool same_buttons(const GamepadReport& a, const GamepadReport& b) noexcept {
        return gamepad_field(a, 0) == gamepad_field(b, 0) &&
               bool(a[2]) == bool(b[2]) && bool(a[3]) == bool(b[3]);
    }
    GamepadReport& last() noexcept { return entries_[(head_ + count_ - 1) % entries_.size()]; }
    const GamepadReport& latest() noexcept { return count_ ? last() : sent_; }

    std::array<GamepadReport, 32> entries_{};
    std::size_t head_{}, count_{};
    GamepadReport sent_{};
    Time refresh_{Time::max()}, analogDue_{Time::min()};
};

} // namespace fw3::transfer::remote
