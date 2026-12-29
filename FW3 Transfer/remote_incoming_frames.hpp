#pragma once

#include "remote_channel.hpp"
#include "remote_encoded_frame_pool.hpp"
#include "remote_video_datagram.hpp"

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
    bool discontinuity{};
};

class IncomingFrames {
public:
    std::vector<char> video_buffer(std::size_t length) {
        std::lock_guard hold(lock_);
        return videoPool_.acquire(length);
    }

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

    std::optional<IncomingFrame> take(std::vector<char>& previous, Message previousType, std::stop_token stop,
                                      std::optional<std::chrono::milliseconds> displayBuffer = {}) {
        std::unique_lock hold(lock_);
        const auto ready = [&] { return queuedCount_ || failure_; };
        const bool available = ready_.wait(hold, stop, ready);
        if (!available || stop.stop_requested()) return {};
        if (!queuedCount_) std::rethrow_exception(failure_);
        if (displayBuffer && queuedCount_ > 1 && !failure_ && queue_[head_].type == Message::timedFrame)
            skip_expired(*displayBuffer);
        auto next = std::move(queue_[head_]);
        head_ = (head_ + 1) % queue_.size();
        --queuedCount_;
        queuedBytes_ -= next.data.capacity();
        const auto capacity = previous.capacity();
        if (!failure_ && capacity) {
            if (previousType == Message::timedFrame) {
                videoPool_.recycle(previous);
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
            videoPool_ = {};
            std::vector<char>{}.swap(recycledControl_);
            if (discardVideo) discard_video(queuedCount_);
        }
        ready_.notify_all();
    }

private:
    void skip_expired(std::chrono::milliseconds buffer) {
        // Only jump if even the replacement is overdue. Respect the configured
        // buffer and leave room for the presenter's interpolation hold.
        // At most half of an 83 ms gap plus 15 ms, then one 60 Hz refresh.
        const auto cutoff = std::chrono::steady_clock::now() - std::max(buffer, std::chrono::milliseconds(57))
                            - std::chrono::milliseconds(17);
        if (queue_[head_].received > cutoff) return;
        std::size_t restart = 0;
        for (std::size_t i = 0; i < queuedCount_; ++i) {
            const auto& frame = queue_[(head_ + i) % queue_.size()];
            if (frame.type != Message::timedFrame) continue;
            if (frame.received > cutoff) break;
            if (frame.data.size() <= sizeof(TimedFrameHeader) ||
                !read_timed_frame_header(frame.data.data()).valid()) return;
            if (!i) continue;
            const auto data = std::span<const char>(frame.data).subspan(sizeof(TimedFrameHeader));
            // Bound work under the queue lock. Long or unfamiliar prefixes
            // simply stay on the normal sequential decoding path.
            if (video_datagram::is_key_frame(data.first(std::min(data.size(), std::size_t{1024})), true))
                restart = i;
        }
        if (!restart) return;
        queue_[(head_ + restart) % queue_.size()].discontinuity = true;
        discard_video(restart);
    }

    void discard_video(std::size_t before) {
        std::size_t kept{};
        for (std::size_t index = 0; index < queuedCount_; ++index) {
            auto& frame = queue_[(head_ + index) % queue_.size()];
            if (index < before && frame.type == Message::timedFrame) {
                queuedBytes_ -= frame.data.capacity();
                if (!failure_) videoPool_.recycle(frame.data);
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
    EncodedFramePool<8, poolLimit> videoPool_;
    std::vector<char> recycledControl_;
    std::size_t head_{}, queuedCount_{};
    std::size_t queuedBytes_{};
    std::exception_ptr failure_;
};

} // namespace fw3::transfer::remote
