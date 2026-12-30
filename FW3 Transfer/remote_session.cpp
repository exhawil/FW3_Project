#include "remote_session.hpp"
#include "app_runner.hpp"
#include "remote_clipboard.hpp"

#include "remote_audio.hpp"
#include "remote_capture.hpp"
#include "remote_display.hpp"
#include "remote_nvenc_encoder.hpp"
#include "remote_games.hpp"
#include "remote_gamepad_broker.hpp"
#include "remote_input.hpp"
#include "remote_presenter.hpp"
#include "remote_secure_desktop.hpp"
#include "transfer.hpp"
#include "wait_stop.hpp"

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
    DesktopOutput(Channel& channel, AudioBuffer& audio, const AudioRequest& audioEnabled,
                  std::atomic<bool>& closed)
        : channel_(channel), audio_(audio), audioEnabled_(audioEnabled), closed_(closed) {}

    // Drop at capture time so the next encoded frame still references a transmitted frame.
    [[nodiscard]] bool accepts_video() {
        std::lock_guard hold(mutex_);
        return !videoQueued_ && !closed_.load() &&
            (!videoInFlight_ || Clock::now() - *videoInFlight_ < 12ms);
    }

    void video(std::vector<std::byte>& encoded, const FrameMeasurements& measurements,
               Clock::time_point encodedAt) {
        std::lock_guard hold(mutex_);
        queue({Message::timedFrame, {}, measurements, encodedAt});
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

    void app_menu(std::string snapshot) {
        std::lock_guard hold(mutex_);
        std::erase_if(pending_, [](const Item& item) { return item.type == Message::appMenu; });
        queue({Message::appMenu, {}, {}, {}, std::move(snapshot)});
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
        std::string menu;
    };

    // The producer holds mutex_ and never waits for the socket.
    void queue(Item item) {
        if (pending_.size() >= 64) throw std::runtime_error("The remote video send queue could not drain");
        pending_.push_back(std::move(item));
        changed_.notify_one();
    }

    void write_packets(std::stop_token stop) {
        std::vector<std::byte> frame;
        std::array<char, audioPacketBytes> samples{};
        auto keepAlive = Clock::now() + 2s;
        IdleFrameCheckpoints idle;
        bool audioReady{};
        std::uint32_t previousSend{};
        while (!stop.stop_requested()) {
            std::optional<Item> item;
            bool drainAudio{};
            {
                std::unique_lock hold(mutex_);
                changed_.wait_until(hold, stop, idle.deadline(keepAlive), [&] {
                    return failure_ || !pending_.empty() || (clipboard_ && clipboard_->ready()) ||
                           (audioReady && audioEnabled_.enabled() && audioPending_);
                });
                if (stop.stop_requested()) return;
                if (failure_) {
                    const auto error = std::move(*failure_);
                    hold.unlock();
                    send_status(channel_, error);
                    return;
                }
                if (!pending_.empty()) {
                    item = std::move(pending_.front());
                    pending_.pop_front();
                    if (item->type == Message::timedFrame) {
                        frame.swap(video_);
                        videoQueued_ = false;
                        videoInFlight_ = Clock::now();
                    }
                }
                if ((!item || item->type == Message::timedFrame) && audioReady && audioEnabled_.enabled())
                    drainAudio = std::exchange(audioPending_, false);
            }

            if ((!item || item->type != Message::timedFrame) && idle.take(Clock::now()))
                channel_.send_video_checkpoint();
            if (item && item->type != Message::timedFrame) {
                if (item->type == Message::appMenu) channel_.send(item->type, item->menu);
                else channel_.send(item->type, {&item->value, 1});
                if (item->type == Message::audioStatus)
                    audioReady = item->value == static_cast<char>(AudioState::ready);
                if (!channel_.uses_video_datagrams()) keepAlive = Clock::now() + 2s;
                continue;
            }
            if (item) {
                const std::span data{reinterpret_cast<const char*>(frame.data()), frame.size()};
                const auto started = Clock::now();
                item->measurements[queueUs] = microseconds_since(item->encodedAt);
                item->measurements[previousSendUs] = previousSend;
                channel_.send_timed_frame(data, item->measurements, started);
                previousSend = microseconds_since(started);
                if (channel_.uses_video_datagrams()) idle.sent(Clock::now());
                {
                    std::lock_guard hold(mutex_);
                    videoInFlight_.reset();
                }
                if (!channel_.uses_video_datagrams()) keepAlive = Clock::now() + 2s;
            }
            if (drainAudio) {
                for (int packetCount = 0; packetCount < AudioBuffer::packetCapacity; ++packetCount) {
                    if (stop.stop_requested() || !audioEnabled_.enabled()) break;
                    const auto length = audio_.read(samples);
                    if (!length) break;
                    channel_.send(Message::audioSamples, std::span(samples).first(length));
                    if (!channel_.uses_video_datagrams()) keepAlive = Clock::now() + 2s;
                    std::lock_guard hold(mutex_);
                    if (!pending_.empty()) {
                        audioPending_ = true;
                        break;
                    }
                }
            }
            if (Clock::now() >= keepAlive) {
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
    const AudioRequest& audioEnabled_;
    std::atomic<bool>& closed_;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::deque<Item> pending_;
    std::vector<std::byte> video_;
    std::optional<std::string> failure_;
    std::optional<Clock::time_point> videoInFlight_;
    bool videoQueued_{}, audioPending_{}, finished_{};
};

bool place_local_game(HWND window, const RECT& display, bool fullDisplay) {
    const auto target = MonitorFromRect(&display, MONITOR_DEFAULTTONULL);
    if (!target || !IsWindow(window)) return false;
    RECT bounds{}, client{};
    if (!fullDisplay) {
        if (MonitorFromWindow(window, MONITOR_DEFAULTTONULL) == target) return true;
        if (!GetWindowRect(window, &bounds)) return false;
        const auto insetX = std::max(0L, (display.right - display.left - (bounds.right - bounds.left)) / 2);
        const auto insetY = std::max(0L, (display.bottom - display.top - (bounds.bottom - bounds.top)) / 2);
        return SetWindowPos(window, nullptr, display.left + insetX, display.top + insetY, 0, 0,
                            SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE) &&
               MonitorFromWindow(window, MONITOR_DEFAULTTONULL) == target;
    }
    if (GetWindowRect(window, &bounds) && EqualRect(&bounds, &display) && GetClientRect(window, &client) &&
        client.right == display.right - display.left && client.bottom == display.bottom - display.top) return true;
    if (IsZoomed(window)) ShowWindow(window, SW_SHOWNOACTIVATE);
    const LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
    const LONG_PTR borderless = style & ~static_cast<LONG_PTR>(WS_CAPTION | WS_THICKFRAME);
    if (borderless != style) {
        SetLastError(ERROR_SUCCESS);
        if (!SetWindowLongPtrW(window, GWL_STYLE, borderless) && GetLastError() != ERROR_SUCCESS) {
            if (!IsWindow(window)) return false;
            throw std::runtime_error("Cannot fit the game client to the virtual display");
        }
    }
    return SetWindowPos(window, nullptr, display.left, display.top, display.right - display.left,
                        display.bottom - display.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED) &&
           MonitorFromWindow(window, MONITOR_DEFAULTTONULL) == target;
}

void stream_desktop(Channel& channel, Mode mode, std::wstring_view managedEvent,
                    const GameSession* gameSession = nullptr, const RunningGame* game = nullptr,
                    GamepadBroker* gamepad = nullptr,
                    const RECT* gameDisplay = nullptr, AppRunner* runner = nullptr) {
    const auto fps = mode.framesPerSecond;
    std::stop_source captureStop;
    const auto cancelled = captureStop.get_token();
    const StopEvent captureWake(cancelled);
    const std::stop_callback stopCapture(channel.stop_token(), [&] { captureStop.request_stop(); });
    const auto pauseCapture = [&](std::chrono::milliseconds delay) {
        if (captureWake) WaitForSingleObject(captureWake.get(), static_cast<DWORD>(delay.count()));
        else if (!cancelled.stop_requested()) std::this_thread::sleep_for(delay);
    };
    if (cancelled.stop_requested()) return;
    const DisplaySize requested{mode.width, mode.height};
    std::unique_ptr<VirtualDisplayMode> display;
    if (uses_virtual_display(mode.view))
        display = std::make_unique<VirtualDisplayMode>(requested, data_folder(), mode.displayScale,
                                                      mode.singleDisplay || mode.view == View::guestDisplay);
    const auto active = MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
    const bool fullAppDisplay = runner && runner->force_fullscreen();
    HMONITOR monitor{};
    HWND primaryWindow{};
    HWND gameWindow{};
    std::unique_ptr<DesktopCapture> capture;
    const auto prepareAppWindow = [&](HWND window, HWND primary) {
        return game->owns(window) &&
            (!gameDisplay || place_local_game(window, *gameDisplay, fullAppDisplay && window == primary)) &&
            game->owns(window);
    };
    if (game) {
        gameWindow = game->window(cancelled, [&](HWND window) {
            if (!prepareAppWindow(window, window)) return false;
            if (!runner) SetForegroundWindow(window);
            try { capture = std::make_unique<DesktopCapture>(window, fps); }
            catch (const WindowCaptureUnavailable&) { return false; }
            return true;
        });
        if (!gameWindow) return;
        primaryWindow = gameWindow;
    }
    for (int attempt = 0; !capture; ++attempt) {
        monitor = display ? display->monitor() : active;
        try {
            capture = std::make_unique<DesktopCapture>(monitor, fps);
        } catch (const std::system_error& error) {
            const auto code = error.code().value();
            if (attempt == 5 || (code != E_INVALIDARG && code != E_HANDLE && code != DXGI_ERROR_ACCESS_LOST)) throw;
            // Display topology applies before the capture service sees the new monitor.
            pauseCapture(60ms);
            if (cancelled.stop_requested()) return;
        }
    }
    const auto actual = capture->size();
    const bool resized = actual.width != mode.width || actual.height != mode.height;
    if (display && resized)
        throw std::runtime_error("The virtual display did not enter the requested resolution");
    const auto picture = runner ? app_picture : fit_picture;
    const auto bounds = picture(actual, requested);
    const bool fitsAtNativeSize = actual.width >= 320 && actual.height >= 200 && !(actual.width % 2) &&
        !(actual.height % 2) && actual.width <= requested.width && actual.height <= requested.height;
    const auto encoded = !gameWindow && fitsAtNativeSize ? actual : requested;
    auto captureSize = actual;
    std::unique_ptr<FrameScaler> scaler;
    if (encoded.width != actual.width || encoded.height != actual.height)
        scaler = std::make_unique<FrameScaler>(capture->device(), actual, encoded, bounds, true);
    const auto scale = mode.displayScale ? display->scale() : 0;
    const std::array dimensions{static_cast<char>(encoded.width & 0xff), static_cast<char>(encoded.width >> 8),
        static_cast<char>(encoded.height & 0xff), static_cast<char>(encoded.height >> 8),
        static_cast<char>(scale & 0xff), static_cast<char>(scale >> 8)};
    channel.send(Message::ready, std::span(dimensions).first(mode.displayScale ? 6 : 4));
    channel.configure_video_transport();
    // Maintain roughly the same per-pixel budget from FHD to 4K.
    const bool lowerRates = supports_4k_low_rates(encoded.width, encoded.height);
    const bool highGameRate = mode.view == View::game;
    const auto validRate = [&](unsigned rate) {
        return valid_video_rate(rate, lowerRates) || (highGameRate && rate == highGameVideoRate);
    };
    const auto bitsPerSecond = [&](unsigned rate) {
        return highGameRate ? video_bitrate(rate, 1920, 1080) : video_bitrate(rate, encoded.width, encoded.height);
    };
    std::vector<char> initialRate;
    if (channel.receive(initialRate) != Message::videoRate || initialRate.size() != 1 ||
        !validRate(static_cast<unsigned char>(initialRate[0])))
        throw Error{L"뷰어가 올바르지 않은 초기 영상 비트레이트를 보냈습니다."};
    auto videoRate = static_cast<unsigned>(static_cast<unsigned char>(initialRate[0]));
    auto encoder = std::make_unique<NvencEncoder>(capture->device(), encoded.width, encoded.height, fps,
                                                   bitsPerSecond(videoRate));
    std::unique_ptr<InputTarget> input;
    std::atomic<HWND> inputWindow{gameWindow};
    auto inputMode = mode;
    if (game) {
        inputMode.width = static_cast<std::uint16_t>(encoded.width);
        inputMode.height = static_cast<std::uint16_t>(encoded.height);
        if (!runner) input = std::make_unique<InputTarget>(inputMode, [game](HWND window) { return window && game->owns(window); });
    } else input = std::make_unique<InputTarget>(monitor, mode, bounds);
    std::unique_ptr<SecureDesktop> secure;
    if (!managedEvent.empty())
        secure = std::make_unique<SecureDesktop>(managedEvent, requested, encoded, capture->device(), captureWake);
    channel.send(Message::videoRate, initialRate);

    std::atomic<bool> viewerClosed{};
    AudioRequest sendAudio;
    std::atomic<AudioState> audioState{AudioState::starting};
    AudioBuffer audio;
    DesktopOutput output(channel, audio, sendAudio, viewerClosed);
    std::unique_ptr<Clipboard> clipboard;
    if (channel.shares_clipboard()) {
        clipboard = std::make_unique<Clipboard>(data_folder() / L"Clipboard", [&] { output.wake_clipboard(); }, true);
        output.clipboard(*clipboard);
    }
    std::jthread audioWorker;
    DWORD audioProcess{};
    const auto startAudio = [&](HWND window) {
        DWORD pid{};
        if (window && (!GetWindowThreadProcessId(window, &pid) || !pid)) return;
        if (audioWorker.joinable() && pid == audioProcess) return;
        audioWorker = {};
        audio.clear();
        audioProcess = pid;
        const auto folder = pid ? std::filesystem::path{} : data_folder();
        audioWorker = std::jthread([&, folder, pid](std::stop_token stop) {
            capture_remote_audio(stop, audio, sendAudio, audioState, folder, [&] { output.wake_audio(); }, pid);
        });
    };
    if (channel.can_stream_audio()) startAudio(gameWindow);
    std::atomic<unsigned> requestedRate{};
    std::exception_ptr inputFailure;
    std::jthread writer([&](std::stop_token stop) { output.run(stop); });
    const auto hostDesktop = GetThreadDesktop(GetCurrentThreadId());
    std::jthread readInput([&] {
        // Anchor input to the same user desktop the host is streaming.
        if (!hostDesktop || (GetThreadDesktop(GetCurrentThreadId()) != hostDesktop &&
                             !SetThreadDesktop(hostDesktop))) {
            inputFailure = std::make_exception_ptr(std::runtime_error("Cannot bind remote input to the host desktop"));
            viewerClosed.store(true);
            captureStop.request_stop();
            return;
        }
        try {
            std::vector<char> payload;
            const bool padAvailable = game && (gamepad || (runner && runner->has_gamepad()));
            const bool relativePointer = runner && runner->has_gamepad();
            if (game) output.control(Message::gamepadStatus, padAvailable ? 1 : 0);
            const auto reportGamepad = [&](const GamepadReport& report) {
                if (!padAvailable) return;
                if (gamepad) gamepad->report(report);
                else runner->report(report);
            };
            InputStatus reportedInput = InputStatus::available;
            const auto reportInput = [&](InputStatus status) {
                if (channel.reports_input_status() && status != reportedInput) {
                    reportedInput = status;
                    output.control(Message::inputStatus, static_cast<char>(status));
                }
            };
            while (!viewerClosed.load()) {
                auto type = channel.receive(payload);
                try {
                    const HWND appWindow = inputWindow.load();
                    const bool wasRelative = runner && !relativePointer && runner->relative_input();
                    const bool runnerReady = runner && runner->select_window(*game, appWindow);
                    if (wasRelative && !runner->relative_input()) output.control(Message::appInputMode, appWindowGame);
                    const bool appFocused = !game || runner || input->select_app_window(appWindow);
                    if (!appFocused) {
                        input->release();
                        reportInput(InputStatus::desktopUnavailable);
                        reportGamepad({});
                    } else if (runner) {
                        reportInput(runnerReady ? InputStatus::available : InputStatus::desktopUnavailable);
                    } else if (game) reportInput(input->status());
                    if (type == Message::appMenuPress && payload.empty()) {
                        if (runner) {
                            auto snapshot = runner->open_menu(*game, appWindow);
                            if (!snapshot.empty()) {
                                output.app_menu(std::move(snapshot));
                                continue;
                            }
                        }
                        const auto leftDown = button_event(MouseButton::left, true);
                        payload.assign(leftDown.begin(), leftDown.end());
                        type = Message::button;
                    }
                    if (type == Message::appInputMode && payload.empty())
                        output.control(Message::appInputMode, relativePointer ? appRelative :
                                       runner ? appWindowGame : appNativeGame);
                    else if (type == Message::appInputMode && runner && !relativePointer && payload.size() == 1 &&
                             (payload[0] == appAbsolute || payload[0] == appRelative)) {
                        const bool enable = payload[0] == appRelative;
                        const bool active = runner->set_relative_input(*game, appWindow, enable);
                        output.control(Message::appInputMode, active ? appWindowGameRelative :
                                       enable ? appWindowGameUnavailable : appWindowGame);
                    }
                    else if (type == Message::appMenuSelect && runner)
                        runner->choose_menu(*game, appWindow, payload);
                    else if (type == Message::videoRate &&
                             payload.size() == 1 && validRate(static_cast<unsigned char>(payload[0])))
                        requestedRate.store(static_cast<unsigned char>(payload[0]));
                    else if (type == Message::audioControl && channel.can_stream_audio() &&
                             payload.size() == 1 && (payload[0] == 0 || payload[0] == 1)) {
                        sendAudio.set(payload[0] != 0);
                        if (!payload[0]) audio.clear();
                        output.wake_audio();
                    } else if (type == Message::clipboard && clipboard) clipboard->accept(payload);
                    else if (game && type == Message::gamepad && valid_gamepad_report(payload)) {
                        if (appFocused && padAvailable && (!runner || runnerReady)) {
                            GamepadReport state{};
                            std::ranges::copy(payload, state.begin());
                            reportGamepad(state);
                        }
                    } else if (runner && is_consent_input(type)) {
                        runner->apply(*game, appWindow, inputMode, type, payload);
                    } else if (game && type == Message::release && payload.empty()) {
                        input->release();
                        reportGamepad({});
                    } else if (game && is_consent_input(type)) {
                        if (appFocused) {
                            input->apply(type, payload);
                            reportInput(input->status());
                        }
                    } else if (!game) {
                        if (const auto status = secure ? secure->forward(type, payload) : std::nullopt) {
                            input->release();
                            reportInput(*status);
                        } else {
                            input->apply(type, payload);
                            reportInput(input->status());
                        }
                    } else if ((type != Message::keepAlive && type != Message::release) || !payload.empty())
                        throw std::runtime_error("Invalid app session input");
                }
                catch (...) { inputFailure = std::current_exception(); break; }
            }
        } catch (...) {
            // A socket close interrupts the reader when either participant leaves.
        }
        if (input) input->release();
        if (runner) runner->release(*game);
        viewerClosed.store(true);
        captureStop.request_stop();
    });
    struct StopReader {
        Channel& channel;
        std::atomic<bool>& closed;
        ~StopReader() { closed.store(true); channel.stop(); }
    } stopReader{channel, viewerClosed};

    std::vector<std::byte> packet;
    bool firstFrame = true;
    const auto measurementStart = Clock::now();
    FrameMeasurements measurements{};
    std::optional<CursorShape> sentCursor;
    auto reportedAudio = AudioState::starting;
    bool showingSecure{};
    auto desktopRecoveryDeadline = Clock::time_point::min();
    const auto capture_access_interrupted = [](const std::runtime_error& error) {
        const auto* failure = dynamic_cast<const std::system_error*>(&error);
        if (!failure) return false;
        const auto code = failure->code().value();
        return code == E_ACCESSDENIED || code == DXGI_ERROR_ACCESS_LOST;
    };
    bool lastFrameSecure{};
    bool captureSourceChanged{};
    bool refreshIdle{};
    auto nextGameKeyFrame = Clock::now();
    const auto collectFrames = [&] {
        while (encoder->pending() && output.accepts_video()) {
            const auto complete = encoder->receive(packet);
            if (!complete) break;
            output.video(packet, complete->measurements, complete->encodedAt);
        }
    };
    const auto sendFrame = [&](ID3D11Texture2D& frame, bool secureFrame, Clock::time_point captured,
                               DesktopCapture::FrameLease lease) {
        if (cancelled.stop_requested()) return false;
        ++measurements[capturedCount];
        const bool transition = captureSourceChanged || secureFrame != lastFrameSecure;
        if (!output.accepts_video() || !encoder->accepts_input() || (transition && encoder->pending())) {
            ++measurements[skippedCount];
            return false;
        }
        const auto encoding = Clock::now();
        const bool refresh = game && Clock::now() >= nextGameKeyFrame;
        if (transition) {
            encoder->clear_input_surfaces();
            captureSourceChanged = false;
        }
        const bool scaled = !secureFrame && scaler;
        const auto surface = secureFrame || scaled ? NvencEncoder::Surface::owned : NvencEncoder::Surface::capture;
        measurements[captureElapsedUs] = static_cast<std::uint32_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(std::max(captured, measurementStart) - measurementStart).count());
        if (!encoder->submit(scaled ? scaler->draw(frame, encoder->input_index()) : frame,
                             firstFrame || refresh || transition, surface, std::move(lease), measurements, encoding)) {
            ++measurements[skippedCount];
            return false;
        }
        if (game && (firstFrame || refresh)) nextGameKeyFrame = Clock::now() + 2s;
        firstFrame = false;
        refreshIdle = false;
        lastFrameSecure = secureFrame;
        if (secureFrame) {
            // The secure-desktop uploader reuses its texture on the next read.
            if (const auto ready = encoder->completion_event()) {
                const HANDLE waits[]{ready, captureWake.get()};
                const auto result = WaitForMultipleObjects(captureWake ? 2 : 1, waits, FALSE, 1000);
                if (result == WAIT_OBJECT_0 + 1) return true;
                if (result != WAIT_OBJECT_0) throw std::runtime_error("Timed out encoding a secure desktop frame");
            }
        }
        collectFrames();
        return true;
    };
    try {
        auto nextSessionCheck = Clock::now();
        auto retryCapture = Clock::now() + 1500ms;
        auto lastCapture = Clock::now();
        bool gameWindowVisible = true;
        const auto switchGameCapture = [&](HWND window) {
            capture = std::make_unique<DesktopCapture>(window, fps, &capture->device());
            captureSourceChanged = true;
            gameWindow = window;
            firstFrame = true;
            lastCapture = Clock::now();
            if (channel.can_stream_audio()) startAudio(window);
        };
        while (!viewerClosed.load() && !cancelled.stop_requested()) {
            if (channel.video_needs_key_frame()) firstFrame = refreshIdle = true;
            collectFrames();
            if (gameSession && Clock::now() >= nextSessionCheck) {
                if (!gameSession->active()) throw std::runtime_error("The separate game session is no longer active");
                if (!game->running()) throw std::runtime_error("실행한 게임이 종료되었습니다.");
                const auto windows = game->windows(primaryWindow, gameWindow, capture->closed());
                primaryWindow = windows.primary;
                if (const HWND visible = windows.active) {
                    gameWindowVisible = true;
                    if (!encoder->pending() && (visible != gameWindow || (Clock::now() >= retryCapture &&
                        (capture->closed() || Clock::now() - lastCapture >= 1500ms)))) {
                        auto retryDelay = 5s;
                        try {
                            if (visible == gameWindow || prepareAppWindow(visible, primaryWindow)) switchGameCapture(visible);
                        }
                        catch (const WindowCaptureUnavailable&) { retryDelay = 0s; }
                        catch (const std::system_error&) {
                            if (IsWindow(visible) && game->owns(visible) &&
                                game->windows(primaryWindow, gameWindow, capture->closed()).active == visible) throw;
                        }
                        retryCapture = Clock::now() + retryDelay;
                    }
                } else {
                    gameWindowVisible = false;
                }
                inputWindow.store(gameWindowVisible && !capture->closed() ? gameWindow : nullptr);
                nextSessionCheck = Clock::now() + 250ms;
            }
            if (channel.can_stream_audio()) {
                const auto status = audioState.load();
                if (status != reportedAudio) {
                    const char code = static_cast<char>(status);
                    output.control(Message::audioStatus, code);
                    reportedAudio = status;
                }
            }
            if (channel.can_receive_cursor()) {
                const auto cursor = showingSecure ? CursorShape::arrow : current_cursor_shape();
                if (cursor != sentCursor) {
                    const auto value = static_cast<char>(cursor);
                    output.control(Message::cursorShape, value);
                    sentCursor = cursor;
                }
            }
            if (encoder->pending() && requestedRate.load() != 0) {
                pauseCapture(4ms);
                continue;
            }
            if (const auto pending = encoder->pending() ? 0u : requestedRate.exchange(0); pending != 0) {
                if (pending != videoRate) {
                    try {
                        encoder->set_bitrate(bitsPerSecond(pending));
                        videoRate = pending;
                        firstFrame = true;
                    } catch (const std::exception&) {
                        // Keep the previous setting when the driver rejects a rate change.
                    }
                }
                const char rateAck = static_cast<char>(videoRate);
                output.control(Message::videoRate, rateAck);
            }
            const auto sendSecureFrame = [&](ID3D11Texture2D& frame) {
                return sendFrame(frame, true, Clock::now(), {});
            };
            if (secure && secure->read(sendSecureFrame)) {
                showingSecure = true;
                desktopRecoveryDeadline = Clock::time_point::min();
                pauseCapture(16ms);
                continue;
            }
            if (showingSecure) {
                if (encoder->pending()) {
                    pauseCapture(4ms);
                    continue;
                }
                if (desktopRecoveryDeadline == Clock::time_point::min())
                    desktopRecoveryDeadline = Clock::now() + 2s;
                try {
                    capture = std::make_unique<DesktopCapture>(monitor, fps, &capture->device());
                } catch (const std::runtime_error& error) {
                    if (!capture_access_interrupted(error) || Clock::now() >= desktopRecoveryDeadline) throw;
                    pauseCapture(30ms);
                    continue;
                }
                captureSourceChanged = true;
                firstFrame = true;
                showingSecure = false;
            }
            if (game && (capture->closed() || !gameWindowVisible)) {
                pauseCapture(16ms);
                continue;
            }
            const auto consume = [&](ID3D11Texture2D& frame, Clock::time_point captured, DesktopCapture::FrameLease lease) {
                if (gameWindow) {
                    lastCapture = Clock::now();
                    const auto current = capture->size();
                    if (current.width != captureSize.width || current.height != captureSize.height) {
                        captureSize = current;
                        captureSourceChanged = true;
                        scaler.reset();
                        if (current.width != encoded.width || current.height != encoded.height)
                            scaler = std::make_unique<FrameScaler>(capture->device(), current, encoded,
                                                                  picture(current, encoded), true);
                        firstFrame = true;
                    }
                }
                sendFrame(frame, false, captured, std::move(lease));
            };
            try {
                const auto completion = encoder->completion_event();
                const auto encoderReady = completion && output.accepts_video() ? completion : nullptr;
                if (capture->read_frame(16, consume, captureWake, encoderReady, channel.video_feedback_event(),
                                        !encoder->pending(), channel.uses_video_datagrams()))
                    desktopRecoveryDeadline = Clock::time_point::min();
                else if (refreshIdle && output.accepts_video() && encoder->accepts_input())
                    capture->read_latest(consume);
            }
            catch (const std::runtime_error& error) {
                if (cancelled.stop_requested()) break;
                if (game && capture->closed()) continue;
                const bool interrupted = capture_access_interrupted(error);
                if (!secure || (!capture->closed() && !interrupted)) throw;
                if (secure->read(sendSecureFrame, true)) {
                    desktopRecoveryDeadline = Clock::time_point::min();
                } else {
                    if (!interrupted) throw;
                    const auto now = Clock::now();
                    if (desktopRecoveryDeadline == Clock::time_point::min()) desktopRecoveryDeadline = now + 2s;
                    if (now >= desktopRecoveryDeadline) throw;
                    pauseCapture(30ms);
                }
                showingSecure = true;
            }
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

void host_session(Channel& channel, Mode mode, std::wstring_view managedEvent) {
    if (mode.view == View::game) {
        send_status(channel, "Start the dedicated FW3 game host in the separate Windows session");
        return;
    }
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
    try { stream_desktop(channel, mode, managedEvent); }
    catch (const Error& error) { send_status(channel, utf8(error.message)); }
    catch (const std::exception& error) { send_status(channel, error.what()); }
    if (uses_virtual_display(mode.view)) {
        try { restore_remote_display(data_folder()); } catch (...) {}
    }
}

void host_game_session(Channel& channel, Mode mode, const GameSession& session, GamepadBroker* gamepad) {
    try {
        if (mode.view != View::game || !session.active())
            throw Error{L"별도로 활성화된 게임 세션을 찾을 수 없습니다."};
        auto entries = game_entries(data_folder());
        if (session.local()) std::erase_if(entries, [](const auto& entry) { return !entry.applicationId.empty(); });
        std::string catalog;
        for (const auto& entry : entries) catalog += entry.id + '\t' + utf8(entry.title) + '\n';
        if (catalog.size() > gameCatalogLimit) throw Error{L"게임 목록이 너무 큽니다."};
        channel.send(Message::gameCatalog, catalog);
        std::vector<char> selection;
        auto message = channel.receive(selection);
        for (int probe = 0; message == Message::gameClockProbe && probe < 8; ++probe) {
            const auto received = Clock::now();
            const std::array timestamps{monotonic_microseconds(received), monotonic_microseconds(Clock::now())};
            channel.send(Message::gameClockReply,
                         {reinterpret_cast<const char*>(timestamps.data()), sizeof(timestamps)});
            message = channel.receive(selection);
        }
        if (message != Message::gameSelect) return;
        const std::string_view id(selection.data(), selection.size());
        if (!valid_game_id(id)) throw Error{L"등록된 게임 ID를 선택하세요."};
        const auto game = std::ranges::find(entries, id, &GameEntry::id);
        if (game == entries.end()) throw Error{L"선택한 게임은 이 계정에 등록되어 있지 않습니다."};
        if (session.local()) {
            const DisplaySize size{mode.width, mode.height};
            VirtualDisplayMode display(size, data_folder(), 0, false, false);
            const auto monitor = display.monitor();
            MONITORINFO bounds{sizeof(bounds)};
            if (!GetMonitorInfoW(monitor, &bounds)) throw Error{L"게임용 가상 모니터를 찾을 수 없습니다."};
            AppRunner runner(game->executable, bounds.rcMonitor, game->forceFullscreen);
            const RunningGame process(session, *game, &runner);
            stream_desktop(channel, mode, {}, &session, &process, nullptr, &bounds.rcMonitor, &runner);
            return;
        }
        if (mode.width != 1920 || mode.height != 1080)
            throw Error{L"폰 해상도에 맞추려면 PC에서 로컬 게임 호스트를 실행하세요."};
        if (gamepad) gamepad->begin();
        struct FinishController {
            GamepadBroker* gamepad;
            ~FinishController() { if (gamepad) gamepad->finish(); }
        } finish{gamepad};
        const RunningGame process(session, *game);
        stream_desktop(channel, mode, {}, &session, &process, gamepad);
    } catch (const Error& error) {
        if (!error.interrupted) send_status(channel, utf8(error.message));
    } catch (const std::exception& error) {
        send_status(channel, error.what());
    }
}

} // namespace fw3::transfer::remote
