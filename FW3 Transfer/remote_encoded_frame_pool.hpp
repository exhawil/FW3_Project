#pragma once

#include <algorithm>
#include <array>
#include <span>
#include <utility>
#include <vector>

namespace fw3::transfer::remote {

// The owner serializes access with its receive queue. Return buffers only
// after the decoder has consumed the bytes. Never share them across sessions.
template<std::size_t slots, std::size_t poolLimit>
class EncodedFramePool {
    static_assert(slots > 0);
public:
    std::vector<char> acquire(std::size_t length) {
        auto best = recycledCount_;
        const auto excess = std::max(length, std::size_t{64 * 1024});
        for (std::size_t index = 0; index < recycledCount_; ++index) {
            const auto capacity = recycled_[index].capacity();
            if (capacity >= length && capacity - length <= excess &&
                (best == recycledCount_ || capacity < recycled_[best].capacity())) best = index;
        }
        if (best == recycledCount_) return {};
        return take_recycled(best);
    }

    void recycle(std::vector<char>& previous) {
        const auto capacity = previous.capacity();
        if (!capacity || capacity > poolLimit) return;
        // Make room for larger frames when a pool of smaller buffers can no longer serve them.
        while (recycledCount_ == recycled_.size() || capacity > poolLimit - recycledBytes_) {
            const auto active = std::span(recycled_).first(recycledCount_);
            const auto smallest = std::ranges::min_element(active, {}, &std::vector<char>::capacity);
            // A resolution drop can leave only oversized buffers. Retire one
            // instead of permanently missing on every subsequent small frame.
            if (smallest->capacity() >= capacity) {
                const auto largest = std::ranges::max_element(active, {}, &std::vector<char>::capacity);
                if (largest->capacity() - capacity <= std::max(capacity, std::size_t{64 * 1024})) return;
                take_recycled(static_cast<std::size_t>(largest - active.begin()));
                continue;
            }
            take_recycled(static_cast<std::size_t>(smallest - active.begin()));
        }
        recycled_[recycledCount_++] = std::move(previous);
        recycledBytes_ += capacity;
    }

private:
    std::vector<char> take_recycled(std::size_t index) {
        auto buffer = std::move(recycled_[index]);
        --recycledCount_;
        if (index != recycledCount_) recycled_[index] = std::move(recycled_[recycledCount_]);
        recycledBytes_ -= buffer.capacity();
        return buffer;
    }

    std::array<std::vector<char>, slots> recycled_{};
    std::size_t recycledCount_{}, recycledBytes_{};
};

} // namespace fw3::transfer::remote
