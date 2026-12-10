#pragma once

#include "transport_link.hpp"

#include <aaudio/AAudio.h>
#include <android/log.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <deque>

namespace fw3::android {

class AudioOutput {
public:
    static constexpr int sampleRate = 48000;
    static constexpr int channels = 2;
    static constexpr int packetFrames = sampleRate / 50;
    static constexpr int frameBytes = channels * sizeof(std::int16_t);
    static constexpr int packetBytes = packetFrames * frameBytes;

    ~AudioOutput() { stop(); }
    AudioOutput() = default;
    AudioOutput(const AudioOutput&) = delete;
    AudioOutput& operator=(const AudioOutput&) = delete;

    void stop() {
        if (stream_) {
            AAudioStream_close(stream_);
            stream_ = nullptr;
        }
        head_ = pending_ = 0;
        arrivals_.clear();
    }

    void submit(Bytes packet) {
        if (packet.empty() || packet.size() % frameBytes) return;
        auto frames = packet.size() / frameBytes;
        if (frames > queueFrames || (!stream_ && !open())) return;
        if (pending_) {
            drain();
            if (!stream_) return;
        }
        if (!pending_) {
            const auto written = write(packet);
            if (written < 0 || static_cast<std::size_t>(written) == frames) return;
            frames -= static_cast<std::size_t>(written);
            packet = packet.subspan(static_cast<std::size_t>(written) * frameBytes);
        }
        if (frames + pending_ > queueFrames) consume(frames + pending_ - queueFrames);
        arrivals_.push_back({frames, Clock::now()});
        const auto tail = (head_ + pending_) % queueFrames;
        const auto first = std::min(frames, queueFrames - tail);
        std::memcpy(queued_.data() + tail * frameBytes, packet.data(), first * frameBytes);
        if (first < frames)
            std::memcpy(queued_.data(), packet.data() + first * frameBytes, (frames - first) * frameBytes);
        pending_ += frames;
    }

    void drain() {
        if (pending_) discard_stale(Clock::now());
        while (stream_ && pending_) {
            const auto frames = std::min(pending_, queueFrames - head_);
            const auto written = write({queued_.data() + head_ * frameBytes, frames * frameBytes});
            if (written <= 0) return;
            consume(static_cast<std::size_t>(written));
            if (static_cast<std::size_t>(written) < frames) return;
        }
    }

private:
    using Clock = std::chrono::steady_clock;
    static constexpr std::size_t queueFrames = packetFrames * 4;
    struct Arrival { std::size_t frames; Clock::time_point time; };

    int32_t write(Bytes packet) {
        const auto frames = static_cast<int32_t>(packet.size() / frameBytes);
        const auto written = AAudioStream_write(stream_, packet.data(), frames, 0);
        if (written < 0 || written > frames) {
            stop();
            retryAt_ = Clock::now() + std::chrono::seconds(1);
            return -1;
        }
        if (!logged_ && std::ranges::any_of(packet.first(static_cast<std::size_t>(written) * frameBytes),
                                           [](Byte sample) { return sample != 0; })) {
            __android_log_print(ANDROID_LOG_INFO, "FW3Viewer", "Playing remote audio");
            logged_ = true;
        }
        return written;
    }

    void discard_stale(Clock::time_point now) {
        constexpr auto lifetime = std::chrono::milliseconds(1000 * (queueFrames + packetFrames) / sampleRate);
        while (!arrivals_.empty() && now - arrivals_.front().time >= lifetime)
            consume(arrivals_.front().frames);
    }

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
            stop();
            return false;
        }
        retryAt_ = {};
        return true;
    }

    void consume(std::size_t frames) {
        pending_ -= frames;
        head_ = pending_ ? (head_ + frames) % queueFrames : 0;
        while (frames && frames >= arrivals_.front().frames) {
            frames -= arrivals_.front().frames;
            arrivals_.pop_front();
        }
        if (frames) arrivals_.front().frames -= frames;
    }

    AAudioStream* stream_{};
    Clock::time_point retryAt_{};
    alignas(std::int16_t) std::array<Byte, queueFrames * frameBytes> queued_{};
    std::size_t head_{}, pending_{};
    std::deque<Arrival> arrivals_;
    bool logged_{};
};

} // namespace fw3::android
