#pragma once

#include "remote_channel.hpp"

#include <algorithm>
#include <array>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <optional>
#include <span>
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
    Channel::ReceiveBuffer buffer_selector(std::vector<char>& data, std::vector<char>& video) {
        return [this, &data, &video](Message type, std::size_t length) -> std::vector<char>& {
            if (type == Message::timedFrame) {
                video = video_buffer(length);
                return video;
            }
            if (length && !data.capacity()) {
                std::lock_guard hold(lock_);
                data = std::move(recycledControl_);
            }
            return data;
        };
    }

    bool push(IncomingFrame&& frame, std::stop_token stop) {
        std::unique_lock hold(lock_);
        const auto bytes = frame.data.capacity();
        if (!ready_.wait(hold, stop, [&] {
                return failure_ || (queuedCount_ < queue_.size() && (!queuedCount_ ||
                    (queuedBytes_ <= queueLimit && bytes <= queueLimit - queuedBytes_)));
            }) || stop.stop_requested() || failure_) return false;
        queue_[(head_ + queuedCount_) % queue_.size()] = std::move(frame);
        ++queuedCount_;
        queuedBytes_ += bytes;
        hold.unlock();
        ready_.notify_all();
        return true;
    }

    bool has_newer_video() {
        std::lock_guard hold(lock_);
        for (std::size_t i = 0; i < queuedCount_; ++i)
            if (queue_[(head_ + i) % queue_.size()].type == Message::timedFrame) return true;
        return false;
    }

    std::optional<IncomingFrame> take(std::vector<char>& previous, Message previousType, std::stop_token stop) {
        std::unique_lock hold(lock_);
        const auto ready = [&] { return queuedCount_ || failure_; };
        const bool available = ready_.wait(hold, stop, ready);
        if (!available || stop.stop_requested()) return {};
        if (!queuedCount_) std::rethrow_exception(failure_);
        auto next = std::move(queue_[head_]);
        head_ = (head_ + 1) % queue_.size();
        --queuedCount_;
        queuedBytes_ -= next.data.capacity();
        const auto capacity = previous.capacity();
        if (!failure_ && capacity) {
            if (previousType == Message::timedFrame) {
                recycle_video(previous);
            } else if (capacity <= controlPoolLimit && capacity > recycledControl_.capacity()) {
                recycledControl_ = std::move(previous);
            }
        }
        hold.unlock();
        ready_.notify_all();
        return next;
    }

    void fail(std::exception_ptr failure, bool discardVideo = false) {
        {
            std::lock_guard hold(lock_);
            failure_ = std::move(failure);
            for (auto& buffer : recycled_) std::vector<char>{}.swap(buffer);
            std::vector<char>{}.swap(recycledControl_);
            recycledCount_ = recycledBytes_ = 0;
            if (discardVideo) discard_video();
        }
        ready_.notify_all();
    }

private:
    void recycle_video(std::vector<char>& previous) {
        const auto capacity = previous.capacity();
        if (capacity > poolLimit) return;
        // Make room for larger frames when a pool of smaller buffers can no longer serve them.
        while (recycledCount_ == recycled_.size() || capacity > poolLimit - recycledBytes_) {
            const auto active = std::span(recycled_).first(recycledCount_);
            const auto smallest = std::ranges::min_element(active, {}, &std::vector<char>::capacity);
            if (smallest->capacity() >= capacity) return;
            take_recycled(static_cast<std::size_t>(smallest - active.begin()));
        }
        recycled_[recycledCount_++] = std::move(previous);
        recycledBytes_ += capacity;
    }

    std::vector<char> take_recycled(std::size_t index) {
        auto buffer = std::move(recycled_[index]);
        --recycledCount_;
        if (index != recycledCount_) recycled_[index] = std::move(recycled_[recycledCount_]);
        recycledBytes_ -= buffer.capacity();
        return buffer;
    }

    std::vector<char> video_buffer(std::size_t length) {
        std::lock_guard hold(lock_);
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

    void discard_video() {
        std::size_t kept{};
        for (std::size_t index = 0; index < queuedCount_; ++index) {
            auto& frame = queue_[(head_ + index) % queue_.size()];
            if (frame.type == Message::timedFrame) {
                queuedBytes_ -= frame.data.capacity();
                frame = IncomingFrame{};
                continue;
            }
            if (kept != index) {
                queue_[(head_ + kept) % queue_.size()] = std::move(frame);
                frame = IncomingFrame{};
            }
            ++kept;
        }
        queuedCount_ = kept;
    }

    // Keep encoded frame order and apply backpressure when large frames fill the queue.
    static constexpr std::size_t queueLimit = 2 * (maximumFrame + sizeof(TimedFrameHeader));
    static constexpr std::size_t poolLimit = maximumFrame / 2;
    static constexpr std::size_t controlPoolLimit = 4 * 1024;
    std::mutex lock_;
    std::condition_variable_any ready_;
    std::array<IncomingFrame, 32> queue_{};
    std::array<std::vector<char>, 8> recycled_{};
    std::vector<char> recycledControl_;
    std::size_t head_{}, queuedCount_{}, recycledCount_{};
    std::size_t queuedBytes_{}, recycledBytes_{};
    std::exception_ptr failure_;
};

} // namespace fw3::transfer::remote
