#include <windows.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <mmdeviceapi.h>
#include <commctrl.h>
#include <wrl/implements.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string_view>
#include "desktop-pixel.hpp"

int measure_held_seek(HWND window);
int measure_eof_seek_color(HWND window);
int measure_held_release_video(HWND window, bool tagged);
int measure_tap_seek_video(HWND window, int phaseMs, bool mp4, bool baseline);
int measure_tap_frame_order(HWND window, bool exact);

namespace {
using namespace Microsoft::WRL;
constexpr int sampleRate = 44100;
constexpr int channels = 2;

class Activation final : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
    IActivateAudioInterfaceCompletionHandler, FtmBase> {
public:
    HANDLE complete = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ComPtr<IAudioClient> client;
    HRESULT result = E_FAIL;

    ~Activation() override { if (complete) CloseHandle(complete); }
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* operation) override {
        ComPtr<IUnknown> source;
        HRESULT activated{};
        result = operation->GetActivateResult(&activated, &source);
        if (SUCCEEDED(result)) result = activated;
        if (SUCCEEDED(result)) result = source.As(&client);
        if (complete) SetEvent(complete);
        return S_OK;
    }
};

struct Tone {
    int pitch = 0;
    int peak = 0;
    UINT64 qpc100ns = 0;
};

HRESULT next_tone(IAudioCaptureClient& capture, Tone& tone) {
    UINT32 frames{};
    HRESULT result = capture.GetNextPacketSize(&frames);
    if (FAILED(result) || !frames) return FAILED(result) ? result : S_FALSE;
    BYTE* data{};
    DWORD flags{};
    UINT64 clock{};
    result = capture.GetBuffer(&data, &frames, &flags, nullptr, &clock);
    if (FAILED(result)) return result;
    tone = {};
    if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && data && frames >= 128) {
        const auto* pcm = reinterpret_cast<const short*>(data);
        unsigned crossings = 0;
        for (UINT32 i = 1; i < frames; ++i) {
            const short x = pcm[i * channels];
            if (x > 0 && pcm[(i - 1) * channels] <= 0) ++crossings;
            tone.peak = (std::max)(tone.peak, std::abs(static_cast<int>(x)));
        }
        if (tone.peak >= 5) {
            const auto hz = crossings * sampleRate / frames;
            if (hz >= 170 && hz <= 450) tone.pitch = 300;
            else if (hz >= 730 && hz <= 1100) tone.pitch = 900;
            else if (hz >= 1300 && hz <= 1700) tone.pitch = 1500;
        }
        if (!(flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR)) tone.qpc100ns = clock;
    }
    return capture.ReleaseBuffer(frames);
}

int primary_color(COLORREF pixel) {
    if (pixel == CLR_INVALID) return 0;
    const auto r = GetRValue(pixel), g = GetGValue(pixel), b = GetBValue(pixel);
    if (r > 140 && g < 85 && b < 85) return 1;
    if (g > 140 && r < 85 && b < 85) return 2;
    if (r > 140 && b > 140 && g < 85) return 5;
    return 0;
}

int tagged_frame(COLORREF pixel) {
    if (pixel == CLR_INVALID || GetRValue(pixel) > 50 || GetBValue(pixel) < 170) return -1;
    const int green = GetGValue(pixel);
    const int frame = (green - 32 + 8) / 16;
    return frame >= 0 && frame <= 13 && std::abs(green - (32 + frame * 16)) < 8 ? frame : -1;
}

bool start_seek(HWND window, std::wstring_view player, std::wstring_view mode) {
    if (player == L"fw3") {
        if (mode == L"audio-track") return PostMessageW(window, WM_COMMAND, 1001, 0) != FALSE;
        if (mode == L"paused-tagged") SendMessageW(window, WM_COMMAND, 101, 0);
        if (mode == L"exact" || mode == L"tagged" || mode == L"paused-tagged")
            return SendMessageW(window, WM_APP + 4, 6000, 0) == 1;
        const HWND slider = GetDlgItem(window, 104);
        if (!slider) return false;
        if (mode == L"pointer") {
            RECT area{};
            GetClientRect(slider, &area);
            const auto point = MAKELPARAM(MulDiv(area.right, 6, 29), area.bottom / 2);
            SendMessageW(slider, WM_LBUTTONDOWN, MK_LBUTTON, point);
            SendMessageW(slider, WM_LBUTTONUP, 0, point);
            return true;
        }
        const auto request = [&](int seconds) {
            SendMessageW(slider, TBM_SETPOS, TRUE, MulDiv(10000, seconds, 29));
            SendMessageW(window, WM_HSCROLL, TB_THUMBPOSITION, reinterpret_cast<LPARAM>(slider));
        };
        if (mode == L"burst") {
            for (const int seconds : {16, 6, 12, 6, 16, 6, 12, 6, 21}) request(seconds);
        } else request(6);
        return true;
    }
    if (player == L"mpv") {
        HANDLE pipe = CreateFileW(L"\\\\.\\pipe\\fw3-seek-probe", GENERIC_WRITE, 0, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) return false;
        constexpr char request[] = "{\"command\":[\"seek\",6,\"absolute+exact\"]}\n";
        DWORD bytes{};
        const bool sent = WriteFile(pipe, request, sizeof(request) - 1, &bytes, nullptr) &&
            bytes == sizeof(request) - 1;
        CloseHandle(pipe);
        return sent;
    }
    return false;
}

int measure_playlist_transition(HWND window, POINT point, IAudioCaptureClient& capture,
                                bool manualNext, bool openingMarkers) {
    if (!IsZoomed(window)) return 2;
    fw3::qa::DesktopPixel desktop;
    const HDC screen = openingMarkers ? nullptr : GetDC(nullptr);
    if (openingMarkers) {
        const auto opened = desktop.open(point);
        if (FAILED(opened)) {
            std::fprintf(stderr, "Desktop capture failed: 0x%08lx\n", opened);
            return 2;
        }
    } else if (!screen) return 2;
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    const auto time = [&] {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        return now.QuadPart * 1000.0 / frequency.QuadPart;
    };
    const auto deadline = time() + 8000;
    bool sawBlue = false, audioFailed = false, oldVideoAfterTarget = false;
    bool sawSteadyVideo = !openingMarkers, sawSteadyAudio = !openingMarkers, skippedOpeningVideo = false;
    double firstYellow = 0, lastYellow = 0, firstTargetVideo = 0;
    double lastLeadAudio = 0, firstTargetAudio = 0, observeUntil = 0, requested = 0;
    unsigned oldAudioAfterTarget = 0;
    while (time() < deadline && GetForegroundWindow() == window) {
        COLORREF pixel = CLR_INVALID;
        LONGLONG presentedAt{};
        if (openingMarkers) {
            DWORD rgb{};
            const auto sampled = desktop.sample(rgb, &presentedAt);
            if (sampled == S_OK)
                pixel = RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
            else if (FAILED(sampled) && sampled != DXGI_ERROR_WAIT_TIMEOUT) {
                std::fprintf(stderr, "Desktop capture failed: 0x%08lx\n", sampled);
                return 2;
            }
        } else {
            pixel = GetPixel(screen, point.x, point.y);
        }
        const auto now = time();
        if (pixel != CLR_INVALID) {
            const double displayed = presentedAt ? presentedAt * 1000.0 / frequency.QuadPart : now;
            const auto red = GetRValue(pixel), green = GetGValue(pixel), blue = GetBValue(pixel);
            const bool blueMarker = blue > 140 && red < 85 && green < 85;
            const bool yellowMarker = red > 140 && green > 140 && blue < 85;
            const bool redMarker = red > 140 && green < 85 && blue < 85;
            const bool greenMarker = green > 140 && red < 85 && blue < 85;
            sawBlue |= blueMarker;
            if (firstTargetVideo) {
                oldVideoAfterTarget |= blueMarker || yellowMarker;
                sawSteadyVideo |= redMarker;
            } else if (sawBlue && yellowMarker) {
                if (!firstYellow) firstYellow = displayed;
                lastYellow = displayed;
            } else if (lastYellow && (openingMarkers ? greenMarker : redMarker)) {
                firstTargetVideo = displayed;
            } else if (openingMarkers && lastYellow && redMarker) skippedOpeningVideo = true;
        }
        Tone packet{};
        HRESULT result;
        while ((result = next_tone(capture, packet)) == S_OK) {
            if (!packet.qpc100ns) continue;
            const double packetTime = packet.qpc100ns / 10000.0;
            if (packet.pitch == 300) {
                if (firstTargetAudio) ++oldAudioAfterTarget;
                else lastLeadAudio = packetTime;
            } else if (lastLeadAudio) {
                if (!firstTargetAudio && packet.pitch == (openingMarkers ? 1500 : 900))
                    firstTargetAudio = packetTime;
                else if (firstTargetAudio && packet.pitch == 900) sawSteadyAudio = true;
            }
        }
        if (FAILED(result)) { audioFailed = true; break; }
        if (manualNext && !requested && lastYellow && !firstTargetVideo && lastLeadAudio) {
            DWORD_PTR ready{};
            if (SendMessageTimeoutW(window, WM_APP + 3, 35, 0, SMTO_ABORTIFHUNG, 50, &ready) && ready == 1) {
                INPUT keys[4]{};
                for (auto& key : keys) key.type = INPUT_KEYBOARD;
                keys[0].ki.wVk = VK_CONTROL;
                keys[1].ki.wVk = keys[2].ki.wVk = VK_NEXT;
                keys[2].ki.dwFlags = keys[3].ki.dwFlags = KEYEVENTF_KEYUP;
                keys[3].ki.wVk = VK_CONTROL;
                requested = time();
                if (SendInput(4, keys, sizeof(INPUT)) != 4) {
                    if (screen) ReleaseDC(nullptr, screen);
                    return 2;
                }
            }
        }
        if ((skippedOpeningVideo || (firstTargetVideo && sawSteadyVideo)) && firstTargetAudio && sawSteadyAudio) {
            if (!observeUntil) observeUntil = now + 200;
            if (now >= observeUntil) break;
        }
        if (screen) Sleep(1);
    }
    if (screen) ReleaseDC(nullptr, screen);
    if (audioFailed || skippedOpeningVideo || !observeUntil || time() < observeUntil || (manualNext && !requested)) {
        std::fprintf(stderr, "Incomplete transition: yellow=%d first_video=%d old_tone=%d first_tone=%d "
                     "steady_video=%d steady_tone=%d audio_error=%d\n",
                     lastYellow > 0, firstTargetVideo > 0, lastLeadAudio > 0, firstTargetAudio > 0,
                     sawSteadyVideo || skippedOpeningVideo, sawSteadyAudio, audioFailed);
        return 3;
    }
    const auto marker = openingMarkers ? "green" : "red";
    std::printf("first_yellow_to_%s_ms=%.2f last_yellow_to_%s_ms=%.2f audio_packet_gap_ms=%.2f "
                "new_audio_packet_minus_video_ms=%.2f old_audio_after_target=%u old_video_after_target=%d",
                marker, firstTargetVideo - firstYellow, marker, firstTargetVideo - lastYellow,
                firstTargetAudio - lastLeadAudio, firstTargetAudio - firstTargetVideo, oldAudioAfterTarget, oldVideoAfterTarget);
    if (manualNext) {
        DWORD_PTR adopted{};
        if (!SendMessageTimeoutW(window, WM_APP + 3, 34, 0, SMTO_ABORTIFHUNG, 50, &adopted)) return 2;
        std::printf(" request_to_video_ms=%.2f request_to_audio_packet_ms=%.2f used_prepared_source=%llu",
                    firstTargetVideo - requested, firstTargetAudio - requested, static_cast<unsigned long long>(adopted));
    }
    std::putchar('\n');
    return oldAudioAfterTarget || oldVideoAfterTarget ? 3 : 0;
}

int measure(HWND window, DWORD pid, std::wstring_view player, std::wstring_view mode) {
    const bool burst = mode == L"burst";
    const bool audioSwitch = mode == L"audio-track";
    const bool paused = mode == L"paused-tagged";
    const bool releaseOrder = mode == L"release-av-order";
    const bool release = mode == L"release" || releaseOrder;
    const bool tagged = mode == L"tagged" || paused;
    RECT bounds{}, region{};
    if (!GetWindowRect(window, &bounds)) return 2;
    POINT pixel{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
    if (GetWindowRgnBox(window, &region) == SIMPLEREGION &&
        region.right - region.left == 1 && region.bottom - region.top == 1)
        pixel = {bounds.left + region.left, bounds.top + region.top};
    auto activation = Make<Activation>();
    if (!activation || !activation->complete) return 2;
    AUDIOCLIENT_ACTIVATION_PARAMS parameters{};
    parameters.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    parameters.ProcessLoopbackParams = {pid, PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE};
    PROPVARIANT arg{};
    arg.vt = VT_BLOB;
    arg.blob = {sizeof(parameters), reinterpret_cast<BYTE*>(&parameters)};
    ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
    HRESULT result = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient),
        &arg, activation.Get(), &operation);
    if (FAILED(result) || WaitForSingleObject(activation->complete, 2500) != WAIT_OBJECT_0) {
        std::fprintf(stderr, "audio activation: 0x%08lx\n", result);
        return 2;
    }
    if (FAILED(activation->result)) return 2;
    const auto& client = activation->client;
    const WAVEFORMATEX format{WAVE_FORMAT_PCM, channels, sampleRate, sampleRate * channels * 2, channels * 2, 16, 0};
    result = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 0, 0, &format, nullptr);
    if (FAILED(result)) {
        std::fprintf(stderr, "audio format: 0x%08lx\n", result);
        return 2;
    }
    ComPtr<IAudioCaptureClient> capture;
    if (FAILED(client->GetService(IID_PPV_ARGS(capture.GetAddressOf()))) || FAILED(client->Start())) return 2;
    if (mode == L"playlist-av" || mode == L"playlist-av-next" || mode == L"playlist-av-opening")
        return measure_playlist_transition(window, pixel, *capture.Get(),
                                           mode == L"playlist-av-next", mode == L"playlist-av-opening");

    LARGE_INTEGER frequency{}, before{};
    QueryPerformanceFrequency(&frequency);
    const auto time = [&] {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        return now.QuadPart * 1000.0 / frequency.QuadPart;
    };
    HDC screen = GetDC(nullptr);
    if (!screen) return 2;
    const double deadline = time() + 3200;
    double videoMs = -1, audioMs = -1, audioPacketMs = -1, inputMs = -1;
    double started = -1;
    double repeatAt = -1;
    int repeatCount = 0;
    int initialColor = 0, initialPeak = 0;
    int firstFrame = -1;
    int oldAudioBeforeTarget = 0, oldAudioAfterTarget = 0, targetAudioPackets = 0;
    LRESULT releaseStartPosition = -1;
    COLORREF lastPixel = CLR_INVALID;
    LRESULT renderedBefore = -1;
    LRESULT audioSwitchPosition = -1;
    Tone tone;
    while (time() < deadline) {
        if (release && repeatAt >= 0 && started < 0 && time() >= repeatAt + 30.0 * repeatCount) {
            if (repeatCount < 21) {
                PostMessageW(window, WM_KEYDOWN, VK_RIGHT, 0x40000001);
                ++repeatCount;
            } else {
                QueryPerformanceCounter(&before);
                started = time();
                const BOOL posted = PostMessageW(window, WM_KEYUP, VK_RIGHT, 0xc0000001);
                if (!posted) {
                    ReleaseDC(nullptr, screen);
                    client->Stop();
                    return 2;
                }
                inputMs = time() - started;
            }
        }
        lastPixel = GetPixel(screen, pixel.x, pixel.y);
        const int color = primary_color(lastPixel);
        if (started < 0 && color && (!releaseOrder || repeatAt < 0)) initialColor = color;
        while (next_tone(*capture.Get(), tone) == S_OK) {
            if (started < 0) initialPeak = (std::max)(initialPeak, tone.peak);
            if (releaseOrder && started >= 0) {
                const double packetMs = tone.qpc100ns
                    ? tone.qpc100ns / 10000.0 - before.QuadPart * 1000.0 / frequency.QuadPart
                    : time() - started;
                if (packetMs >= 0) {
                    if (tone.pitch == 300 && !targetAudioPackets) ++oldAudioBeforeTarget;
                    else if (tone.pitch == 300) ++oldAudioAfterTarget;
                    if (tone.pitch == 900) ++targetAudioPackets;
                }
            }
            if (started < 0 && repeatAt < 0 && color == 1 && tone.pitch == 300) {
                if (release) {
                    if (releaseOrder) releaseStartPosition = SendMessageW(window, WM_APP + 3, 5, 0);
                    PostMessageW(window, WM_KEYDOWN, VK_RIGHT, 1);
                    repeatAt = time() + 300;
                    continue;
                }
                if (audioSwitch) {
                    audioSwitchPosition = SendMessageW(window, WM_APP + 3, 5, 0);
                    if (audioSwitchPosition < 1000000) continue;
                }
                if (paused) renderedBefore = SendMessageW(window, WM_APP + 3, 0, 0);
                QueryPerformanceCounter(&before);
                started = time();
                if (!start_seek(window, player, mode)) {
                    ReleaseDC(nullptr, screen);
                    client->Stop();
                    std::fputs("Seek command failed.\n", stderr);
                    return 2;
                }
                inputMs = time() - started;
            } else if (started >= 0 && tone.pitch == (burst ? 1500 : 900) && audioMs < 0) {
                audioMs = time() - started;
                if (tone.qpc100ns)
                    audioPacketMs = tone.qpc100ns / 10000.0 - before.QuadPart * 1000.0 / frequency.QuadPart;
            }
        }
        if (started >= 0 && !audioSwitch && videoMs < 0) {
            const int tag = tagged ? tagged_frame(lastPixel) : -1;
            if (tagged ? tag >= 0 : color == (burst ? 5 : 2)) {
                firstFrame = tag;
                videoMs = time() - started;
            }
        }
        const bool measured = audioSwitch ? audioMs >= 0 : videoMs >= 0 && (paused || audioMs >= 0);
        if (measured && (!releaseOrder || time() - started >= (std::max)(videoMs, audioMs) + 200.0)) break;
        Sleep(2);
    }
    ReleaseDC(nullptr, screen);
    client->Stop();
    double seekedMs = -1;
    if (player == L"fw3" && (mode == L"exact" || tagged) && started >= 0) {
        const auto ticks = SendMessageW(window, WM_APP + 3, 4, 0);
        if (ticks >= before.QuadPart) seekedMs = (ticks - before.QuadPart) * 1000.0 / frequency.QuadPart;
    }
    std::printf("input_ms=%.1f video_ms=%.1f audio_ms=%.1f audio_packet_ms=%.1f seeked_event_ms=%.1f "
                "first_frame_offset=%d initial_color=%d initial_peak=%d\n",
        inputMs, videoMs, audioMs, audioPacketMs, seekedMs, firstFrame, initialColor, initialPeak);
    if (!initialColor)
        std::fprintf(stderr, "No reference video at (%ld,%ld), pixel=0x%08lx.\n", pixel.x, pixel.y, lastPixel);
    if (paused)
        std::printf("rendered_before=%lld rendered_after=%lld\n", static_cast<long long>(renderedBefore),
                    static_cast<long long>(SendMessageW(window, WM_APP + 3, 0, 0)));
    if (releaseOrder) {
        const auto final = SendMessageW(window, WM_APP + 3, 5, 0);
        const auto target = releaseStartPosition + 110000000;
        std::printf("old_audio_before_target=%d old_audio_after_target=%d target_audio_packets=%d "
                    "target_position_ms=%.1f final_position_ms=%.1f\n",
                    oldAudioBeforeTarget, oldAudioAfterTarget, targetAudioPackets, target / 1000.0, final / 1000.0);
        return releaseStartPosition >= 0 && videoMs >= 0 && audioMs >= 0 && targetAudioPackets && !oldAudioBeforeTarget &&
               !oldAudioAfterTarget && final >= target - 200000 && final <= target + 1200000 ? 0 : 3;
    }
    if (audioSwitch) {
        const auto after = SendMessageW(window, WM_APP + 3, 5, 0);
        std::printf("audio_switch_from_ms=%.1f audio_switch_to_ms=%.1f\n",
                    audioSwitchPosition / 1000.0, after / 1000.0);
        return audioMs >= 0 && primary_color(lastPixel) == 1 && after >= audioSwitchPosition - 100000 ? 0 : 3;
    }
    return videoMs >= 0 && (paused || audioMs >= 0) ? 0 : 3;
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 4 || argc > 6) {
        std::fputs("Usage: FW3SeekProbe <HWND decimal> <process ID> <fw3|mpv> "
                   "[exact|tagged|paused-tagged|single|burst|pointer|audio-track|held|eof-color|release|release-av-order|held-release-video|held-frame-order|tap-seek-video|tap-seek-mp4-video|tap-seek-mp4-baseline|tap-frame-order|exact-frame-order|playlist-av|playlist-av-next|playlist-av-opening] [tap phase ms]\n", stderr);
        return 1;
    }
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 2;
    const auto window = reinterpret_cast<HWND>(std::wcstoull(argv[1], nullptr, 10));
    const auto pid = std::wcstoul(argv[2], nullptr, 10);
    const std::wstring_view mode = argc >= 5 ? argv[4] : L"single";
    int result;
    if (mode == L"held" && std::wstring_view(argv[3]) == L"fw3") result = measure_held_seek(window);
    else if ((mode == L"tap-frame-order" || mode == L"exact-frame-order") && std::wstring_view(argv[3]) == L"fw3")
        result = measure_tap_frame_order(window, mode == L"exact-frame-order");
    else if (mode.substr(0, 9) == L"tap-seek-" && std::wstring_view(argv[3]) == L"fw3")
        result = measure_tap_seek_video(window, argc == 6 ? static_cast<int>(std::wcstol(argv[5], nullptr, 10)) : 0,
                                        mode != L"tap-seek-video", mode == L"tap-seek-mp4-baseline");
    else if ((mode == L"held-release-video" || mode == L"held-frame-order") && std::wstring_view(argv[3]) == L"fw3")
        result = measure_held_release_video(window, mode == L"held-frame-order");
    else if (mode == L"eof-color" && std::wstring_view(argv[3]) == L"fw3") result = measure_eof_seek_color(window);
    else result = measure(window, pid, argv[3], mode);
    CoUninitialize();
    return result;
}

