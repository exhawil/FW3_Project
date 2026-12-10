#pragma once

#include "remote_channel.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <vector>

namespace fw3::transfer::remote {

enum class AudioState : unsigned char { starting, ready, unavailable };

class AudioBuffer {
public:
    static constexpr int packetCapacity = 4;
    explicit AudioBuffer(int bufferedPackets = 0);
    void write(std::span<const char> data);
    std::size_t read(std::span<char> data);
    void clear();

private:
    using Clock = std::chrono::steady_clock;
    struct Arrival { std::size_t bytes; Clock::time_point time; };
    void consume(std::size_t count);
    void discard_stale(Clock::time_point now);
    std::mutex mutex_;
    std::vector<char> samples_;
    const std::size_t startBytes_;
    bool playing_{};
    std::size_t head_{}, size_{};
    std::deque<Arrival> arrivals_;
};

class AudioRequest {
public:
    struct ActiveStream {
        std::uint64_t generation;
        std::stop_source cancellation;
    };

    [[nodiscard]] bool enabled() const noexcept { return enabled_.load(); }
    void set(bool enabled);
    std::optional<ActiveStream> wait(std::stop_token stop, std::optional<std::uint64_t> failedGeneration);

private:
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::atomic<bool> enabled_{};
    std::uint64_t generation_{};
    std::stop_source active_{std::nostopstate};
};

void capture_remote_audio(std::stop_token stop, AudioBuffer& audio, AudioRequest& request,
                          std::atomic<AudioState>& state, const std::filesystem::path& folder,
                          const std::function<void()>& samplesReady = {}, std::uint32_t gameProcess = 0) noexcept;
void play_remote_audio(std::stop_token stop, AudioBuffer& audio, AudioRequest& request,
                       std::atomic<AudioState>& state, const std::function<void()>& changed) noexcept;
bool restore_audio_outputs(const std::filesystem::path& folder) noexcept;

} // namespace fw3::transfer::remote
