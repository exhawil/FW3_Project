#include "remote_login.hpp"
#include "Updates/deployment.hpp"
#include "../FW3 UI_Core/Fw3Json.hpp"
#include "ssh_enroll.hpp"
#include "relay_client.hpp"
#include "relay_websocket.hpp"
#include "Relay/relay_server.hpp"
#include <windows.h>
#include <shellapi.h>
#include <process.h>
#include "transfer.hpp"
#include "folder_sync.hpp"
#include "transfer_records.hpp"
#include "android_usb.hpp"
#include "android_toolbar.hpp"
#include "wifi_direct.hpp"
#include "wait_stop.hpp"
#include "Fw3DocumentUi.hpp"
#include "remote_channel.hpp"
#ifdef FW3_REMOTE_CONTROL
#include "remote_audio.hpp"
#include "remote_capture.hpp"
#include "remote_child_session.hpp"
#include "remote_decoder.hpp"
#include "remote_display.hpp"
#include "remote_driver.hpp"
#include "remote_gamepad_broker.hpp"
#include "remote_games.hpp"
#include "remote_host_control.hpp"
#include "remote_incoming_frames.hpp"
#include "remote_input.hpp"
#include "remote_playout.hpp"
#include "remote_presenter.hpp"
#include "remote_session.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <wtsapi32.h>
#endif

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <limits>
#include <thread>

namespace transfer = fw3::transfer;

namespace {

std::stop_source cancel;

BOOL WINAPI interrupt(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    cancel.request_stop();
    return TRUE;
}

bool write_output(HANDLE output, std::wstring_view value) {
    DWORD mode{}, written{};
    if (GetConsoleMode(output, &mode)) {
        while (!value.empty()) {
            if (!WriteConsoleW(output, value.data(), static_cast<DWORD>(value.size()), &written, nullptr) || !written) return false;
            value.remove_prefix(written);
        }
    } else {
        const auto encoded = transfer::utf8(value);
        std::string_view bytes(encoded);
        while (!bytes.empty()) {
            if (!WriteFile(output, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) || !written) return false;
            bytes.remove_prefix(written);
        }
    }
    return true;
}

void print(DWORD channel, std::wstring_view value) {
    write_output(GetStdHandle(channel), value);
}

void announce_wifi_direct_to_app(std::wstring_view name, std::wstring_view ssid) {
    const auto window = FindWindowW(L"FW3TransferWindow", nullptr);
    if (!window) return;
    transfer::WifiDirectHostNotice notice{GetCurrentProcessId()};
    std::copy_n(name.begin(), std::min(name.size(), std::size(notice.deviceName) - 1), notice.deviceName);
    std::copy_n(ssid.begin(), std::min(ssid.size(), std::size(notice.ssid) - 1), notice.ssid);
    COPYDATASTRUCT message{transfer::wifi_direct_host_copydata, sizeof(notice), &notice};
    DWORD_PTR result{};
    SendMessageTimeoutW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&message), SMTO_ABORTIFHUNG, 1000, &result);
}

void help(DWORD channel) {
    print(channel, L"FW3 Transfer\n"
                   L"  fw3lan peers [--versions]            Discover nearby devices and optionally their Transfer versions\n"
                   L"  fw3lan remote-login [IPv4 [host-key]] Open FW3 Linux remote login\n"
                   L"  fw3lan wifi-direct host              Open a Wi-Fi Direct group until Ctrl+C\n"
                   L"  fw3lan images allow|revoke <client-key>  Authorize ZIP image conversion on this PC\n"
                   L"  fw3lan images <IPv4> <host-key> <input.zip> <new-folder> <png|jpg|bmp|tiff>\n"
                   L"  fw3lan send [--device <key>] [--progress] [--retry] [--limit-kib <rate>] <IPv4|relay> <path> [path ...]\n"
                   L"  fw3lan receive [folder] [--once] [--progress] [--items <1,3,...>]\n"
                   L"  fw3lan name [display name | --reset]\n"
                   L"  fw3lan sync <IPv4> <peer-key> <folder>  Synchronize a Windows folder until Ctrl+C\n"
                   L"  fw3lan history [--json]              List recent transfers\n"
                   L"  fw3lan android-usb [--virtual [--dpi N]]   Open an authorized USB Android screen\n"
                   L"  fw3lan android-wifi [--dpi N]        Open a virtual screen over paired wireless ADB\n"
                   L"  fw3lan android-pair <IP:port> [connection-IP:port]   Read the pairing code from stdin and connect\n"
                   L"  fw3lan android-connect <IP:port>     Connect an already paired wireless ADB device\n"
                   L"  fw3lan relay-configure <host> <port> <key-file>\n"
                   L"  fw3lan cloudflare-install            Download and verify the Cloudflare connector\n"
                   L"  fw3lan cloudflare-configure <.fw3tunnel>   Enable PC relay at next start\n"
                   L"  fw3lan relay-serve <bind-address> <port> <members-file>\n"
                   L"  fw3lan relay-clear                    Remove saved relay settings\n"
                   L"  fw3lan update check|verify|run        List versions, verify packages, or wake service (admin)\n"
                   L"  fw3lan deploy status|diff|pilot <device-id>|revoke <key-id>|cancel <device-id>\n"
                   L"  fw3lan deploy list|publish            Show or publish newer MSIs in the deployment folder\n"
                   L"  fw3lan deploy import <folder>         Import local MSI files and publish newer versions\n"
                   L"  fw3lan remote-id                     Show this PC's pairing fingerprint\n"
#ifdef FW3_REMOTE_CONTROL
                   L"  fw3lan remote-host <viewer-key>      Accept control only from the specified device\n"
                   L"  fw3lan game-register <id> <name> <full-exe-path> [--force-fullscreen]   Register for the current Windows account\n"
                   L"  fw3lan game-register-app <id> <name> <AUMID> <exe-name>   Register an Xbox or Microsoft Store game\n"
                   L"  fw3lan game-remove <id>              Remove an app from this account's catalog\n"
                   L"  fw3lan games                         List this account's registered games\n"
                   L"  fw3lan game-session                  Verify the current session can host games\n"
                   L"  fw3lan game-child-setting <status|enable|disable>   Configure Windows child sessions (changes require administrator)\n"
                   L"  fw3lan game-child [<viewer-key> [--gamepad]]   Host games in a Windows child session (Ctrl+C stops)\n"
                   L"  fw3lan gamepad-approval <allow|revoke> <local-user>   Approve the game account (administrator)\n"
                   L"  fw3lan game-host <viewer-key> [--gamepad]   Serve games from the current RDP session\n"
                   L"  fw3lan game-host-local <viewer-key>   Serve registered Win32 games on a virtual display\n"
                   L"  fw3lan game-list <IPv4> <host-key>   List games available to this viewer\n"
                   L"  fw3lan game-connect <IPv4> <host-key> [<id>]   Choose a game or start it by ID\n"
                   L"  fw3lan remote-connect <IPv4|relay> <key> [--extend|--guest-display]   Open a remote screen\n"
                   L"  fw3lan remote-media <IPv4> <key> <previous|play-pause|next|stop|volume-down|mute|volume-up>\n"
                   L"  fw3lan remote-routing [on|off]\n"
                   L"  fw3lan remote-probe <IPv4|relay> <key> [--direct|--login] [--1080p|--1440p|--4k] [--extend|--guest-display] [--fps 30|60] [--switch-fps 30|60] [--mbps <rate>] [--show] [--interpolate] [--enhance] [--details] [--trace <tsv>]\n"
                   L"  fw3lan remote-display status         Check the virtual display driver\n"
                   L"  fw3lan remote-display layout         List active monitors without changing them\n"
                   L"  fw3lan remote-display idle           Detach the FW3-managed virtual monitor when idle\n"
                   L"  fw3lan remote-display install        Set up the packaged driver (administrator)\n"
                   L"  fw3lan remote-display refresh        Load changed modes for the FW3-managed driver (administrator)\n"
                   L"  fw3lan remote-display remove         Remove the FW3-managed driver (administrator)\n"
                   L"  fw3lan remote-recover                Retry pending display and audio recovery\n"
#endif
                   L"  fw3lan --help\n\n"
                   L"Close the GUI from the tray before running receive. Ctrl+C stops the receiver.\n"
                   L"The default destination is Documents\\FW3 Data\\FW3 Transfer\\Received.\n"
                   L"--progress reports the current file, bytes and speeds on standard error.\n"
                   L"Output is UTF-8 TSV when redirected. Transfers report total and resumed bytes.\n");
}

std::wstring result_line(const wchar_t* operation, const transfer::Result& result) {
    return std::wstring(operation) + L"\t" + std::to_wstring(result.bytes) + L"\t" +
           std::to_wstring(result.resumed) + L"\t" + result.path.native() + L"\n";
}

class ProgressLog {
public:
    void operator()(const transfer::ProgressInfo& state) {
        const auto now = GetTickCount64();
        if (!state.complete && previous_ && now - previous_ < 500) return;
        previous_ = state.complete ? 0 : now;
        print(STD_ERROR_HANDLE, state.file + L"  " + std::to_wstring(state.done) + L" / " +
              std::to_wstring(state.total) + L" B  current " +
              transfer::format_progress_bytes(state.currentRate) + L"/s  average " +
              transfer::format_progress_bytes(state.averageRate) + L"/s\n");
    }
private:
    ULONGLONG previous_{};
};

std::vector<size_t> selected_items(std::wstring_view input) {
    std::vector<size_t> indexes;
    while (!input.empty()) {
        const auto separator = input.find(L',');
        const auto field = input.substr(0, separator);
        size_t number{};
        if (field.empty()) return {};
        for (const wchar_t digit : field) {
            if (digit < L'0' || digit > L'9') return {};
            const auto value = static_cast<size_t>(digit - L'0');
            if (number > (std::numeric_limits<size_t>::max() - value) / 10) return {};
            number = number * 10 + value;
        }
        if (!number) return {};
        indexes.push_back(number - 1);
        if (separator == input.npos) {
            std::ranges::sort(indexes);
            if (std::ranges::adjacent_find(indexes) != indexes.end()) return {};
            return indexes;
        }
        input.remove_prefix(separator + 1);
    }
    return {};
}

std::wstring history_line(const transfer::TransferRecord& record) {
    return transfer::record_time(record) + L"\t" + (record.incoming ? L"received" : L"sent") + L"\t" +
           (record.success ? L"ok" : L"failed") + L"\t" + record.peer + L"\t" +
           std::to_wstring(record.bytes) + L"\t" + std::to_wstring(record.seconds) + L"\t" +
           record.path.native() + L"\t" + record.status + L"\n";
}

int print_history(bool json) {
    const auto output = GetStdHandle(STD_OUTPUT_HANDLE);
    std::wstring buffer = json ? L"[" : L"";
    bool first = true;
    for (const auto& record : transfer::read_records(transfer::data_folder())) {
        if (!json) buffer += history_line(record);
        else {
            constexpr auto quote = fw3::json::quoted_text<wchar_t>;
            if (!first) buffer += L',';
            first = false;
            buffer += L"{\"time\":" + quote(transfer::record_time(record)) +
                L",\"direction\":" + (record.incoming ? L"\"received\"" : L"\"sent\"") +
                L",\"success\":" + (record.success ? L"true" : L"false") +
                L",\"peer\":" + quote(record.peer) + L",\"bytes\":" + std::to_wstring(record.bytes) +
                L",\"seconds\":" + std::to_wstring(record.seconds) + L",\"path\":" + quote(record.path.native()) +
                L",\"status\":" + quote(record.status) + L"}";
        }
        if (buffer.size() >= 8192) {
            if (!write_output(output, buffer)) return 1;
            buffer.clear();
        }
    }
    if (json) buffer += L"]\n";
    return write_output(output, buffer) ? 0 : 1;
}

struct Handle {
    HANDLE value{};
    ~Handle() { if (value) CloseHandle(value); }
};

#ifdef FW3_REMOTE_CONTROL
std::optional<long long> probe_p95(std::vector<long long>& values) {
    if (values.empty()) return std::nullopt;
    const auto index = (values.size() * 95 + 99) / 100 - 1;
    const auto percentile = values.begin() + index;
    std::ranges::nth_element(values, percentile);
    return *percentile;
}

std::wstring probe_percentile(std::wstring_view name, std::vector<long long>& values) {
    const auto p95 = probe_p95(values);
    return p95 ? std::wstring(name) + L"\t" + std::to_wstring(*p95) + L"\n" : std::wstring{};
}

std::wstring probe_frame_cadence(std::wstring_view name, std::vector<long long>& gaps, long long trailing) {
    const auto p95 = probe_p95(gaps);
    const std::wstring prefix(name);
    auto report = prefix + L"_tail_us\t" + std::to_wstring(trailing) + L"\n";
    if (!p95) return report;
    report += prefix + L"_gap_p95_us\t" + std::to_wstring(*p95) + L"\n";
    report += prefix + L"_gap_max_us\t" + std::to_wstring(*std::ranges::max_element(gaps)) + L"\n";
    if (*p95 > 0)
        report += prefix + L"_fps_at_p95_gap\t" + std::to_wstring(1'000'000. / *p95) + L"\n";
    return report;
}

int remote_probe(std::wstring_view address, std::string_view key, transfer::remote::Mode mode,
                 unsigned megabits, bool show, bool interpolate, bool enhance, bool details,
                 const transfer::fs::path& tracePath, std::stop_token stop,
                 const std::optional<transfer::WifiDirectEndpoint>& directEndpoint = {}, unsigned switchFps = 0) {
    namespace remote = transfer::remote;
    using Clock = std::chrono::steady_clock;
    struct ProbeOutput {
        HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
        void report(std::wstring_view line) const { write_output(output, line); }
    } output;
    using namespace std::chrono_literals;
    const transfer::Network network;
    const auto started = Clock::now();
    const auto channel = remote::connect(address, key, transfer::data_folder(), mode, stop, false, directEndpoint);
    if (switchFps && !channel->can_switch_source_fps())
        throw transfer::Error{L"상대 PC가 연결 중 원본 프레임률 변경을 지원하지 않습니다."};
    const auto authenticated = Clock::now();
    std::vector<char> packet;
    const auto check_status = [&](remote::Message type) {
        if (type == remote::Message::denied) throw transfer::Error{L"상대 PC에서 이 기기의 원격 제어를 허용하세요."};
        if (type == remote::Message::status) throw transfer::Error{transfer::wide({packet.data(), packet.size()})};
    };
    mode = channel->receive_ready(mode);
    auto selected = remote::defaultVideoRate;
    if (megabits) {
        const auto options = remote::video_rate_options(remote::supports_4k_low_rates(mode.width, mode.height));
        const auto choice = std::ranges::find_if(options, [&](unsigned rate) {
            return remote::video_bitrate(rate, mode.width, mode.height) == megabits * 1'000'000u;
        });
        if (choice == options.end()) throw transfer::Error{L"실제 인코딩 해상도에 지원되지 않는 비트레이트입니다."};
        selected = *choice;
    }
    const auto rate = static_cast<char>(selected);
    channel->send(remote::Message::videoRate, {&rate, 1});
    const auto ack = channel->receive(packet);
    check_status(ack);
    if (ack != remote::Message::videoRate || packet.size() != 1 || packet[0] != rate)
        throw transfer::Error{L"초기 영상 비트레이트를 적용하지 못했습니다."};
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    struct ProbeWindow {
        HWND handle{};
        ~ProbeWindow() { if (handle) DestroyWindow(handle); }
    } window;
    std::unique_ptr<remote::DisplayPresenter> display;
    remote::DisplaySize displaySize{};
    if (show) {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        window.handle = CreateWindowExW(WS_EX_TOOLWINDOW, L"Static", L"FW3 Transfer · 원격 영상 측정",
            WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, 1120, 670,
            nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!window.handle) throw transfer::Error{L"영상 측정 창을 열 수 없습니다."};
        displaySize = remote::active_display_size(MonitorFromWindow(window.handle, MONITOR_DEFAULTTOPRIMARY));
        display = std::make_unique<remote::DisplayPresenter>(window.handle, displaySize, stop);
        device = &display->device();
    } else remote::create_video_device(device.GetAddressOf());
    remote::VideoDecoder decoder(*device.Get(), mode.width, mode.height);
    std::unique_ptr<remote::FramePresenter> renderer;
    if (display) {
        renderer = std::make_unique<remote::FramePresenter>(*device.Get(), decoder.planes(), displaySize);
        if (interpolate) renderer->initialize_interpolation();
        if (enhance) renderer->initialize_enhancement();
    }
    const auto sampling = Clock::now();
    const auto deadline = sampling + 10s;
    std::atomic<bool> elapsed{};
    std::atomic<bool> firstFrameDecoded{};
    remote::IncomingFrames incoming;
    std::jthread reader, writer, datagrams;
    // Wake both queue waits and socket I/O before either worker is joined.
    struct StopProbe {
        remote::Channel& channel;
        std::jthread& reader;
        std::jthread& writer;
        std::jthread& datagrams;
        ~StopProbe() { reader.request_stop(); writer.request_stop(); datagrams.request_stop(); channel.stop(); }
    } cleanup{*channel, reader, writer, datagrams};
    reader = std::jthread([&](std::stop_token finished) {
        std::vector<char> data, video;
        try {
            const auto buffer = incoming.buffer_selector(data, video);
            while (!finished.stop_requested()) {
                const auto readStarted = tracePath.empty() ? Clock::time_point{} : Clock::now();
                std::chrono::microseconds bodyRead{};
                const auto type = channel->receive(data, &bodyRead, buffer);
                if (type != remote::Message::timedFrame &&
                    type != remote::Message::denied && type != remote::Message::status &&
                    type != remote::Message::sourceFps) continue;
                const auto readAt = Clock::now();
                auto& message = type == remote::Message::timedFrame ? video : data;
                if (!incoming.push({type, readAt, std::move(message), readStarted, bodyRead}, finished)) return;
            }
        } catch (...) { incoming.fail(std::current_exception()); }
    });
    if (channel->uses_video_datagrams()) {
        datagrams = std::jthread([&](std::stop_token finished) {
            try {
                channel->receive_video_datagrams(finished, incoming);
            } catch (...) { incoming.fail(std::current_exception()); }
            if (!finished.stop_requested()) channel->stop();
        });
    }
    writer = std::jthread([&](std::stop_token finished) {
        std::mutex mutex;
        std::unique_lock lock(mutex);
        std::condition_variable_any changed;
        bool switched{};
        try {
            for (auto next = sampling + 2s; !finished.stop_requested(); next += 2s) {
                changed.wait_until(lock, finished, next, [] { return false; });
                if (finished.stop_requested()) return;
                if (Clock::now() >= deadline) {
                    elapsed = true;
                    channel->stop();
                    return;
                }
                channel->send(remote::Message::keepAlive);
                if (switchFps && !switched && firstFrameDecoded.load()) {
                    const char fps = static_cast<char>(switchFps);
                    channel->send(remote::Message::sourceFps, {&fps, 1});
                    switched = true;
                }
            }
        } catch (...) { channel->stop(); }
    });
    remote::RemotePlayout playout(mode.framesPerSecond);
    std::uint64_t received{}, decoded{}, shown{}, generated{}, bytes{}, lateDrops{}, expiredBeforeDecode{}, swapDrops{};
    std::uint64_t interpolationCandidates{}, preparationTimeouts{}, presentationTimeouts{},
        enhanced{};
    std::uint64_t decodedAtSwitch{};
    bool fpsAcknowledged{};
    Clock::time_point firstDecoded{}, lastReceived{}, lastDecoded{}, lastShown{};
    std::vector<long long> bodyTimes, arrivalGaps, decodeTimes, decodeGaps, displayTimes, displayGaps, displayLateness;
    std::vector<long long> encodeTimes, queueTimes, sendTimes;
    std::optional<remote::FrameMeasurements> firstHost;
    remote::FrameMeasurements lastHost{};
    struct TraceFrame {
        remote::FrameMeasurements host{};
        long long readStarted{}, received{}, body{}, decodeStarted{}, decoded{}, present{};
        std::size_t bytes{};
        long long due{}, intermediate{};
        const char* interpolation{};
    };
    std::vector<TraceFrame> trace;
    if (!tracePath.empty()) trace.reserve(720);
    const auto us = [](auto duration) { return std::chrono::duration_cast<std::chrono::microseconds>(duration).count(); };
    const auto record_gap = [&](auto& series, auto& last, auto now) {
        if (last != Clock::time_point{}) series.push_back(us(now - last));
        last = now;
    };
    auto previousType = remote::Message::ready;
    while (!stop.stop_requested() && !elapsed) {
        if (show) {
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if (!IsWindow(window.handle)) return 130;
        }
        std::optional<remote::IncomingFrame> next;
        try { next = incoming.take(packet, previousType, stop); }
        catch (...) {
            if (!elapsed && !stop.stop_requested()) throw;
            break;
        }
        if (!next) break;
        const auto type = next->type;
        previousType = type;
        packet = std::move(next->data);
        check_status(type);
        if (type == remote::Message::sourceFps) {
            if (!switchFps || packet.size() != 1 || packet[0] != static_cast<char>(switchFps))
                throw transfer::Error{L"상대 PC가 요청한 원본 프레임률을 적용하지 못했습니다."};
            fpsAcknowledged = true;
            decodedAtSwitch = decoded;
            playout = remote::RemotePlayout(switchFps);
            if (display) display->discard_history();
            continue;
        }
        const auto receivedAt = next->received;
        if (receivedAt >= deadline) break;
        record_gap(arrivalGaps, lastReceived, receivedAt);
        bodyTimes.push_back(next->bodyRead.count());
        const auto timing = remote::read_timed_frame_header(packet.data());
        if (!timing.valid()) throw transfer::Error{L"원격 영상 시각이 올바르지 않습니다."};
        lastHost = timing.measurements;
        const auto video = std::as_bytes(std::span(packet)).subspan(sizeof(timing));
        if (!firstHost) firstHost = lastHost;
        encodeTimes.push_back(lastHost[remote::encodeUs]);
        queueTimes.push_back(lastHost[remote::queueUs]);
        if (lastHost[remote::previousSendUs]) sendTimes.push_back(lastHost[remote::previousSendUs]);
        auto due = display ? display->frame_deadline(playout, remote::RemotePlayout::budgetUs,
            receivedAt, timing.capture_time(), interpolate) : Clock::time_point{};
        if (!shown) due = {};
        ++received;
        bytes += video.size();
        const auto decodeStart = Clock::now();
        // Follow the viewer's policy of decoding late references without preparing a display surface.
        const bool expired = display && decoded && !remote::RemotePlayout::fresh(due, decodeStart);
        expiredBeforeDecode += expired;
        const bool skip = expired && incoming.has_newer_video();
        lateDrops += skip;
        const auto valid = decoder.decode(video, !skip);
        if (valid && !display) decoder.wait_for_output();
        const auto decodedAt = Clock::now();
        decodeTimes.push_back(us(decodedAt - decodeStart));
        Clock::time_point presentedAt{}, intermediateAt{};
        const char* interpolationResult = "no_pair";
        if (valid) {
            if (!decoded) firstDecoded = decodedAt;
            ++decoded;
            firstFrameDecoded.store(true);
            record_gap(decodeGaps, lastDecoded, decodedAt);
            if (display) {
                const auto presentation = display->show_frame(*renderer, incoming, due, timing.capture_time(), interpolate, enhance);
                interpolationCandidates += presentation.interpolationCandidate;
                preparationTimeouts += presentation.preparationTimedOut;
                presentationTimeouts += presentation.presentationTimedOut;
                enhanced += presentation.enhanced;
                if (presentation.interpolationUnavailable)
                    throw transfer::Error{L"MediaPlay 0.9.18 이상 및 NVIDIA GPU 공유 텍스처 지원을 확인하세요."};
                if (presentation.intermediate) {
                    ++generated;
                    intermediateAt = presentation.intermediateAt;
                    record_gap(displayGaps, lastShown, intermediateAt);
                }
                if (presentation.interpolationCandidate) {
                    if (presentation.preparationTimedOut) interpolationResult = "preparation_timeout";
                    else if (presentation.presentationTimedOut) interpolationResult = "presentation_timeout";
                    else if (presentation.intermediate) interpolationResult = "nvidia";
                    else interpolationResult = "skipped";
                }
                const auto finished = Clock::now();
                displayTimes.push_back(us(finished - decodedAt));
                if (presentation.original) {
                    ++shown;
                    presentedAt = presentation.originalAt;
                    record_gap(displayGaps, lastShown, presentedAt);
                    if (details && due != Clock::time_point{})
                        displayLateness.push_back((std::max)(0LL, us(presentedAt - due)));
                } else if (!remote::RemotePlayout::fresh(due, finished)) ++lateDrops;
                else ++swapDrops;
            }
        }
        if (!tracePath.empty())
            trace.push_back({lastHost,
                us(next->readStarted - sampling), us(receivedAt - sampling), next->bodyRead.count(), us(decodeStart - sampling),
                valid ? us(decodedAt - sampling) : -1, presentedAt == Clock::time_point{} ? -1 : us(presentedAt - sampling),
                video.size(), due == Clock::time_point{} ? -1 : us(due - sampling),
                intermediateAt == Clock::time_point{} ? -1 : us(intermediateAt - sampling), interpolationResult});
    }
    if (stop.stop_requested()) return 130;
    if (!decoded) throw transfer::Error{L"10초 동안 디코딩할 수 있는 영상 프레임을 받지 못했습니다."};
    if (switchFps && (!fpsAcknowledged || decoded == decodedAtSwitch))
        throw transfer::Error{L"원본 프레임률 변경 후 영상이 계속 수신되는지 확인하지 못했습니다."};
    if (fpsAcknowledged)
        output.report(L"switched_source_fps\t" + std::to_wstring(switchFps) +
                      L"\ndecoded_after_switch\t" + std::to_wstring(decoded - decodedAtSwitch) + L"\n");
    if (!tracePath.empty()) {
        std::ofstream file(tracePath);
        file << "capture_count\tskip_count\tcapture_us\tencode_us\tqueue_us\tprevious_send_us\t"
                "read_start_us\treceived_us\tbody_read_us\tdecode_start_us\tdecoded_us\tpresented_us\tvideo_bytes\t"
                "due_us\tintermediate_us\tinterpolation\n";
        for (const auto& row : trace) {
            for (const auto field : row.host) file << field << '\t';
            file << row.readStarted << '\t' << row.received << '\t' << row.body << '\t' << row.decodeStarted << '\t'
                 << row.decoded << '\t' << row.present << '\t' << row.bytes << '\t' << row.due << '\t'
                 << row.intermediate << '\t' << row.interpolation << '\n';
        }
        file.close();
        if (!file) throw transfer::Error{L"프레임 측정 파일을 저장할 수 없습니다."};
    }
    const auto ms = [](auto duration) { return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count(); };
    const auto tail = [&](Clock::time_point last) { return (std::max)(0LL, us(deadline - last)); };
    output.report(
          std::wstring(L"codec\tH.264") +
          L"\nwidth\t" + std::to_wstring(mode.width) + L"\nheight\t" + std::to_wstring(mode.height) +
          L"\nsource_fps\t" + std::to_wstring(mode.framesPerSecond) +
          L"\ntarget_bps\t" + std::to_wstring(remote::video_bitrate(selected, mode.width, mode.height)) +
          L"\nauth_ms\t" + std::to_wstring(ms(authenticated - started)) +
          L"\nfirst_decoded_ms\t" + std::to_wstring(ms(firstDecoded - started)) +
          L"\nsample_ms\t" + std::to_wstring(ms(deadline - sampling)) +
          L"\nreceived_frames\t" + std::to_wstring(received) +
          L"\ndecoded_frames\t" + std::to_wstring(decoded) +
          L"\nvideo_payload_bytes\t" + std::to_wstring(bytes) + L"\n" +
          probe_percentile(L"receive_body_p95_us", bodyTimes) +
          probe_percentile(L"receive_gap_p95_us", arrivalGaps) +
          probe_percentile(L"decode_p95_us", decodeTimes) +
          probe_frame_cadence(L"decode", decodeGaps, tail(lastDecoded)));
    if (display)
        output.report(L"presented_frames\t" + std::to_wstring(shown) + L"\n" +
              L"present_late_drops\t" + std::to_wstring(lateDrops) + L"\n" +
              probe_percentile(L"present_p95_us", displayTimes) +
              probe_frame_cadence(L"present", displayGaps, shown ? tail(lastShown) : us(deadline - sampling)));
    if (interpolate)
        output.report(L"interpolation_engine\tmediaplay_d3d11_v1\ninterpolated_frames\t" + std::to_wstring(generated) +
              L"\nnvidia_interpolated_frames\t" + std::to_wstring(generated) +
              L"\ninterpolation_timeouts\t" + std::to_wstring(preparationTimeouts + presentationTimeouts) +
              L"\nnvidia_repeated_frames\t" + std::to_wstring(0) +
              L"\ninterpolation_candidate_pairs\t" + std::to_wstring(interpolationCandidates) +
              L"\ninterpolation_other_skips\t" +
                  std::to_wstring(interpolationCandidates - generated - preparationTimeouts - presentationTimeouts) +
              L"\ntotal_display_frames\t" + std::to_wstring(shown + generated) +
              L"\ninterpolation_preparation_timeouts\t" + std::to_wstring(preparationTimeouts) +
              L"\ninterpolation_presentation_timeouts\t" + std::to_wstring(presentationTimeouts) + L"\n");
    if (enhance)
        output.report(L"enhancement_engine\tmediaplay_clean_detail\nnvidia_enhanced_originals\t" + std::to_wstring(enhanced) + L"\n");
    if (display && details)
        output.report(L"present_expired_before_decode\t" + std::to_wstring(expiredBeforeDecode) + L"\n" +
              L"present_swap_drops\t" + std::to_wstring(swapDrops) + L"\n" +
              probe_percentile(L"present_after_due_p95_us", displayLateness));
    if (details) output.report(std::wstring(L"path\t") + transfer::connection_path_label(channel->connection_path()) + L"\n");
    if (details) {
        output.report(std::wstring(L"decode_output\t") +
              (decoder.uses_opaque_output() ? L"opaque\n" : L"linear\n") +
              L"decode_timing\t" + (display && decoder.uses_opaque_output() ? L"submission\n" : L"completion\n"));
        const auto rtt = channel->round_trip_millis();
        if (rtt >= 0) output.report(L"tcp_rtt_ms\t" + std::to_wstring(rtt) + L"\n");
    }
    if (firstHost) {
        const auto difference = [&](remote::FrameMeasurement field) { return lastHost[field] - (*firstHost)[field]; };
        const auto encodeTiming = std::ranges::any_of(encodeTimes, [](auto duration) { return duration != 0; })
            ? probe_percentile(L"host_scale_encode_p95_us", encodeTimes) : std::wstring{};
        output.report(L"host_sample_us\t" + std::to_wstring(difference(remote::captureElapsedUs)) +
              L"\nhost_captured_steps\t" + std::to_wstring(difference(remote::capturedCount)) +
              L"\nhost_skipped_steps\t" + std::to_wstring(difference(remote::skippedCount)) + L"\n" +
              encodeTiming + probe_percentile(L"host_queue_p95_us", queueTimes) +
              probe_percentile(L"host_send_p95_us", sendTimes));
    } else if (details) output.report(L"host_metrics\tunavailable\n");
    return 0;
}

int remote_host(std::string id, std::stop_token stop) {
    namespace remote = transfer::remote;
    if (!remote::valid_device_id(id)) throw transfer::Error{L"유효한 원격 접속 키가 필요합니다."};
    const bool elevated = remote::process_is_elevated();
    if (elevated && !remote::managed_host_peer_approved(id))
        throw transfer::Error{L"이 기기의 관리자 창 제어를 승인하거나 일반 권한 터미널에서 실행하세요."};

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const transfer::Network network;
    remote::HostCallbacks callbacks;
    callbacks.allowed = [&](std::string_view viewer) {
        return viewer == id && (!elevated || remote::managed_host_peer_approved(viewer));
    };
    callbacks.session = [&](auto& channel, auto mode, std::string_view viewer) {
        const auto serve = [&] {
            print(STD_OUTPUT_HANDLE, L"connected\t" + transfer::wide(viewer) + L"\t" +
                  std::to_wstring(mode.width) + L"\t" + std::to_wstring(mode.height) + L"\n");
            remote::host_session(channel, mode);
            print(STD_OUTPUT_HANDLE, L"disconnected\n");
        };
        if (elevated) remote::run_approved_peer_session(channel, viewer, serve);
        else serve();
    };
    callbacks.failed = [](std::wstring_view error) { print(STD_ERROR_HANDLE, std::wstring(error) + L"\n"); };
    remote::listen(transfer::data_folder(), stop, callbacks);
    return stop.stop_requested() ? 130 : 0;
}

int game_host(std::string viewer, std::stop_token stop, bool useGamepad, HANDLE ready = nullptr, bool local = false) {
    namespace remote = transfer::remote;
    if (!remote::valid_device_id(viewer)) throw transfer::Error{L"유효한 뷰어 접속 키가 필요합니다."};
    const auto session = local ? remote::GameSession::console() : remote::GameSession{};
    std::unique_ptr<remote::GamepadBroker> gamepad;
    if (useGamepad) gamepad = std::make_unique<remote::GamepadBroker>(session, ready != nullptr);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto folder = transfer::data_folder();
    const transfer::Network network;
    remote::HostCallbacks callbacks;
    callbacks.gamesOnly = true;
    callbacks.ready = [&] {
        if (ready) {
            if (!SetEvent(ready)) throw transfer::Error{L"게임 호스트 시작을 알릴 수 없습니다."};
        } else {
            print(STD_OUTPUT_HANDLE, L"listening\t" + std::to_wstring(remote::gamePort) + L"\t" +
                transfer::wide(remote::device_id(folder)) + L"\n");
        }
    };
    callbacks.allowed = [&](std::string_view id) { return id == viewer && session.active(); };
    callbacks.session = [&](auto& channel, auto mode, std::string_view) {
        remote::host_game_session(channel, mode, session, gamepad.get());
    };
    callbacks.failed = [](std::wstring_view error) { print(STD_ERROR_HANDLE, std::wstring(error) + L"\n"); };
    remote::listen(folder, stop, callbacks);
    return 0;
}
#endif

} // namespace

int wmain(int argc, wchar_t* argv[]) {
    if (argc == 1 || (argc == 2 && std::wstring_view(argv[1]) == L"--help")) {
        help(STD_OUTPUT_HANDLE);
        return 0;
    }
    const std::wstring_view command = argv[1];
    if (command == L"update") {
        if (argc != 3) { help(STD_ERROR_HANDLE); return 2; }
        const std::wstring_view mode = argv[2];
        if (mode != L"check" && mode != L"verify" && mode != L"run") { help(STD_ERROR_HANDLE); return 2; }
        wchar_t path[MAX_PATH]{};
        const auto size = GetModuleFileNameW(nullptr, path, MAX_PATH);
        if (!size || size >= MAX_PATH) return 1;
        const auto exe = std::filesystem::path(path).parent_path() / L"FW3Update.exe";
        const auto arg = std::wstring(L"--") + argv[2];
        const auto result = _wspawnl(_P_WAIT, exe.c_str(), L"FW3Update.exe", arg.c_str(), static_cast<const wchar_t*>(nullptr));
        if (result == -1) { std::fputs("Cannot start FW3Update.exe\n", stderr); return 1; }
        return static_cast<int>(result);
    }
    const auto stop = cancel.get_token();
    SetConsoleCtrlHandler(interrupt, TRUE);
    try {
        if (command == L"images") {
            const std::wstring_view action = argc > 2 ? argv[2] : L"";
            if (argc == 4 && (action == L"allow" || action == L"revoke")) {
                transfer::allow_image_job(transfer::data_folder(), transfer::utf8(argv[3]), action == L"allow");
                print(STD_OUTPUT_HANDLE, std::wstring(action) + L"\t" + argv[3] + L"\n");
                return 0;
            }
            if (argc != 7) { help(STD_ERROR_HANDLE); return 2; }
            const transfer::Network network;
            const auto count = transfer::run_image_job(action, transfer::utf8(argv[3]), transfer::data_folder(),
                                                       argv[4], argv[5], argv[6], stop);
            print(STD_OUTPUT_HANDLE, L"images\t" + std::to_wstring(count) + L"\t" + argv[5] + L"\n");
            return 0;
        }
        if (command == L"deploy") {
            const std::wstring_view mode = argc>=3 ? argv[2] : L"";
            using fw3::deploy::Action;
            Action action{};
            if(argc==3 && mode==L"list") action=Action::inspect;
            else if(argc==3 && mode==L"status") action=Action::dashboard;
            else if(argc==3 && mode==L"diff") action=Action::compare;
            else if(argc==3 && mode==L"publish") action=Action::publish;
            else if(argc==4 && mode==L"pilot") action=Action::pilot;
            else if(argc==4 && mode==L"revoke") action=Action::revoke;
            else if(argc==4 && mode==L"cancel") action=Action::cancel;
            else if(argc==4 && mode==L"import") action=Action::importFolder;
            else {help(STD_ERROR_HANDLE);return 2;}
            const auto report=fw3::deploy::run(transfer::data_folder(),action,argc==4?argv[3]:L"");
            for (const auto& row:report.rows)
                print(STD_OUTPUT_HANDLE,row.app+L"\t"+row.local+L"\t"+row.server+L"\t"+row.status+L"\n");
            print(report.ok?STD_OUTPUT_HANDLE:STD_ERROR_HANDLE,report.message+L"\n");
            return report.ok?0:1;
        }
        if (command == L"sync" && argc == 5) {
            const auto data = transfer::data_folder();
            const auto settings = transfer::folder_sync::configure(data, argv[4], transfer::utf8(argv[3]));
            transfer::folder_sync::save(data, settings);
            std::stop_source failed;
            const std::stop_callback interrupted(stop, [&] { failed.request_stop(); });
            transfer::folder_sync::Engine sync(data, settings, [&](std::wstring message, auto status) {
                using Status = transfer::folder_sync::Status;
                print(status == Status::progress ? STD_OUTPUT_HANDLE : STD_ERROR_HANDLE, message + L"\n");
                if (status == Status::stopped) failed.request_stop();
            });
            sync.set_address(argv[2]);
            std::mutex mutex;
            std::unique_lock lock(mutex);
            std::condition_variable_any stopped;
            stopped.wait(lock, failed.get_token(), [] { return false; });
            return stop.stop_requested() ? 130 : 1;
        }
        if (command == L"wifi-direct" && argc == 3 && std::wstring_view(argv[2]) == L"host") {
            struct HostNotice {
                bool active{};
                ~HostNotice() { if (active) announce_wifi_direct_to_app({}, {}); }
            } notice;
            transfer::run_wifi_direct_host(stop, {
                [&](std::wstring_view name, std::wstring_view key, std::wstring_view ssid) {
                    notice.active = true;
                    announce_wifi_direct_to_app(name, ssid);
                    print(STD_OUTPUT_HANDLE, L"started\t" + std::wstring(name) + L"\t" + std::wstring(key) + L"\n");
                },
                [](std::wstring_view address) {
                    print(STD_OUTPUT_HANDLE, L"connected\t" + std::wstring(address) + L"\n");
                },
                [](std::wstring_view message) {
                    print(STD_ERROR_HANDLE, std::wstring(message) + L"\n");
                }
            });
            return 130;
        }
        if (command == L"android-pair" || command == L"android-connect") {
            const bool pair = command == L"android-pair";
            if (argc != 3 && (!pair || argc != 4)) { help(STD_ERROR_HANDLE); return 2; }
            transfer::AndroidPairingCode pairingCode;
            auto& code = pairingCode.value;
            if (pair) {
                if (stop.stop_requested()) return 130;
                const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
                DWORD mode{};
                const bool console = GetConsoleMode(input, &mode) != FALSE;
                if (console) {
                    print(STD_ERROR_HANDLE, L"Pairing code: ");
                    if (!SetConsoleMode(input, mode & ~ENABLE_ECHO_INPUT)) return 2;
                }
                const auto read = std::fgetws(code, static_cast<int>(std::size(code)), stdin);
                if (console) {
                    SetConsoleMode(input, mode);
                    print(STD_ERROR_HANDLE, L"\n");
                }
                if (stop.stop_requested()) return 130;
                if (!read || std::wstring_view(code, 6).find_first_not_of(L"0123456789") != std::wstring_view::npos ||
                    (code[6] && code[6] != L'\n' && code[6] != L'\r')) {
                    print(STD_ERROR_HANDLE, L"Enter the six-digit pairing code on stdin.\n");
                    return 2;
                }
                code[6] = L'\0';
            }
            const auto outcome = transfer::pair_android_wifi(pair ? argv[2] : L"", code,
                pair ? (argc == 4 ? argv[3] : L"") : argv[2], stop);
            if (stop.stop_requested()) return 130;
            if (outcome.serial.empty()) {
                print(STD_ERROR_HANDLE, outcome.error + L"\n");
                return 1;
            }
            print(STD_OUTPUT_HANDLE, outcome.serial + L"\n");
            return 0;
        }
        if (command == L"android-usb" || command == L"android-wifi") {
            auto display = command == L"android-wifi" ? transfer::AndroidDisplay::wifiVirtual : transfer::AndroidDisplay::usbMirror;
            int option = 2;
            unsigned dpi = 240;
            if (display == transfer::AndroidDisplay::usbMirror && option < argc && std::wstring_view(argv[option]) == L"--virtual") {
                display = transfer::AndroidDisplay::usbVirtual;
                ++option;
            }
            if (display != transfer::AndroidDisplay::usbMirror && option + 2 == argc && std::wstring_view(argv[option]) == L"--dpi") {
                const std::wstring_view value = argv[option + 1];
                if (value.size() != 3 || value.find_first_not_of(L"0123456789") != value.npos) {
                    print(STD_ERROR_HANDLE, L"--dpi requires an integer from 120 to 640.\n");
                    return 2;
                }
                dpi = static_cast<unsigned>(std::wcstoul(argv[option + 1], nullptr, 10));
                if (dpi < 120 || dpi > 640) {
                    print(STD_ERROR_HANDLE, L"--dpi requires an integer from 120 to 640.\n");
                    return 2;
                }
                option += 2;
            }
            if (option != argc) { help(STD_ERROR_HANDLE); return 2; }
            (void)fw3::ui::enable_per_monitor_dpi();
            const transfer::StopEvent stopped(stop);
            if (!stopped) throw transfer::Error{L"USB 화면 창의 종료 이벤트를 만들 수 없습니다."};
            if (stop.stop_requested()) return 130;
            const Handle process(transfer::launch_android_display(true, display, nullptr, dpi));
            const HANDLE events[]{stopped.get(), process.value};
            std::unique_ptr<transfer::AndroidToolbar> toolbar;
            bool toolbarUnavailable = false;
            for (;;) {
                const DWORD event = MsgWaitForMultipleObjects(2, events, FALSE,
                    toolbar || toolbarUnavailable ? INFINITE : 150, QS_ALLINPUT);
                if (event == WAIT_OBJECT_0 || event == WAIT_FAILED) {
                    toolbar.reset();
                    transfer::stop_android_displays(std::span(&process.value, 1));
                    if (event == WAIT_OBJECT_0) return 130;
                    throw transfer::Error{L"USB 화면 창의 종료 상태를 확인할 수 없습니다."};
                }
                if (event == WAIT_OBJECT_0 + 1) break;
                if (!toolbar && !toolbarUnavailable) {
                    if (const auto viewer = transfer::android_viewer_window(process.value)) {
                        try { toolbar = std::make_unique<transfer::AndroidToolbar>(viewer, fw3::ui::system_theme()); }
                        catch (const transfer::Error& failure) {
                            print(STD_ERROR_HANDLE, failure.message + L"\n");
                            toolbarUnavailable = true;
                        }
                    }
                }
                MSG message{};
                while (!stop.stop_requested() && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
            }
            DWORD status{};
            if (!GetExitCodeProcess(process.value, &status))
                throw transfer::Error{L"USB 화면 창의 종료 상태를 확인할 수 없습니다."};
            return static_cast<int>(status);
        }
        if (command == L"relay-clear" && argc == 2) {
            transfer::tunnel::clear_settings(transfer::data_folder());
            return 0;
        }
        if (command == L"cloudflare-install" && argc == 2) {
            transfer::web_relay::install_cloudflare_connector(transfer::data_folder(), stop);
            print(STD_OUTPUT_HANDLE, L"Cloudflare 도구 설치 완료\n");
            return 0;
        }
        if (command == L"cloudflare-configure" && argc == 3) {
            std::ifstream input(transfer::fs::path(argv[2]), std::ios::binary);
            struct SecretConfig {
                std::array<char, 4608> content{};
                std::wstring decoded;
                ~SecretConfig() {
                    SecureZeroMemory(content.data(), content.size());
                    SecureZeroMemory(decoded.data(), decoded.size() * sizeof(wchar_t));
                }
            } config;
            input.read(config.content.data(), config.content.size());
            if (!input.eof() || input.bad()) throw transfer::Error{L"Cloudflare 연결 파일을 읽을 수 없습니다."};
            config.decoded = transfer::wide(std::string_view(config.content.data(), static_cast<size_t>(input.gcount())));
            transfer::web_relay::save_cloudflare_configuration(transfer::data_folder(), config.decoded);
            return 0;
        }
        if (command == L"relay-serve" && argc == 5) {
            const auto address = transfer::utf8(argv[2]);
            const auto port = transfer::utf8(argv[3]);
            if (port.empty() || port.size() > 5 || port.find_first_not_of("0123456789") != port.npos ||
                std::stoul(port) == 0 || std::stoul(port) > 65535)
                throw transfer::Error{L"중계 서버 포트가 올바르지 않습니다."};
            fw3::relay::serve(address.c_str(), port.c_str(), transfer::fs::path(argv[4]), stop, [&] {
                print(STD_OUTPUT_HANDLE, std::wstring(L"listening\t") + argv[2] + L'\t' + argv[3] + L'\n');
            });
            return 0;
        }
        if (command == L"relay-configure" && argc == 5) {
            const std::wstring_view portText = argv[3];
            if (portText.empty() || portText.size() > 5 ||
                portText.find_first_not_of(L"0123456789") != portText.npos)
                throw transfer::Error{L"중계 서버 포트가 올바르지 않습니다."};
            transfer::tunnel::Settings settings{argv[2], static_cast<unsigned>(std::wcstoul(argv[3], nullptr, 10))};
            std::ifstream input(transfer::fs::path(argv[4]), std::ios::binary);
            std::string encoded;
            input.width(65);
            std::string trailing;
            const bool valid = (input >> encoded) && fw3::relay::decode_key(encoded, settings.key) && !(input >> trailing);
            SecureZeroMemory(encoded.data(), encoded.size());
            SecureZeroMemory(trailing.data(), trailing.size());
            if (!valid) throw transfer::Error{L"중계 서버 인증 키 파일이 올바르지 않습니다."};
            transfer::tunnel::save_settings(transfer::data_folder(), settings);
            return 0;
        }
        if (command == L"remote-id" && argc == 2) {
            print(STD_OUTPUT_HANDLE, transfer::wide(transfer::remote::device_id(transfer::data_folder())) + L"\n");
            return 0;
        }
#ifdef FW3_REMOTE_CONTROL
        if (command == L"game-register" && (argc == 5 || (argc == 6 && std::wstring_view(argv[5]) == L"--force-fullscreen"))) {
            transfer::remote::register_game(transfer::data_folder(),
                {transfer::utf8(argv[2]), argv[3], transfer::fs::path(argv[4]), {}, {}, argc == 6});
            return 0;
        }
        if (command == L"game-register-app" && argc == 6) {
            transfer::remote::register_game(transfer::data_folder(),
                {transfer::utf8(argv[2]), argv[3], {}, argv[4], argv[5]});
            return 0;
        }
        if (command == L"game-remove" && argc == 3) {
            transfer::remote::remove_game(transfer::data_folder(), transfer::utf8(argv[2]));
            return 0;
        }
        if (command == L"games" && argc == 2) {
            for (const auto& entry : transfer::remote::game_entries(transfer::data_folder()))
                print(STD_OUTPUT_HANDLE, transfer::wide(entry.id) + L"\t" + entry.title + L"\t" +
                    (entry.applicationId.empty() ? entry.executable.native() : entry.applicationId + L"\t" + entry.applicationImage) + L"\n");
            return 0;
        }
        if (command == L"game-session" && argc == 2) {
            const transfer::remote::GameSession session;
            print(STD_OUTPUT_HANDLE, L"ready\n");
            return 0;
        }
        if (command == L"game-child-setting" && argc == 3) {
            const std::wstring_view setting = argv[2];
            if (setting != L"status" && setting != L"enable" && setting != L"disable") return 2;
            BOOL enabled{};
            if (!WTSIsChildSessionsEnabled(&enabled))
                throw transfer::Error{L"Windows 자식 세션 설정을 확인할 수 없습니다."};
            if (setting != L"status" && (enabled != FALSE) != (setting == L"enable")) {
                if (!WTSEnableChildSessions(setting == L"enable")) {
                    const auto failure = GetLastError();
                    throw transfer::Error{L"관리자 터미널에서 Windows 자식 세션 설정을 변경하세요. Windows 오류 " +
                        std::to_wstring(failure)};
                }
                enabled = setting == L"enable";
            }
            print(STD_OUTPUT_HANDLE, enabled ? L"enabled\n" : L"disabled\n");
            return 0;
        }
        if (command == L"gamepad-approval" && argc == 4) {
            const std::wstring_view operation = argv[2];
            if (operation != L"allow" && operation != L"revoke") return 2;
            transfer::remote::approve_gamepad_account(argv[3], operation == L"allow");
            return 0;
        }
        if (command == L"game-child" && (argc == 2 || argc == 3 || (argc == 4 && std::wstring_view(argv[3]) == L"--gamepad"))) {
            namespace remote = transfer::remote;
            const auto viewer = argc >= 3 ? transfer::utf8(argv[2]) : std::string{};
            if (argc >= 3 && !remote::valid_device_id(viewer))
                throw transfer::Error{L"유효한 뷰어 접속 키가 필요합니다."};
            remote::hold_child_session(stop, [&](DWORD session) {
                print(STD_OUTPUT_HANDLE, L"ready\t" + std::to_wstring(session) + L"\n");
                if (!viewer.empty()) {
                    const auto host = remote::device_id(transfer::data_folder());
                    print(STD_OUTPUT_HANDLE, L"listening\t" + std::to_wstring(remote::gamePort) + L"\t" + transfer::wide(host) + L"\n");
                }
            }, viewer, argc == 4);
            return 0;
        }
        if (command == L"--game-child-host" && (argc == 6 || (argc == 7 && std::wstring_view(argv[6]) == L"--gamepad"))) {
            auto number = [](std::wstring_view value) -> DWORD {
                if (value.empty() || value.size() > 10 || value.find_first_not_of(L"0123456789") != value.npos) return 0;
                const auto parsed = std::wcstoull(value.data(), nullptr, 10);
                return parsed <= MAXDWORD ? static_cast<DWORD>(parsed) : 0;
            };
            const DWORD child = number(argv[2]), parent = number(argv[3]);
            DWORD actual{}, parentSession{};
            const std::wstring_view signal = argv[4];
            const auto prefix = transfer::remote::child_host_ready_prefix;
            GUID identifier{};
            if (!child || !parent || !ProcessIdToSessionId(GetCurrentProcessId(), &actual) || actual != child ||
                !ProcessIdToSessionId(parent, &parentSession) || !parentSession || parentSession == actual ||
                !signal.starts_with(prefix) || signal.size() != prefix.size() + 38 ||
                FAILED(CLSIDFromString(argv[4] + prefix.size(), &identifier))) return 2;
            const Handle parentProcess(OpenProcess(SYNCHRONIZE, FALSE, parent));
            const Handle accepted(OpenEventW(EVENT_MODIFY_STATE, FALSE, argv[4]));
            if (!parentProcess.value || !accepted.value || WaitForSingleObject(parentProcess.value, 0) != WAIT_TIMEOUT) return 2;
            std::stop_source hosting;
            std::stop_callback interruptHost(stop, [&] { hosting.request_stop(); });
            std::jthread watchParent([&](std::stop_token done) {
                while (!done.stop_requested()) {
                    if (WaitForSingleObject(parentProcess.value, 200) == WAIT_TIMEOUT) continue;
                    hosting.request_stop();
                    return;
                }
            });
            return game_host(transfer::utf8(argv[5]), hosting.get_token(), argc == 7, accepted.value);
        }
        if (command == L"--gamepad-worker" && argc == 4) {
            const std::wstring_view parent = argv[2];
            if (parent.empty() || parent.size() > 10 || parent.find_first_not_of(L"0123456789") != parent.npos)
                return 2;
            return transfer::remote::run_gamepad_worker(std::wcstoul(argv[2], nullptr, 10), argv[3]);
        }
        if (command == L"game-host" && (argc == 3 || (argc == 4 && std::wstring_view(argv[3]) == L"--gamepad"))) {
            return game_host(transfer::utf8(argv[2]), stop, argc == 4);
        }
        if (command == L"game-host-local" && argc == 3) {
            return game_host(transfer::utf8(argv[2]), stop, false, nullptr, true);
        }
        if (command == L"game-list" && argc == 4) {
            namespace remote = transfer::remote;
            const transfer::Network network;
            constexpr auto mode = remote::windowsAppMode;
            auto channel = remote::connect(argv[2], transfer::utf8(argv[3]), transfer::data_folder(), mode, stop);
            for (const auto& game : remote::read_game_catalog(*channel))
                print(STD_OUTPUT_HANDLE, transfer::wide(game.id) + L"\t" + game.title + L"\n");
            return 0;
        }
        if (command == L"remote-host" && argc == 3) {
            return remote_host(transfer::utf8(argv[2]), stop);
        }
        if (command == L"remote-media" && argc == 5) {
            namespace remote = transfer::remote;
            constexpr std::wstring_view keys[]{L"previous", L"play-pause", L"next", L"stop", L"volume-down", L"mute", L"volume-up"};
            const auto selected = std::ranges::find(keys, std::wstring_view(argv[4]));
            if (selected == std::end(keys)) { help(STD_ERROR_HANDLE); return 2; }
            const transfer::Network network;
            const remote::Mode mode{0, 0, remote::View::control};
            auto channel = remote::connect(argv[2], transfer::utf8(argv[3]), transfer::data_folder(), mode, stop);
            (void)channel->receive_ready(mode);
            const char key = static_cast<char>(selected - std::begin(keys));
            channel->send(remote::Message::mediaKey, {&key, 1});
            channel->send(remote::Message::keepAlive);
            std::vector<char> reply;
            const auto message = channel->receive(reply);
            if (message == remote::Message::status) throw transfer::Error{transfer::wide({reply.data(), reply.size()})};
            if (message != remote::Message::keepAlive || !reply.empty())
                throw transfer::Error{L"상대 PC에서 미디어 키 처리 응답을 받지 못했습니다."};
            return 0;
        }
        if (command == L"remote-routing" && (argc == 2 || argc == 3)) {
            const auto data = transfer::data_folder();
            if (argc == 3) {
                const std::wstring_view state = argv[2];
                if (state != L"on" && state != L"off") { help(STD_ERROR_HANDLE); return 2; }
                transfer::remote::save_wired_routing(data, state == L"on");
            }
            print(STD_OUTPUT_HANDLE, transfer::remote::wired_routing_enabled(data) ? L"on\n" : L"off\n");
            return 0;
        }
        if (command == L"remote-probe" && argc >= 4) {
            namespace remote = transfer::remote;
            remote::Mode mode{1920, 1080, remote::View::current};
            unsigned megabits{}, switchFps{};
            bool show{}, interpolate{}, enhance{}, details{}, direct{}, resolutionSpecified{}, fpsSpecified{};
            constexpr std::array resolutionOptions{std::wstring_view(L"--1080p"), std::wstring_view(L"--1440p"),
                                                   std::wstring_view(L"--4k")};
            transfer::fs::path trace;
            for (int i = 4; i < argc; ++i) {
                const std::wstring_view option = argv[i];
                const auto resolution = std::ranges::find(resolutionOptions, option);
                if (resolution != resolutionOptions.end() && !resolutionSpecified) {
                    const auto size = remote::streamResolutions[resolution - resolutionOptions.begin()];
                    mode.width = size.width;
                    mode.height = size.height;
                    resolutionSpecified = true;
                }
                else if (option == L"--extend" && mode.view == remote::View::current) mode.view = remote::View::extended;
                else if (option == L"--guest-display" && mode.view == remote::View::current) mode.view = remote::View::guestDisplay;
                else if (option == L"--show" && !show) show = true;
                else if (option == L"--interpolate" && !interpolate) interpolate = true;
                else if (option == L"--enhance" && !enhance) enhance = true;
                else if (option == L"--details" && !details) details = true;
                else if (option == L"--direct" && !direct) direct = true;
                else if (option == L"--login" && !mode.remoteLogin) mode.remoteLogin = true;
                else if (option == L"--trace" && trace.empty() && i + 1 < argc) trace = argv[++i];
                else if (option == L"--fps" && !fpsSpecified && i + 1 < argc) {
                    const std::wstring_view fps = argv[++i];
                    if (fps != L"30" && fps != L"60") throw transfer::Error{L"--fps에는 30 또는 60을 입력하세요."};
                    mode.framesPerSecond = fps == L"30" ? 30u : 60u;
                    fpsSpecified = true;
                }
                else if (option == L"--switch-fps" && !switchFps && i + 1 < argc) {
                    const std::wstring_view fps = argv[++i];
                    if (fps != L"30" && fps != L"60") throw transfer::Error{L"--switch-fps에는 30 또는 60을 입력하세요."};
                    switchFps = fps == L"30" ? 30u : 60u;
                }
                else if (option == L"--mbps" && !megabits && i + 1 < argc) {
                    const std::wstring_view rate = argv[++i];
                    const auto invalid = transfer::Error{L"--mbps에는 1~80 범위의 정수를 입력하세요."};
                    if (rate.empty() || rate.size() > 2 || rate.find_first_not_of(L"0123456789") != rate.npos)
                        throw invalid;
                    megabits = static_cast<unsigned>(std::wcstoul(argv[i], nullptr, 10));
                    if (!megabits || megabits > 80) throw invalid;
                }
                else { help(STD_ERROR_HANDLE); return 2; }
            }
            if (mode.view == remote::View::guestDisplay && !resolutionSpecified) {
                const auto size = remote::active_display_size(MonitorFromPoint(POINT{}, MONITOR_DEFAULTTOPRIMARY));
                if (size.width > 3840 || size.height > 2160)
                    throw transfer::Error{L"원격 제어는 최대 3840 × 2160 화면을 지원합니다."};
                mode.width = static_cast<std::uint16_t>(size.width);
                mode.height = static_cast<std::uint16_t>(size.height);
            }
            if (!mode.valid() || (mode.remoteLogin && direct))
                throw transfer::Error{L"지원하지 않는 원격 화면 설정입니다."};
            if (switchFps && (!mode.remoteLogin || mode.framesPerSecond == switchFps))
                throw transfer::Error{L"--switch-fps는 --login과 함께 시작 프레임률과 다른 값을 입력하세요."};
            if (direct && remote::wired_routing_enabled(transfer::data_folder()))
                throw transfer::Error{L"유선망 라우팅이 켜져 있습니다. --direct 없이 유선 IPv4 주소로 연결하세요."};
            const auto key = transfer::utf8(argv[3]);
            if (!direct) return remote_probe(argv[2], key, mode, megabits, show || interpolate || enhance,
                                             interpolate, enhance,
                                             details || !trace.empty(), trace, stop, {}, switchFps);
            const transfer::Network network;
            using Clock = std::chrono::steady_clock;
            const auto timing = [enabled = details || !trace.empty()](std::wstring_view phase, std::chrono::milliseconds elapsed) {
                if (enabled) print(STD_OUTPUT_HANDLE, std::wstring(phase) + L"\t" + std::to_wstring(elapsed.count()) + L"\n");
            };
            const auto discoveryStarted = Clock::now();
            const auto offer = transfer::query_wifi_direct_offer(argv[2], key, stop);
            timing(L"direct_offer_ms", std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - discoveryStarted));
            if (!offer || offer->deviceName.empty())
                throw transfer::Error{L"상대 PC가 Wi-Fi Direct 그룹을 광고하지 않습니다."};
            std::stop_source association;
            std::stop_callback cancelAssociation(stop, [&] { association.request_stop(); });
            int code = 1;
            bool connected = false;
            transfer::run_wifi_direct_client(association.get_token(), offer->deviceName, [&](const auto& endpoint) {
                if (!endpoint || !endpoint->usable()) return;
                connected = true;
                code = remote_probe(endpoint->remote, key, mode, megabits, show || interpolate || enhance,
                                    interpolate, enhance, true, trace, stop, endpoint);
                association.request_stop();
            }, timing);
            if (!connected && !stop.stop_requested()) throw transfer::Error{L"상대 PC와 Wi-Fi Direct 그룹을 열지 못했습니다."};
            return stop.stop_requested() ? 130 : code;
        }
        if ((command == L"remote-connect" && argc >= 4 && argc <= 6) ||
            (command == L"game-connect" && (argc == 4 || argc == 5))) {
            const bool game = command == L"game-connect";
            const std::wstring_view address = argv[2];
            if ((address != L"relay" && (address.empty() || address.size() > 15 ||
                address.find_first_not_of(L"0123456789.") != address.npos)) ||
                !transfer::remote::valid_device_id(transfer::utf8(argv[3])))
                throw transfer::Error{L"IPv4 주소 또는 relay와 원격 접속 키가 필요합니다."};
            if (game && (address == L"relay" ||
                         (argc == 5 && !transfer::remote::valid_game_id(transfer::utf8(argv[4])))))
                throw transfer::Error{L"게임 호스트의 로컬 IPv4 주소와 등록된 게임 ID를 입력하세요."};
            std::wstring module(32768, L'\0');
            const auto length = GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
            if (!length || length >= module.size()) throw transfer::Error{L"FW3 Transfer 설치 경로를 찾을 수 없습니다."};
            module.resize(length);
            const auto executable = transfer::fs::path(module).parent_path() / L"FW3Transfer.exe";
            auto arguments = L"--remote-view " + std::wstring(address) + L" " + argv[3];
            if (game) {
                if (argc == 5) arguments += L" --game " + std::wstring(argv[4]);
                else arguments += L" --choose-game";
            }
            std::wstring_view displayOption;
            for (int i = 4; !game && i < argc; ++i) {
                const std::wstring_view option = argv[i];
                if ((option == L"--extend" || option == L"--guest-display") && displayOption.empty()) displayOption = option;
                else { help(STD_ERROR_HANDLE); return 2; }
            }
            if (!displayOption.empty()) { arguments += L' '; arguments += displayOption; }
            SHELLEXECUTEINFOW launch{sizeof(launch)};
            launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
            launch.lpFile = executable.c_str();
            launch.lpParameters = arguments.c_str();
            launch.nShow = SW_SHOW;
            if (!ShellExecuteExW(&launch) || !launch.hProcess)
                throw transfer::Error{L"FW3 Transfer 원격 화면을 열 수 없습니다."};
            Handle process{launch.hProcess};
            const auto waited = WaitForSingleObject(process.value, INFINITE);
            DWORD code = 1;
            if (waited == WAIT_OBJECT_0) GetExitCodeProcess(process.value, &code);
            return code == 0 ? 0 : 1;
        }
        if (command == L"remote-recover" && argc == 2) {
            const auto folder = transfer::data_folder();
            const bool display = transfer::remote::restore_remote_display(folder);
            const bool audio = transfer::remote::restore_audio_outputs(folder);
            print(STD_OUTPUT_HANDLE, std::wstring(L"display\t") + (display ? L"ready" : L"pending") +
                                     L"\naudio\t" + (audio ? L"ready\n" : L"pending\n"));
            return display && audio ? 0 : 1;
        }
        if (command == L"remote-display" && argc == 3) {
            const std::wstring_view action = argv[2];
            if (action == L"layout") {
                for (const auto& display : transfer::remote::active_display_layout())
                    print(STD_OUTPUT_HANDLE, display.target + L"\t" + display.source +
                          (display.virtualDisplay ? L"\tvirtual" : L"\tphysical") +
                          (display.primary ? L"\tprimary\t" : L"\tsecondary\t") +
                          std::to_wstring(display.x) + L"\t" + std::to_wstring(display.y) + L"\t" +
                          std::to_wstring(display.width) + L"\t" + std::to_wstring(display.height) + L"\n");
                return 0;
            }
            if (action == L"idle") return transfer::remote::park_remote_display() ? 0 : 1;
            if (action == L"install") {
                transfer::remote::install_driver();
                transfer::remote::park_remote_display();
            }
            else if (action == L"refresh") transfer::remote::refresh_driver();
            else if (action == L"remove") transfer::remote::remove_driver();
            else if (action != L"status") {
                help(STD_ERROR_HANDLE);
                return 2;
            }
            print(STD_OUTPUT_HANDLE, transfer::remote::driver_status() + L"\n");
            return 0;
        }
#endif
        if (command == L"history" && (argc == 2 || (argc == 3 && std::wstring_view(argv[2]) == L"--json")))
            return print_history(argc == 3);
        if (command == L"remote-login-enroll" && argc == 4)
            return transfer::run_linux_ssh_enrollment(argv[2], transfer::utf8(argv[3]));
        if (command == L"remote-login" && argc >= 2 && argc <= 4) {
            transfer::open_remote_login(nullptr, argc >= 3 ? std::wstring_view(argv[2]) : std::wstring_view{},
                                        argc == 4 ? std::wstring_view(argv[3]) : std::wstring_view{});
            return 0;
        }
        if (command == L"peers" && (argc == 2 || (argc == 3 && std::wstring_view(argv[2]) == L"--versions"))) {
            const transfer::Network network;
            for (const auto& peer : transfer::discover(stop))
                print(STD_OUTPUT_HANDLE, peer.address + L"\t" + peer.name +
                    (argc == 3 ? L"\t" + peer.appVersion : L"") + L"\n");
            return stop.stop_requested() ? 130 : 0;
        }
        if (command == L"name" && (argc == 2 || argc == 3)) {
            const auto folder = transfer::data_folder();
            if (argc == 3) {
                const std::wstring_view value = argv[2];
                transfer::save_pc_name(folder, value == L"--reset" ? std::wstring_view{} : value);
            }
            const auto saved = transfer::read_pc_name(folder);
            print(STD_OUTPUT_HANDLE, (saved.empty() ? transfer::default_pc_name() : saved) + L"\n");
            return 0;
        }
        if (command == L"send" && argc >= 4) {
            bool report = false;
            transfer::SendOptions options;
            int address = 2;
            while (address < argc && std::wstring_view(argv[address]).starts_with(L"--")) {
                const std::wstring_view flag = argv[address++];
                if (flag == L"--device" && options.expectedDevice.empty() && address < argc) {
                    options.expectedDevice = transfer::utf8(argv[address++]);
                    if (!transfer::remote::valid_device_id(options.expectedDevice)) {
                        print(STD_ERROR_HANDLE, L"--device requires a FW3 device key.\n");
                        return 2;
                    }
                } else if (flag == L"--progress" && !report) {
                    report = true;
                } else if (flag == L"--retry" && !options.reconnectAttempts) {
                    options.reconnectAttempts = 3;
                } else if (flag == L"--limit-kib" && !options.bytesPerSecond && address < argc) {
                    const auto rate = transfer::parse_rate_limit(argv[address++]);
                    if (!rate) {
                        print(STD_ERROR_HANDLE, L"--limit-kib requires an integer from 64 to 1048576.\n");
                        return 2;
                    }
                    options.bytesPerSecond = static_cast<std::uint64_t>(*rate) * 1024;
                } else {
                    help(STD_ERROR_HANDLE);
                    return 2;
                }
            }
            if (argc <= address + 1) {
                help(STD_ERROR_HANDLE);
                return 2;
            }
            const transfer::Network network;
            options.identityFolder = transfer::data_folder();
            auto recordDevice = options.expectedDevice;
            options.peerIdentified = [&](std::string_view device) { recordDevice = device; };
            options.retrying = [](unsigned attempt) {
                print(STD_ERROR_HANDLE, L"Reconnecting (" + std::to_wstring(attempt) + L"/3)\n");
            };
            std::vector<transfer::fs::path> paths;
            for (int index = address + 1; index < argc; ++index) paths.emplace_back(argv[index]);
            ProgressLog log;
            std::optional<size_t> current;
            double elapsed{};
            try {
                transfer::send_batch(argv[address], paths, stop, [&](const auto& info) {
                    elapsed = info.elapsed;
                    if (report) log(info);
                }, options, [&](size_t index) { current = index; elapsed = 0; },
                [&](size_t index, const auto& result) {
                    current.reset();
                    transfer::append_record(options.identityFolder, {std::time(nullptr), false, true, argv[address],
                                            argv[address], paths[index], L"완료", result.bytes, elapsed, recordDevice});
                    print(STD_OUTPUT_HANDLE, result_line(L"sent", result));
                });
            } catch (const transfer::Error& error) {
                const auto failed = error.item.value_or(current.value_or(paths.size() == 1 ? 0 : paths.size()));
                if (failed < paths.size())
                    transfer::append_record(options.identityFolder, {std::time(nullptr), false, false, argv[address],
                                            argv[address], paths[failed], error.message, 0, elapsed, recordDevice});
                throw;
            }
            return 0;
        }
        if (command == L"receive") {
            bool once = false, received = false, report = false;
            std::vector<size_t> selection;
            transfer::fs::path folder;
            for (int index = 2; index < argc; ++index) {
                const std::wstring_view argument = argv[index];
                if (argument == L"--once" && !once) once = true;
                else if (argument == L"--progress" && !report) report = true;
                else if (argument == L"--items" && selection.empty() && index + 1 < argc) {
                    selection = selected_items(argv[++index]);
                    if (selection.empty()) {
                        print(STD_ERROR_HANDLE, L"--items requires distinct positive item numbers.\n");
                        return 2;
                    }
                }
                else if (!argument.empty() && !argument.starts_with(L"--") && folder.empty()) folder = argument;
                else {
                    help(STD_ERROR_HANDLE);
                    return 2;
                }
            }
            if (folder.empty()) folder = transfer::data_folder() / L"Received";
            const transfer::Network network;
            transfer::AdvertisedName name(transfer::read_pc_name(transfer::data_folder()));
            transfer::Receiver callbacks;
            callbacks.name = &name;
            callbacks.identityFolder = transfer::data_folder();
            callbacks.discoveryFailed = [](std::wstring_view error) {
                print(STD_ERROR_HANDLE, std::wstring(error) + L"\n");
            };
            ProgressLog log;
            std::optional<transfer::Offer> current;
            double elapsed{};
            bool published{};
            callbacks.progress = [&](const auto& info) {
                elapsed = info.elapsed;
                published = info.complete;
                if (report) log(info);
            };
            callbacks.acceptBatch = [&](const auto& batch, std::stop_token, void*) {
                std::vector<bool> choices(batch->items.size());
                for (size_t index = 0; index < choices.size(); ++index) {
                    if (!selection.empty() && !std::ranges::binary_search(selection, index)) continue;
                    choices[index] = true;
                    if (once) break;
                }
                return choices;
            };
            callbacks.started = [&](const auto& offer) {
                current = offer;
                elapsed = 0;
                published = false;
            };
            callbacks.ready = [] { print(STD_ERROR_HANDLE, L"Listening on TCP/UDP 47639\n"); };
            callbacks.completed = [&](const transfer::Result& result) {
                if (current)
                    transfer::append_record(callbacks.identityFolder, {std::time(nullptr), true, true, current->sender,
                                            current->address, result.path, L"완료", result.bytes, elapsed, current->deviceId});
                current.reset();
                print(STD_OUTPUT_HANDLE, result_line(L"received", result));
                received = true;
                if (once) cancel.request_stop();
            };
            callbacks.failed = [&](std::wstring_view message) {
                if (current && !published) {
                    transfer::append_record(callbacks.identityFolder, {std::time(nullptr), true, false, current->sender,
                                            current->address, current->name, std::wstring(message), current->size,
                                            elapsed, current->deviceId});
                    current.reset();
                }
                print(STD_ERROR_HANDLE, std::wstring(message) + L"\n");
            };
            transfer::receive(folder, stop, callbacks);
            return once && !received ? 130 : 0;
        }
        help(STD_ERROR_HANDLE);
        return 2;
    } catch (const transfer::Error& error) {
        print(STD_ERROR_HANDLE, error.message + L"\n");
    } catch (const std::exception& error) {
        print(STD_ERROR_HANDLE, transfer::wide(error.what()) + L"\n");
    }
    return stop.stop_requested() ? 130 : 1;
}
