#pragma once

#include "audio_pump.hpp"
#include <aaudio/AAudio.h>
#include <android/log.h>

namespace fw3::android {

class AndroidSpeaker : public AudioFormat {
public:
    void stop() {
        if (stream_) AAudioStream_close(std::exchange(stream_, nullptr));
    }

    bool open() {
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
        return true;
    }

    int write(std::span<const std::uint8_t> packet, std::int64_t timeoutNs) {
        const auto frames = static_cast<int32_t>(packet.size() / frameBytes);
        const auto written = AAudioStream_write(stream_, packet.data(), frames, timeoutNs);
        if (!logged_ && written > 0 && written <= frames &&
            std::ranges::any_of(packet.first(written * frameBytes), [](auto sample) { return sample != 0; })) {
            __android_log_print(ANDROID_LOG_INFO, "FW3Viewer", "Playing remote audio");
            logged_ = true;
        }
        return written;
    }

private:
    AAudioStream* stream_{};
    bool logged_{};
};

using AudioOutput = AudioPump<AndroidSpeaker>;

} // namespace fw3::android
