#pragma once

#include "remote_channel.hpp"

#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace fw3::transfer::remote {

struct IncomingFrame {
    Message type;
    std::chrono::steady_clock::time_point received;
    std::vector<char> data;
    std::chrono::steady_clock::time_point readStarted{};
    std::chrono::microseconds bodyRead{};
};

class IncomingFrames {
public:
    std::vector<char> buffer() {
        std::lock_guard hold(lock_);
        if (recycled_.empty()) return {};
        auto data = std::move(recycled_.back());
        recycled_.pop_back();
        recycledBytes_ -= data.capacity();
        return data;
    }

    bool push(IncomingFrame&& frame, std::stop_token stop) {
        std::unique_lock hold(lock_);
        const auto bytes = frame.data.capacity();
        if (!ready_.wait(hold, stop, [&] {
                return queue_.size() < 32 && (queue_.empty() ||
                    (queuedBytes_ <= queueLimit && bytes <= queueLimit - queuedBytes_));
            }) || stop.stop_requested()) return false;
        queue_.push_back(std::move(frame));
        queuedBytes_ += bytes;
        hold.unlock();
        ready_.notify_all();
        return true;
    }

    std::optional<IncomingFrame> take(std::vector<char>& previous, std::stop_token stop) {
        std::unique_lock hold(lock_);
        if (!ready_.wait(hold, stop, [&] { return !queue_.empty() || failure_; }) || stop.stop_requested()) return {};
        if (failure_) std::rethrow_exception(failure_);
        auto next = std::move(queue_.front());
        queue_.pop_front();
        queuedBytes_ -= next.data.capacity();
        const auto capacity = previous.capacity();
        if (capacity && recycled_.size() < 8 && capacity <= poolLimit - recycledBytes_) {
            recycled_.push_back(std::move(previous));
            recycledBytes_ += capacity;
        }
        hold.unlock();
        ready_.notify_all();
        return next;
    }

    void fail(std::exception_ptr failure) {
        {
            std::lock_guard hold(lock_);
            failure_ = std::move(failure);
        }
        ready_.notify_all();
    }

private:
    // Keep encoded frame order and apply backpressure when large frames fill the queue.
    static constexpr std::size_t queueLimit = 2 * (maximumFrame + sizeof(TimedFrameHeader));
    static constexpr std::size_t poolLimit = maximumFrame / 2;
    std::mutex lock_;
    std::condition_variable_any ready_;
    std::deque<IncomingFrame> queue_;
    std::vector<std::vector<char>> recycled_;
    std::size_t queuedBytes_{}, recycledBytes_{};
    std::exception_ptr failure_;
};

} // namespace fw3::transfer::remote
