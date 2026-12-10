#include "speaker_capture.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <mutex>

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>
#include <sys/eventfd.h>

namespace fw3::transfer::linux_host {

struct SpeakerCapture::State {
    using Packet = std::array<char, remote::audioPacketBytes>;
    Fd ready{eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)};
    std::mutex mutex;
    std::array<Packet, 8> packets{};
    Packet building{};
    std::size_t filled{}, read{}, count{};
    std::optional<char> status;
    Handle<pw_thread_loop, pw_thread_loop_destroy> loop{pw_thread_loop_new("FW3 speaker", nullptr)};
    Handle<pw_stream, pw_stream_destroy> stream;

    void notify() const noexcept {
        eventfd_write(ready.get(), 1);
    }

    void report(char next) {
        std::lock_guard lock(mutex);
        status = next;
        notify();
    }

    void append(std::span<const char> samples) {
        while (!samples.empty()) {
            const auto amount = std::min(samples.size(), building.size() - filled);
            std::memcpy(building.data() + filled, samples.data(), amount);
            samples = samples.subspan(amount);
            filled += amount;
            if (filled != building.size()) continue;
            std::lock_guard lock(mutex);
            const bool wake = count == 0;
            if (count == packets.size()) {
                read = (read + 1) % packets.size();
                --count;
            }
            packets[(read + count) % packets.size()] = building;
            ++count;
            filled = 0;
            if (wake) notify();
        }
    }

    void process() {
        while (auto* buffer = pw_stream_dequeue_buffer(stream.get())) {
            const auto* spa = buffer->buffer;
            if (spa && spa->n_datas) {
                const auto& data = spa->datas[0];
                if (data.data && data.chunk && data.maxsize) {
                    const auto offset = data.chunk->offset % data.maxsize;
                    const auto length = std::min(data.chunk->size, data.maxsize - offset);
                    if (length % remote::audioFrameBytes == 0)
                        append({static_cast<const char*>(data.data) + offset, length});
                }
            }
            pw_stream_queue_buffer(stream.get(), buffer);
        }
    }

    State() {
        if (!loop || ready.get() < 0) throw std::runtime_error("Cannot create PipeWire speaker loop");
        static const auto events = [] {
            pw_stream_events value{};
            value.version = PW_VERSION_STREAM_EVENTS;
            value.process = [](void* user) { static_cast<State*>(user)->process(); };
            value.state_changed = [](void* user, pw_stream_state, pw_stream_state next, const char*) {
                auto& self = *static_cast<State*>(user);
                if (next == PW_STREAM_STATE_STREAMING) self.report(1);
                if (next == PW_STREAM_STATE_ERROR || next == PW_STREAM_STATE_UNCONNECTED) self.report(2);
            };
            return value;
        }();
        stream.reset(pw_stream_new_simple(pw_thread_loop_get_loop(loop.get()), "FW3 Transfer speaker audio",
            pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Capture",
                PW_KEY_STREAM_CAPTURE_SINK, "true", PW_KEY_NODE_NAME, "fw3-transfer-speaker", nullptr), &events, this));
        if (!stream) throw std::runtime_error("Cannot create PipeWire speaker stream");
        unsigned char storage[256]{};
        spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
        spa_audio_info_raw format{};
        format.format = SPA_AUDIO_FORMAT_S16_LE;
        format.rate = remote::audioRate;
        format.channels = 2;
        format.position[0] = SPA_AUDIO_CHANNEL_FL;
        format.position[1] = SPA_AUDIO_CHANNEL_FR;
        const auto* param = spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &format);
        if (pw_stream_connect(stream.get(), PW_DIRECTION_INPUT, PW_ID_ANY,
                static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS), &param, 1) < 0)
            throw std::runtime_error("Cannot connect PipeWire speaker stream");
        if (pw_thread_loop_start(loop.get()) < 0)
            throw std::runtime_error("Cannot start PipeWire speaker loop");
    }

    ~State() { pw_thread_loop_stop(loop.get()); }
};

SpeakerCapture::SpeakerCapture() = default;
SpeakerCapture::~SpeakerCapture() = default;

void SpeakerCapture::enable(bool enabled) {
    if (!enabled) {
        state_.reset();
        status_ = 0;
    } else if (!state_) {
        try {
            state_ = std::make_unique<State>();
            status_ = 0;
        } catch (const std::exception&) {
            status_ = 2;
        }
    }
}

int SpeakerCapture::fd() const noexcept {
    return state_ ? state_->ready.get() : -1;
}

void SpeakerCapture::dispatch() {
    eventfd_t events{};
    while (eventfd_read(state_->ready.get(), &events) < 0 && errno == EINTR) {}
    {
        std::lock_guard lock(state_->mutex);
        if (state_->status) status_ = std::exchange(state_->status, {});
    }
    if (status_ == 2) state_.reset();
}

std::span<const char> SpeakerCapture::take() {
    if (!state_) return {};
    std::lock_guard lock(state_->mutex);
    if (!state_->count) return {};
    delivery_ = state_->packets[state_->read];
    state_->read = (state_->read + 1) % state_->packets.size();
    --state_->count;
    return delivery_;
}

std::optional<char> SpeakerCapture::state_change() { return std::exchange(status_, {}); }

} // namespace fw3::transfer::linux_host
