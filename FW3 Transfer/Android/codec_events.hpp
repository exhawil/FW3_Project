#pragma once

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace fw3::android {

// NDK callback arguments are borrowed. Copy just the output metadata and
// slot numbers, leaving rendering, JNI calls and codec teardown to the owners.
class CodecEvents {
public:
    struct Output {
        std::int32_t index;
        std::uint32_t flags;
        std::int64_t pts;
    };

    void input(std::int32_t index) { post(inputs_, index); }
    void output(Output value) { post(outputs_, value); }

    std::int32_t wait_input() {
        std::unique_lock hold(lock_);
        if (!inputs_.ready.wait_for(hold, std::chrono::milliseconds(60),
                                    [&] { return closed_ || inputs_.count; }) || closed_) return -1;
        return inputs_.pop();
    }

    bool wait_output(Output& result) {
        std::unique_lock hold(lock_);
        outputs_.ready.wait(hold, [&] { return closed_ || outputs_.count; });
        if (closed_) return false;
        result = outputs_.pop();
        return true;
    }

    void close() {
        {
            std::lock_guard hold(lock_);
            closed_ = true;
        }
        inputs_.ready.notify_one();
        outputs_.ready.notify_one();
    }

private:
    template<class T> struct Slots {
        std::array<T, 64> values{};
        std::size_t head{}, count{};
        std::condition_variable ready;
        T pop() {
            const auto result = values[head];
            head = (head + 1) % values.size();
            --count;
            return result;
        }
    };
    template<class T> void post(Slots<T>& queue, T value) {
        std::unique_lock hold(lock_);
        if (closed_) return;
        if (queue.count == queue.values.size()) {
            // Losing an index would permanently remove that buffer from use.
            closed_ = true;
            hold.unlock();
            inputs_.ready.notify_one();
            outputs_.ready.notify_one();
            return;
        }
        queue.values[(queue.head + queue.count) % queue.values.size()] = value;
        const bool wake = ++queue.count == 1;
        hold.unlock();
        if (wake) queue.ready.notify_one();
    }
    std::mutex lock_;
    Slots<std::int32_t> inputs_;
    Slots<Output> outputs_;
    bool closed_{};
};

} // namespace fw3::android
