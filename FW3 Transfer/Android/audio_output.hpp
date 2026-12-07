#pragma once

#include "transport_link.hpp"

#include <aaudio/AAudio.h>
#include <android/log.h>

#include <array>
#include <chrono>
#include <cstring>

namespace fw3::android {

class AudioOutput {
public:
    static constexpr int sampleRate = 48000;
    static constexpr int channels = 2;
    static constexpr int packetFrames = sampleRate / 50;
    static constexpr int frameBytes = channels * sizeof(std::int16_t);
    static constexpr int packetBytes = packetFrames * frameBytes;

    ~AudioOutput() { close(); }
    AudioOutput() = default;
    AudioOutput(const AudioOutput&) = delete;
    AudioOutput& operator=(const AudioOutput&) = delete;

    void submit(Bytes packet) {
        if (!stream_ && !open()) return;
        const auto frames = packet.size() / frameBytes;
        const auto capacity = queued_.size() / channels;
        if (frames > capacity) return;
        if (frames + pending_ > capacity) consume(frames + pending_ - capacity);
        std::memcpy(queued_.data() + pending_ * channels, packet.data(), frames * frameBytes);
        pending_ += frames;
        drain();
    }

    void drain() {
        if (!stream_ || !pending_) return;
        const auto written = AAudioStream_write(stream_, queued_.data(), static_cast<int32_t>(pending_), 0);
        if (written < 0) { close(); return; }
        if (!logged_ && std::any_of(queued_.begin(), queued_.begin() + written * channels,
                                    [](auto sample) { return sample != 0; })) {
            __android_log_print(ANDROID_LOG_INFO, "FW3Viewer", "Playing remote audio");
            logged_ = true;
        }
        consume(static_cast<std::size_t>(written));
    }

private:
    using Clock = std::chrono::steady_clock;

    bool open() {
        const auto now = Clock::now();
        if (now < retryAt_) return false;
        retryAt_ = now + std::chrono::seconds(1);
        AAudioStreamBuilder* builder{};
        if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK) return false;
        AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_MEDIA);
        AAudioStreamBuilder_setContentType(builder, AAUDIO_CONTENT_TYPE_MUSIC);
        AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
        AAudioStreamBuilder_setSampleRate(builder, sampleRate);
        AAudioStreamBuilder_setChannelCount(builder, channels);
        AAudioStreamBuilder_setBufferCapacityInFrames(builder, packetFrames * 3);
        const auto result = AAudioStreamBuilder_openStream(builder, &stream_);
        AAudioStreamBuilder_delete(builder);
        if (result != AAUDIO_OK || !stream_ || AAudioStream_getFormat(stream_) != AAUDIO_FORMAT_PCM_I16 ||
            AAudioStream_getSampleRate(stream_) != sampleRate || AAudioStream_getChannelCount(stream_) != channels ||
            AAudioStream_requestStart(stream_) != AAUDIO_OK) {
            close();
            return false;
        }
        return true;
    }

    void close() {
        if (stream_) {
            AAudioStream_close(stream_);
            stream_ = nullptr;
        }
        pending_ = 0;
    }

    void consume(std::size_t frames) {
        pending_ -= frames;
        if (frames && pending_)
            std::memmove(queued_.data(), queued_.data() + frames * channels, pending_ * frameBytes);
    }

    AAudioStream* stream_{};
    Clock::time_point retryAt_{};
    std::array<std::int16_t, packetFrames * 4 * channels> queued_{};
    std::size_t pending_{};
    bool logged_{};
};

} // namespace fw3::android
