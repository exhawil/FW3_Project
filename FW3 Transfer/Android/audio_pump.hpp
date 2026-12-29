#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <span>
#include <thread>
#include <utility>

namespace fw3::android {

struct AudioFormat {
    static constexpr int sampleRate = 48000;
    static constexpr int channels = 2;
    static constexpr int packetFrames = sampleRate / 50;
    static constexpr int frameBytes = channels * sizeof(std::int16_t);
    static constexpr int packetBytes = packetFrames * frameBytes;
};

// The receiver only copies PCM. Device calls belong to a single lazy worker.
template<class Device>
class AudioPump : public AudioFormat {
    using Clock = std::chrono::steady_clock;
    using Bytes = std::span<const std::uint8_t>;
    static constexpr std::size_t capacity = packetBytes * 4;
    static constexpr auto lifetime = std::chrono::milliseconds(100);
    struct Arrival { std::size_t size; Clock::time_point time; };

public:
    ~AudioPump() {
        if (!worker_.joinable()) return;
        {
            std::lock_guard lock(mutex_);
            done_ = true;
        }
        ready_.notify_one();
        worker_.join();
    }

    void stop() {
        {
            std::lock_guard lock(mutex_);
            reset_ = true;
            head_ = used_ = 0;
            arrivals_.clear();
        }
        ready_.notify_one();
    }

    void submit(Bytes packet) {
        if (packet.empty() || packet.size() > packetBytes || packet.size() % frameBytes) return;
        if (!worker_.joinable()) worker_ = std::thread([this] { play(); });
        std::unique_lock lock(mutex_);
        const bool wake = !used_;
        if (used_ + packet.size() > capacity) consume(used_ + packet.size() - capacity);
        arrivals_.push_back({packet.size(), Clock::now()});
        const auto tail = (head_ + used_) % capacity;
        const auto first = std::min(packet.size(), capacity - tail);
        std::memcpy(ring_.data() + tail, packet.data(), first);
        std::memcpy(ring_.data(), packet.data() + first, packet.size() - first);
        used_ += packet.size();
        lock.unlock();
        if (wake) ready_.notify_one();
    }

private:
    void consume(std::size_t count) {
        used_ -= count;
        head_ = (head_ + count) % capacity;
        while (count && count >= arrivals_.front().size) {
            count -= arrivals_.front().size;
            arrivals_.pop_front();
        }
        if (count) arrivals_.front().size -= count;
    }

    void play() {
        using namespace std::chrono_literals;
        Device device;
        bool opened = false;
        alignas(std::int16_t) std::array<std::uint8_t, packetBytes> scratch;
        std::unique_lock lock(mutex_);
        const auto close = [&] {
            lock.unlock();
            if (opened) device.stop();
            opened = false;
            lock.lock();
        };
        const auto work = [&] { return done_ || reset_ || used_; };
        while (!done_) {
            // Release the device once after silence, then sleep without a timer.
            if (opened && !ready_.wait_for(lock, 1s, work)) {
                close();
                continue;
            }
            ready_.wait(lock, work);
            if (done_) break;
            if (std::exchange(reset_, false)) {
                close();
                continue;
            }
            const auto now = Clock::now();
            while (used_ && now - arrivals_.front().time >= lifetime) consume(arrivals_.front().size);
            if (!used_) continue;
            if (!opened) {
                lock.unlock();
                opened = device.open();
                lock.lock();
                if (!opened) ready_.wait_for(lock, 1s, [&] { return done_ || reset_; });
                continue;
            }
            const auto deadline = arrivals_.front().time + lifetime;
            const auto size = std::min(used_, scratch.size());
            const auto first = std::min(size, capacity - head_);
            std::memcpy(scratch.data(), ring_.data() + head_, first);
            std::memcpy(scratch.data() + first, ring_.data(), size - first);
            consume(size);
            auto bytes = Bytes(scratch).first(size);
            while (!done_ && !reset_ && !bytes.empty()) {
                const auto left = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - Clock::now());
                if (left <= 0ns) break;
                const auto timeout = std::min(left, 20'000'000ns);
                const auto until = Clock::now() + timeout;
                lock.unlock();
                const int n = device.write(bytes, timeout.count());
                lock.lock();
                if (n < 0 || static_cast<std::size_t>(n) > bytes.size() / frameBytes) {
                    close();
                    ready_.wait_for(lock, 1s, [&] { return done_ || reset_; });
                    break;
                }
                // Guard against drivers returning zero before their timeout.
                if (!n) ready_.wait_until(lock, until, [&] { return done_ || reset_; });
                bytes = bytes.subspan(n * frameBytes);
            }
        }
        close();
    }

    std::array<std::uint8_t, capacity> ring_{};
    std::size_t head_{}, used_{};
    std::deque<Arrival> arrivals_;
    std::mutex mutex_;
    std::condition_variable ready_;
    bool reset_{}, done_{};
    std::thread worker_;
};

} // namespace fw3::android
