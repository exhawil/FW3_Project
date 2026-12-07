#include "remote_session.hpp"
#include "remote_clipboard.hpp"

#include "remote_audio.hpp"
#include "remote_capture.hpp"
#include "remote_display.hpp"
#include "remote_encoder.hpp"
#include "remote_input.hpp"
#include "remote_presenter.hpp"
#include "transfer.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <optional>
#include <dxgi.h>
#include <system_error>
#include <thread>

namespace fw3::transfer::remote {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

std::uint32_t microseconds_since(Clock::time_point start) {
    return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count());
}

void send_status(Channel& channel, std::string_view status) noexcept {
    try { channel.send(Message::status, status.substr(0, 1024)); }
    catch (...) {}
}

class DesktopOutput {
public:
    DesktopOutput(Channel& channel, AudioBuffer& audio, const std::atomic<bool>& audioEnabled,
                  std::atomic<bool>& closed)
        : channel_(channel), audio_(audio), audioEnabled_(audioEnabled), closed_(closed) {}

    // Drop at capture time so the next encoded frame still references a transmitted frame.
    [[nodiscard]] bool accepts_video() {
        std::lock_guard hold(mutex_);
        return !videoQueued_ && !closed_.load();
    }

    void video(std::vector<std::byte>& encoded, const FrameMeasurements& measurements = {},
               Clock::time_point encodedAt = {}) {
        std::lock_guard hold(mutex_);
        queue({Message::frame, {}, measurements, encodedAt});
        video_.swap(encoded);
        videoQueued_ = true;
    }

    void control(Message message, char value) {
        std::lock_guard hold(mutex_);
        if ((message == Message::cursorShape || message == Message::inputStatus) &&
            !pending_.empty() && pending_.back().type == message) {
            pending_.back().value = value;
            return;
        }
        queue({message, value});
    }

    void clipboard(Clipboard& value) { clipboard_ = &value; }
    void wake_clipboard() {
        std::lock_guard hold(mutex_);
        changed_.notify_one();
    }

    void wake_audio() {
        {
            std::lock_guard hold(mutex_);
            audioPending_ = true;
        }
        changed_.notify_one();
    }

    void finish_with_error(std::string_view error) {
        std::unique_lock hold(mutex_);
        failure_.emplace(error.substr(0, 1024));
        changed_.notify_one();
        changed_.wait_for(hold, 250ms, [&] { return finished_; });
    }

    void run(std::stop_token stop) noexcept {
        try {
            write_packets(stop);
        } catch (...) {}
        closed_.store(true);
        channel_.stop();
        {
            std::lock_guard hold(mutex_);
            finished_ = true;
        }
        changed_.notify_all();
    }

private:
    struct Item {
        Message type;
        char value{};
        FrameMeasurements measurements{};
        Clock::time_point encodedAt{};
    };

    // The producer holds mutex_ and never waits for the socket.
    void queue(Item item) {
        if (pending_.size() >= 64) throw std::runtime_error("The remote video send queue could not drain");
        pending_.push_back(item);
        changed_.notify_one();
    }

    void write_packets(std::stop_token stop) {
        std::vector<std::byte> frame;
        std::array<char, audioPacketBytes> samples{};
        auto keepAlive = Clock::now() + 2s;
        bool audioReady{};
        std::uint32_t previousSend{};
        while (!stop.stop_requested()) {
            std::optional<Item> item;
            {
                std::unique_lock hold(mutex_);
                changed_.wait_until(hold, stop, keepAlive, [&] {
                    return failure_ || !pending_.empty() || (clipboard_ && clipboard_->ready()) ||
                           (audioReady && audioEnabled_.load() && audioPending_);
                });
                if (stop.stop_requested()) return;
                if (failure_) {
                    const auto error = std::move(*failure_);
                    hold.unlock();
                    send_status(channel_, error);
                    return;
                }
                if (!pending_.empty()) {
                    item = pending_.front();
                    pending_.pop_front();
                    if (item->type == Message::frame) {
                        frame.swap(video_);
                        videoQueued_ = false;
                    }
                }
                if ((!item || item->type == Message::frame) && audioReady && audioEnabled_.load())
                    audioPending_ = false;
            }

            if (item && item->type != Message::frame) {
                channel_.send(item->type, {&item->value, 1});
                if (item->type == Message::audioStatus)
                    audioReady = item->value == static_cast<char>(AudioState::ready);
                keepAlive = Clock::now() + 2s;
                continue;
            }
            if (audioReady && audioEnabled_.load()) {
                for (int packetCount = 0; packetCount < AudioBuffer::packetCapacity; ++packetCount) {
                    const auto length = audio_.read(samples);
                    if (!length) break;
                    channel_.send(Message::audioSamples, std::span(samples).first(length));
                    keepAlive = Clock::now() + 2s;
                }
            }
            if (item) {
                const std::span data{reinterpret_cast<const char*>(frame.data()), frame.size()};
                if (item->encodedAt != Clock::time_point{}) {
                    const auto started = Clock::now();
                    item->measurements[queueUs] = microseconds_since(item->encodedAt);
                    item->measurements[previousSendUs] = previousSend;
                    channel_.send_measured_frame(data, item->measurements);
                    previousSend = microseconds_since(started);
                } else channel_.send(Message::frame, data);
                keepAlive = Clock::now() + 2s;
            } else if (Clock::now() >= keepAlive) {
                channel_.send(Message::keepAlive);
                keepAlive = Clock::now() + 2s;
            }
            if (clipboard_ && clipboard_->ready()) {
                const auto packet = clipboard_->next();
                if (!packet.empty()) channel_.send(Message::clipboard, packet);
            }
        }
    }

    Clipboard* clipboard_{};
    Channel& channel_;
    AudioBuffer& audio_;
    const std::atomic<bool>& audioEnabled_;
    std::atomic<bool>& closed_;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::deque<Item> pending_;
    std::vector<std::byte> video_;
    std::optional<std::string> failure_;
    bool videoQueued_{}, audioPending_{}, finished_{};
};

void stream_desktop(Channel& channel, Mode mode) {
    constexpr unsigned fps = 60;
    const DisplaySize requested{mode.width, mode.height};
    std::unique_ptr<VirtualDisplayMode> display;
    if (mode.view == View::extended)
        display = std::make_unique<VirtualDisplayMode>(requested, data_folder(), mode.displayScale, mode.singleDisplay);
    const auto active = MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
    HMONITOR monitor{};
    std::unique_ptr<DesktopCapture> capture;
    for (int attempt = 0; !capture; ++attempt) {
        monitor = display ? display->monitor() : active;
        try {
            capture = std::make_unique<DesktopCapture>(monitor, fps);
        } catch (const std::system_error& error) {
            const auto code = error.code().value();
            if (attempt == 5 || (code != E_INVALIDARG && code != E_HANDLE && code != DXGI_ERROR_ACCESS_LOST)) throw;
            // Display topology applies before the capture service sees the new monitor.
            std::this_thread::sleep_for(60ms);
        }
    }
    const auto actual = capture->size();
    const bool resized = actual.width != mode.width || actual.height != mode.height;
    if (display && resized)
        throw std::runtime_error("The virtual display did not enter the requested resolution");
    const auto bounds = fit_picture(actual, requested);
    const auto nativeVideo = channel.can_receive_native_video();
    const bool fitsAtNativeSize = actual.width >= 320 && actual.height >= 200 && !(actual.width % 2) &&
        !(actual.height % 2) && actual.width <= requested.width && actual.height <= requested.height;
    const auto encoded = nativeVideo && fitsAtNativeSize ? actual : requested;
    std::unique_ptr<FrameScaler> scaler;
    if (encoded.width != actual.width || encoded.height != actual.height)
        scaler = std::make_unique<FrameScaler>(capture->device(), actual, encoded, bounds);
    const auto sendReady = [&] {
        if (mode.displayScale) {
            const auto scale = display->scale();
            const std::array dimensions{static_cast<char>(encoded.width & 0xff), static_cast<char>(encoded.width >> 8),
                static_cast<char>(encoded.height & 0xff), static_cast<char>(encoded.height >> 8),
                static_cast<char>(scale & 0xff), static_cast<char>(scale >> 8)};
            channel.send(Message::ready, dimensions);
        } else if (nativeVideo) {
            const std::array dimensions{static_cast<char>(encoded.width & 0xff), static_cast<char>(encoded.width >> 8),
                                   static_cast<char>(encoded.height & 0xff), static_cast<char>(encoded.height >> 8)};
            channel.send(Message::ready, dimensions);
        } else channel.send(Message::ready);
    };
    // Maintain roughly the same per-pixel budget from FHD to 4K.
    auto videoRate = defaultVideoRate;
    const bool adjustableRate = channel.can_change_video_rate();
    const bool lowerRates = channel.supports_4k_low_rates(encoded.width, encoded.height);
    if (adjustableRate) {
        sendReady();
        std::vector<char> rate;
        if (channel.receive(rate) != Message::videoRate || rate.size() != 1 ||
            !valid_video_rate(static_cast<unsigned char>(rate[0]), lowerRates))
            throw Error{L"뷰어가 올바르지 않은 초기 영상 비트레이트를 보냈습니다."};
        videoRate = static_cast<unsigned char>(rate[0]);
    }
    const auto makeEncoder = [&](Codec codec) {
        return std::make_unique<VideoEncoder>(capture->device(), encoded.width, encoded.height, fps,
                                              video_bitrate(videoRate, encoded.width, encoded.height), codec);
    };
    auto encoder = makeEncoder(mode.codec);
    InputTarget input(monitor, mode, bounds);
    if (adjustableRate) {
        const char rate = static_cast<char>(videoRate);
        channel.send(Message::videoRate, {&rate, 1});
    } else sendReady();

    std::atomic<bool> viewerClosed{};
    std::atomic<bool> sendAudio{};
    std::atomic<AudioState> audioState{AudioState::starting};
    AudioBuffer audio;
    DesktopOutput output(channel, audio, sendAudio, viewerClosed);
    std::unique_ptr<Clipboard> clipboard;
    if (channel.shares_clipboard()) {
        clipboard = std::make_unique<Clipboard>(data_folder() / L"Clipboard", [&] { output.wake_clipboard(); });
        output.clipboard(*clipboard);
    }
    std::jthread audioWorker;
    if (channel.can_stream_audio()) {
        const auto folder = data_folder();
        audioWorker = std::jthread([&, folder](std::stop_token stop) {
            capture_remote_audio(stop, audio, sendAudio, audioState, folder, [&] { output.wake_audio(); });
        });
    }
    std::atomic<int> requestedCodec{-1};
    std::atomic<unsigned> requestedRate{};
    std::exception_ptr inputFailure;
    std::jthread writer([&](std::stop_token stop) { output.run(stop); });
    const auto hostDesktop = GetThreadDesktop(GetCurrentThreadId());
    std::jthread readInput([&] {
        // Anchor input to the same user desktop the host is streaming.
        if (hostDesktop) SetThreadDesktop(hostDesktop);
        try {
            std::vector<char> payload;
            InputStatus reportedInput = InputStatus::available;
            while (!viewerClosed.load()) {
                const auto type = channel.receive(payload);
                try {
                    if (type == Message::switchCodec && channel.can_switch_codec() && payload.size() == 1 &&
                        (payload[0] == static_cast<char>(Codec::hevc) || payload[0] == static_cast<char>(Codec::h264)))
                        requestedCodec.store(payload[0]);
                    else if (type == Message::videoRate && channel.can_change_video_rate() &&
                             payload.size() == 1 && valid_video_rate(static_cast<unsigned char>(payload[0]), lowerRates))
                        requestedRate.store(static_cast<unsigned char>(payload[0]));
                    else if (type == Message::audioControl && channel.can_stream_audio() &&
                             payload.size() == 1 && (payload[0] == 0 || payload[0] == 1)) {
                        sendAudio.store(payload[0] != 0);
                        if (!payload[0]) audio.clear();
                        output.wake_audio();
                    } else if (type == Message::clipboard && clipboard) clipboard->accept(payload);
                    else {
                        input.apply(type, payload);
                        if (channel.reports_input_status() && input.status() != reportedInput) {
                            reportedInput = input.status();
                            output.control(Message::inputStatus, static_cast<char>(reportedInput));
                        }
                    }
                }
                catch (...) { inputFailure = std::current_exception(); break; }
            }
        } catch (...) {
            // A socket close interrupts the reader when either participant leaves.
        }
        input.release();
        viewerClosed.store(true);
    });
    struct StopReader {
        Channel& channel;
        std::atomic<bool>& closed;
        ~StopReader() { closed.store(true); channel.stop(); }
    } stopReader{channel, viewerClosed};

    std::vector<std::byte> packet;
    bool firstFrame = true;
    const auto measured = channel.measures_frames();
    const auto measurementStart = measured ? Clock::now() : Clock::time_point{};
    FrameMeasurements measurements{};
    std::optional<CursorShape> sentCursor;
    auto reportedAudio = AudioState::starting;
    try {
        while (!viewerClosed.load()) {
            if (channel.can_stream_audio()) {
                const auto status = audioState.load();
                if (status != reportedAudio) {
                    const char code = static_cast<char>(status);
                    output.control(Message::audioStatus, code);
                    reportedAudio = status;
                }
            }
            if (channel.can_receive_cursor()) {
                const auto cursor = current_cursor_shape();
                if (cursor != sentCursor) {
                    const auto value = static_cast<char>(cursor);
                    output.control(Message::cursorShape, value);
                    sentCursor = cursor;
                }
            }
            if (const auto pending = requestedCodec.exchange(-1); pending != -1) {
                const auto codec = static_cast<Codec>(pending);
                if (codec != mode.codec) {
                    try {
                        encoder = makeEncoder(codec);
                        mode.codec = codec;
                        firstFrame = true;
                    } catch (const std::exception&) {
                        // Keep streaming with the original encoder if the new mode is unavailable.
                    }
                }
                const char codecAck = static_cast<char>(mode.codec);
                output.control(Message::switchCodec, codecAck);
            }
            if (const auto pending = requestedRate.exchange(0); pending != 0) {
                if (pending != videoRate) {
                    try {
                        encoder->set_bitrate(video_bitrate(pending, encoded.width, encoded.height));
                        videoRate = pending;
                        firstFrame = true;
                    } catch (const std::exception&) {
                        // Keep the previous setting when the driver rejects a rate change.
                    }
                }
                const char rateAck = static_cast<char>(videoRate);
                output.control(Message::videoRate, rateAck);
            }
            capture->read_frame(16, [&](ID3D11Texture2D& frame) {
                if (measured) ++measurements[capturedCount];
                if (!output.accepts_video()) {
                    if (measured) ++measurements[skippedCount];
                    return;
                }
                const auto captured = measured ? Clock::now() : Clock::time_point{};
                encoder->encode(scaler ? scaler->draw(frame) : frame, packet, firstFrame);
                firstFrame = false;
                if (measured) {
                    const auto encodedAt = Clock::now();
                    measurements[captureElapsedUs] = static_cast<std::uint32_t>(
                        std::chrono::duration_cast<std::chrono::microseconds>(captured - measurementStart).count());
                    measurements[encodeUs] = static_cast<std::uint32_t>(
                        std::chrono::duration_cast<std::chrono::microseconds>(encodedAt - captured).count());
                    output.video(packet, measurements, encodedAt);
                } else output.video(packet);
            });
        }
    } catch (const std::exception& error) {
        output.finish_with_error(error.what());
        return;
    }
    readInput.join();
    if (inputFailure) {
        try { std::rethrow_exception(inputFailure); }
        catch (const std::exception& error) { output.finish_with_error(error.what()); }
    }
}

} // namespace

void host_session(Channel& channel, Mode mode) {
    if (mode.view == View::control) {
        try {
            channel.send(Message::ready);
            std::vector<char> data;
            for (;;) {
                const auto type = channel.receive(data);
                if (type == Message::mediaKey) apply_media_key(data);
                else if (type == Message::keepAlive && data.empty()) channel.send(Message::keepAlive);
                else throw std::runtime_error("Invalid remote controller command");
            }
        } catch (const Error&) {
            // Closing an idle or disconnected controller is expected.
        } catch (const std::exception& error) {
            send_status(channel, error.what());
        }
        return;
    }
    try { stream_desktop(channel, mode); }
    catch (const Error& error) { send_status(channel, utf8(error.message)); }
    catch (const std::exception& error) { send_status(channel, error.what()); }
    if (mode.view == View::extended) {
        try { restore_remote_display(data_folder()); } catch (...) {}
    }
}

} // namespace fw3::transfer::remote
