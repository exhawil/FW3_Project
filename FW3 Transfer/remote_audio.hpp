#pragma once

#include "remote_channel.hpp"

#include <array>
#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <span>
#include <stop_token>

namespace fw3::transfer::remote {

enum class AudioState : unsigned char { starting, ready, unavailable };

class AudioBuffer {
public:
    static constexpr int packetCapacity = 4;
    void write(std::span<const char> data);
    std::size_t read(std::span<char> data);
    void clear();

private:
    std::mutex mutex_;
    std::array<char, audioPacketBytes * packetCapacity> samples_{};
    std::size_t size_{};
};

void capture_remote_audio(std::stop_token stop, AudioBuffer& audio, const std::atomic<bool>& enabled,
                          std::atomic<AudioState>& state, const std::filesystem::path& folder,
                          const std::function<void()>& samplesReady = {}, std::uint32_t gameProcess = 0) noexcept;
void play_remote_audio(std::stop_token stop, AudioBuffer& audio, const std::atomic<bool>& enabled,
                       std::atomic<AudioState>& state, const std::function<void()>& changed) noexcept;
bool restore_audio_outputs(const std::filesystem::path& folder) noexcept;

} // namespace fw3::transfer::remote
