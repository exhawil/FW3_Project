#include <windows.h>
#include "desktop-pixel.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

int color_distance(DWORD a, DWORD b) noexcept {
    const auto channel = [a, b](unsigned shift) {
        return std::abs(static_cast<int>((a >> shift) & 0xff) - static_cast<int>((b >> shift) & 0xff));
    };
    return channel(0) + channel(8) + channel(16);
}

double player_time(HWND window) noexcept {
    DWORD_PTR response{};
    if (!SendMessageTimeoutW(window, WM_APP + 3, 5, 0, SMTO_ABORTIFHUNG, 1000, &response)) return -1;
    return static_cast<LRESULT>(response) / 1000000.0;
}

int decode_frame_tag(DWORD pixel) noexcept {
    int value{};
    for (int i = 0; i < 3; ++i) {
        const auto component = static_cast<int>((pixel >> (8 * (2 - i))) & 255);
        const auto bin = component / 32;
        if (std::abs(component - (16 + 32 * bin)) > 13) return -1;
        value |= bin << (3 * i);
    }
    return value;
}

}

int measure_held_seek(HWND window) {
    RECT bounds{}, region{};
    const HWND volume = GetDlgItem(window, 105);
    if (!GetWindowRect(window, &bounds) || GetWindowRgnBox(window, &region) != SIMPLEREGION ||
        region.right - region.left != 1 || region.bottom - region.top != 1 || GetForegroundWindow() == window ||
        !(GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) ||
        !volume || SendMessageW(volume, WM_USER, 0, 0) != 1) return 2;
    const POINT point{bounds.left + region.left, bounds.top + region.top};
    fw3::qa::DesktopPixel capture;
    HRESULT result = capture.open(point);
    if (FAILED(result)) {
        std::fprintf(stderr, "Desktop Duplication could not start: 0x%08lx\n", result);
        return 2;
    }

    const auto readyDeadline = Clock::now() + 4s;
    double startTime{};
    do {
        if (Clock::now() >= readyDeadline) return 2;
        std::this_thread::sleep_for(10ms);
        startTime = player_time(window);
    } while (startTime < 0.03);
    DWORD pixel{}, previous{};
    constexpr int repeats = 21;
    constexpr auto step = 30ms;
    constexpr auto hold = repeats * step;
    PostMessageW(window, WM_KEYDOWN, VK_RIGHT, 1);
    const auto repeatStart = Clock::now() + 300ms;
    std::jthread input([=] {
        for (int i = 0; i < repeats; ++i) {
            std::this_thread::sleep_until(repeatStart + i * step);
            PostMessageW(window, WM_KEYDOWN, VK_RIGHT, 0x40000001);
        }
        std::this_thread::sleep_until(repeatStart + hold);
        PostMessageW(window, WM_KEYUP, VK_RIGHT, 0xc0000001);
    });
    int samples{}, changed{}, strongChanges{};
    double firstChange = -1, lastChange = 0, longestGap = 0;
    while (Clock::now() < repeatStart + hold + 700ms) {
        result = capture.sample(pixel);
        if (result == DXGI_ERROR_WAIT_TIMEOUT || result == S_FALSE) continue;
        if (FAILED(result)) return 2;
        const auto elapsed = Clock::now() - repeatStart;
        const int difference = color_distance(pixel, previous);
        previous = pixel;
        if (elapsed < 0ms || elapsed >= hold) continue;
        ++samples;
        if (!difference) continue;
        ++changed;
        if (difference <= 22) continue;
        ++strongChanges;
        const double ms = std::chrono::duration<double, std::milli>(elapsed).count();
        if (firstChange < 0) firstChange = ms;
        if (ms - lastChange > longestGap) longestGap = ms - lastChange;
        lastChange = ms;
    }
    const double endTime = player_time(window);
    const auto previews = SendMessageW(window, WM_APP + 3, 10, 0);
    const double expected = startTime + 5 * (repeats + 1);
    if (hold.count() - lastChange > longestGap) longestGap = hold.count() - lastChange;
    std::printf("desktop_samples=%d pixel_changes=%d strong_changes=%d first_strong_change_ms=%.1f "
                "longest_gap_ms=%.1f expected_s=%.3f final_s=%.3f preview_callbacks=%lld\n",
                samples, changed, strongChanges, firstChange, longestGap, expected, endTime,
                static_cast<long long>(previews));
    return samples && endTime >= expected - 0.1 && endTime <= expected + 1.5 ? 0 : 3;
}

int measure_eof_seek_color(HWND window) {
    RECT bounds{}, region{}, videoBounds{};
    if (!GetWindowRect(window, &bounds) || GetWindowRgnBox(window, &region) != SIMPLEREGION ||
        region.right - region.left != 1 || region.bottom - region.top != 1)
        return 2;
    const POINT dot{bounds.left + region.left, bounds.top + region.top};
    fw3::qa::DesktopPixel capture;
    if (FAILED(capture.open(dot))) return 2;
    DWORD pixel{};
    auto wait = [&](auto condition, Clock::duration limit) {
        const auto end = Clock::now() + limit;
        do {
            DWORD update{};
            if (capture.sample(update) == S_OK) pixel = update;
            if (condition()) return true;
        } while (Clock::now() < end);
        return false;
    };
    if (!wait([&] { return player_time(window) > 0.08; }, 5s)) return 2;
    const HWND video = FindWindowExW(window, nullptr, L"FW3.MediaPlay.Video", nullptr);
    const HWND renderer = FindWindowExW(video, nullptr, L"FW3.MediaPlay.Render", nullptr);
    if (!renderer || !GetWindowRect(renderer, &videoBounds)) return 2;
    const double x = (dot.x - videoBounds.left + 0.5) / (videoBounds.right - videoBounds.left);
    const double y = (dot.y - videoBounds.top + 0.5) / (videoBounds.bottom - videoBounds.top);
    const auto capture_at = [&](const char* phase, double seconds) {
        if (!wait([&] { return player_time(window) >= seconds; }, 3s)) return false;
        const double now = player_time(window);
        std::printf("phase=%s time_s=%.6f pixel_rgb=%06lx x=%.5f y=%.5f\n", phase, now, pixel, x, y);
        return true;
    };
    if (!SendMessageW(window, WM_APP + 4, 245100, 0) || !capture_at("direct", 245.43)) return 2;
    if (!SendMessageW(window, WM_APP + 4, 254850, 0) || !capture_at("end", 255.10)) return 2;
    wait([] { return false; }, 200ms);
    PostMessageW(window, WM_KEYDOWN, VK_LEFT, 1);
    PostMessageW(window, WM_KEYUP, VK_LEFT, 0xc0000001);
    if (!wait([&] { const auto t = player_time(window); return t > 250 && t < 251; }, 2s)) return 3;
    wait([] { return false; }, 180ms);
    PostMessageW(window, WM_KEYDOWN, VK_LEFT, 1);
    PostMessageW(window, WM_KEYUP, VK_LEFT, 0xc0000001);
    if (!wait([&] { const auto t = player_time(window); return t > 245 && t < 246; }, 2s)) return 3;
    wait([] { return false; }, 280ms);
    const double final = player_time(window);
    std::printf("phase=two-left time_s=%.6f pixel_rgb=%06lx x=%.5f y=%.5f\n", final, pixel, x, y);
    // The sampled play.webm pixel is RGB (0, 0, 31) throughout the measured interval.
    constexpr DWORD expected = 0x00001f;
    return final > 245.35 && final < 245.68 && color_distance(expected, pixel) <= 10 ? 0 : 3;
}


int measure_held_release_video(HWND window, bool tagged) {
    const auto volume = GetDlgItem(window, 105);
    if (!IsZoomed(window) || !volume || SendMessageW(volume, WM_USER, 0, 0) != 1) {
        std::fputs("Expected a maximized player at 1 percent volume.\n", stderr);
        return 2;
    }
    const auto video = FindWindowExW(window, nullptr, L"FW3.MediaPlay.Video", nullptr);
    const auto renderer = FindWindowExW(video, nullptr, L"FW3.MediaPlay.Render", nullptr);
    RECT bounds{};
    const auto readyDeadline = Clock::now() + 4s;
    while (!renderer || !GetWindowRect(renderer, &bounds) || bounds.right - bounds.left < 320 ||
           player_time(window) < 0.015 || GetForegroundWindow() != window) {
        if (Clock::now() >= readyDeadline) {
            std::fputs("Maximized foreground video did not start.\n", stderr);
            return 2;
        }
        std::this_thread::sleep_for(5ms);
    }
    const POINT point{bounds.left + (bounds.right - bounds.left) / 2,
                      bounds.top + (bounds.bottom - bounds.top) * 46 / 100};
    fw3::qa::DesktopPixel capture;
    if (const HRESULT result = capture.open(point); FAILED(result)) {
        std::fprintf(stderr, "Desktop Duplication could not start: 0x%08lx\n", result);
        return 2;
    }
    if (!SendMessageW(window, WM_APP + 4, 0, 0)) {
        std::fputs("Player did not accept the starting seek.\n", stderr);
        return 2;
    }
    const auto startDeadline = Clock::now() + 2s;
    double startTime{};
    do {
        if (Clock::now() >= startDeadline) {
            std::fprintf(stderr, "Playback did not return to the starting interval (%.3fs).\n", startTime);
            return 2;
        }
        startTime = player_time(window);
        if (startTime >= 0.015 && startTime < 0.200) break;
        std::this_thread::sleep_for(1ms);
    } while (true);

    constexpr int repeats = 21;
    constexpr auto step = 30ms;
    const auto repeatStart = Clock::now() + 300ms;
    const auto release = repeatStart + repeats * step;
    PostMessageW(window, WM_KEYDOWN, VK_RIGHT, 1);
    std::atomic<LONGLONG> releasedAt{};
    std::jthread input([&] {
        for (int i = 0; i < repeats; ++i) {
            std::this_thread::sleep_until(repeatStart + i * step);
            PostMessageW(window, WM_KEYDOWN, VK_RIGHT, 0x40000001);
        }
        std::this_thread::sleep_until(release);
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        releasedAt.store(now.QuadPart);
        PostMessageW(window, WM_KEYUP, VK_RIGHT, 0xc0000001);
    });

    struct DesktopFrame { LONGLONG time; DWORD pixel; };
    std::vector<DesktopFrame> updates;
    updates.reserve(120);
    while (Clock::now() < release + 450ms) {
        DWORD pixel{};
        LONGLONG present{};
        const auto hr = capture.sample(pixel, &present);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT || hr == S_FALSE) continue;
        if (FAILED(hr) || GetForegroundWindow() != window) {
            std::fprintf(stderr, "Desktop capture interrupted (0x%08lx).\n", hr);
            return 2;
        }
        updates.push_back({present, pixel});
    }

    const auto keyup = releasedAt.load();
    const auto submittedAt = SendMessageW(window, WM_APP + 3, 11, 0);
    const auto hiddenAt = SendMessageW(window, WM_APP + 3, 12, 0);
    const auto previewCount = SendMessageW(window, WM_APP + 3, 10, 0);
    const double target = startTime + 5 * (repeats + 1);
    const auto endTime = player_time(window);
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    const auto delay = [&](LONGLONG time) {
        return time >= keyup ? 1000.0 * (time - keyup) / frequency.QuadPart : -1.0;
    };
    double firstChange = -1, resumedPreviewChange = -1, nativeChange = -1;
    LONGLONG lastBeforeRelease{};
    for (size_t i = 1; i < updates.size(); ++i) {
        const auto frame = updates[i];
        if (frame.pixel == updates[i - 1].pixel) continue;
        if (frame.time < keyup) {
            lastBeforeRelease = frame.time;
            continue;
        }
        if (firstChange < 0) firstChange = delay(frame.time);
        if (resumedPreviewChange < 0 && submittedAt >= keyup && frame.time >= submittedAt &&
            (hiddenAt < keyup || frame.time < hiddenAt)) resumedPreviewChange = delay(frame.time);
        if (nativeChange < 0 && hiddenAt >= keyup && frame.time >= hiddenAt) nativeChange = delay(frame.time);
    }
    const double releaseGap = firstChange >= 0 && lastBeforeRelease
        ? firstChange + 1000.0 * (keyup - lastBeforeRelease) / frequency.QuadPart : -1.0;
    std::printf("gpu_resume_ms=%.1f first_screen_change_ms=%.1f preview_resume_screen_ms=%.1f "
                "release_screen_gap_ms=%.1f "
                "native_screen_ms=%.1f target_s=%.3f final_s=%.3f preview_callbacks=%lld desktop_frames=%zu\n",
                delay(submittedAt), firstChange, resumedPreviewChange, releaseGap, nativeChange, target, endTime,
                static_cast<long long>(previewCount), updates.size());
    const bool reachedPosition = endTime >= target - 0.1 && endTime <= target + 0.9;
    if (!tagged) return resumedPreviewChange >= 0 && reachedPosition ? 0 : 3;

    constexpr int tagPeriod = 512;
    constexpr double fixtureRate = 30.0;
    const int expected = static_cast<int>(std::lround(target * fixtureRate));
    int previous = -1, highest = -1, backwards = 0, skipped = 0, invalid = 0, nativeTags = 0;
    std::printf("tags=");
    for (const auto& frame : updates) {
        if (frame.time < keyup) continue;
        const auto tag = decode_frame_tag(frame.pixel);
        const int number = tag < 0 ? -1 : tag + tagPeriod *
            static_cast<int>(std::lround(static_cast<double>(expected - tag) / tagPeriod));
        if (previous < 0 && (number < expected - 3 || number > expected + 7)) continue;
        if (number == previous) continue;
        std::printf("%d@%.1f,", number, delay(frame.time));
        if (number < 0) {
            ++invalid;
            continue;
        }
        if (number < highest) ++backwards;
        if (highest >= 0 && number > highest + 1) skipped += number - highest - 1;
        if (number > highest) highest = number;
        if (hiddenAt >= keyup && frame.time >= hiddenAt) ++nativeTags;
        previous = number;
    }
    std::printf(" backwards=%d skipped=%d invalid=%d native_tags=%d expected=%d\n",
                backwards, skipped, invalid, nativeTags, expected);
    return reachedPosition && nativeTags && !backwards && !skipped && !invalid ? 0 : 3;
}

int measure_tap_seek_video(HWND window, int phaseMs, bool mp4, bool baseline) {
    const auto volume = GetDlgItem(window, 105);
    if (!IsZoomed(window) || !volume || SendMessageW(volume, WM_USER, 0, 0) != 1) {
        std::fputs("Expected a maximized player at 1 percent volume.\n", stderr);
        return 2;
    }
    const auto video = FindWindowExW(window, nullptr, L"FW3.MediaPlay.Video", nullptr);
    const auto renderer = FindWindowExW(video, nullptr, L"FW3.MediaPlay.Render", nullptr);
    const bool native = baseline || SendMessageW(window, WM_APP + 3, 15, 0) == 1;
    const auto readyDeadline = Clock::now() + 5s;
    RECT bounds{};
    while (!renderer || !GetWindowRect(renderer, &bounds) || bounds.right - bounds.left < 320 ||
           player_time(window) < 0.015 || GetForegroundWindow() != window || (!native && SendMessageW(window, WM_APP + 3, 13, 0) != 1)) {
        if (Clock::now() >= readyDeadline) {
            std::fprintf(stderr, "Playback setup incomplete: video=%ldx%ld focus=%d time=%.3f warm=%lld\n",
                         bounds.right - bounds.left, bounds.bottom - bounds.top, GetForegroundWindow() == window,
                         player_time(window), static_cast<long long>(SendMessageW(window, WM_APP + 3, 13, 0)));
            return 2;
        }
        std::this_thread::sleep_for(5ms);
    }
    // In each fixture the selected pixel is dark before the tap and bright at its target keyframe.
    const LONGLONG referenceMs = mp4 ? 60270 : 170150;
    const double sourceTime = referenceMs / 1000.0;
    const POINT point{bounds.left + (bounds.right - bounds.left) * (mp4 ? 55 : 63) / 128,
                      bounds.top + (bounds.bottom - bounds.top) * (mp4 ? 17 : 39) / 72};
    const auto bright = [](DWORD pixel) {
        return (pixel & 255) >= 160 && ((pixel >> 8) & 255) >= 160 && ((pixel >> 16) & 255) >= 160;
    };
    fw3::qa::DesktopPixel capture;
    if (const HRESULT hr = capture.open(point); FAILED(hr)) {
        std::fprintf(stderr, "Desktop Duplication could not start: 0x%08lx\n", hr);
        return 2;
    }
    if (!SendMessageW(window, WM_APP + 4, static_cast<WPARAM>(referenceMs), 0)) {
        std::fputs("Player did not accept the reference seek.\n", stderr);
        return 2;
    }
    const auto startDeadline = Clock::now() + 3s;
    DWORD initial{};
    LONGLONG reference{};
    for (;;) {
        const auto mediaTime = player_time(window);
        if (Clock::now() >= startDeadline) {
            std::fputs("Player did not reach the dark reference scene.\n", stderr);
            return 2;
        }
        if (capture.sample(initial, &reference) == S_OK && initial > 0 && !bright(initial) &&
            mediaTime >= sourceTime + 0.070 && mediaTime < sourceTime + 0.400) break;
    }

    LARGE_INTEGER frequency{}, keyDown{}, keyUp{};
    QueryPerformanceFrequency(&frequency);
    std::jthread input([&] {
        QueryPerformanceCounter(&keyDown);
        const auto offset = phaseMs * frequency.QuadPart / 1000;
        if (offset > 0 && keyDown.QuadPart < reference + offset) {
            const auto timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                                      TIMER_MODIFY_STATE | SYNCHRONIZE);
            if (timer) {
                LARGE_INTEGER due{};
                due.QuadPart = -(reference + offset - keyDown.QuadPart) * 10000000 / frequency.QuadPart;
                if (due.QuadPart < 0 && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
                    WaitForSingleObject(timer, 25);
                CloseHandle(timer);
            }
            QueryPerformanceCounter(&keyDown);
        }
        PostMessageW(window, WM_KEYDOWN, VK_RIGHT, 1);
        std::this_thread::sleep_for(8ms);
        QueryPerformanceCounter(&keyUp);
        PostMessageW(window, WM_KEYUP, VK_RIGHT, 0xc0000001);
    });

    struct DesktopFrame { LONGLONG time; DWORD pixel; };
    std::vector<DesktopFrame> frames;
    frames.reserve(64);
    const auto end = Clock::now() + (mp4 && !baseline ? 650ms : 400ms);
    while (Clock::now() < end) {
        DWORD pixel{};
        LONGLONG time{};
        const auto hr = capture.sample(pixel, &time);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT || hr == S_FALSE) continue;
        if (FAILED(hr) || GetForegroundWindow() != window) {
            std::fprintf(stderr, "Desktop capture interrupted (0x%08lx).\n", hr);
            return 2;
        }
        frames.push_back({time, pixel});
    }
    input.join();

    const auto firstSubmit = SendMessageW(window, WM_APP + 3, 14, 0);
    const auto nextSubmit = SendMessageW(window, WM_APP + 3, 11, 0);
    const auto handoff = SendMessageW(window, WM_APP + 3, 12, 0);
    const auto delay = [&](LONGLONG time) {
        return time >= keyDown.QuadPart ? 1000.0 * (time - keyDown.QuadPart) / frequency.QuadPart : -1.0;
    };
    LONGLONG targetVisible{}, movingVisible{};
    DWORD targetPixel{}, brightest{};
    int greatestChange{}, oldSceneFrames{};
    LONGLONG handoffMotion{};
    DWORD previousPixel = initial;
    for (const auto& frame : frames) {
        if (frame.time < keyDown.QuadPart) continue;
        const auto difference = color_distance(initial, frame.pixel);
        if (difference > greatestChange) {
            greatestChange = difference;
            brightest = frame.pixel;
        }
        if (targetVisible && mp4 && color_distance(initial, frame.pixel) <= 18) ++oldSceneFrames;
        if (targetVisible && handoff >= keyDown.QuadPart && frame.time >= handoff &&
            !handoffMotion && color_distance(previousPixel, frame.pixel) >= 3)
            handoffMotion = frame.time;
        previousPixel = frame.pixel;
        if (!bright(frame.pixel)) continue;
        if (!targetVisible) {
            targetVisible = frame.time;
            targetPixel = frame.pixel;
        } else if (!movingVisible && frame.time >= nextSubmit && color_distance(frame.pixel, targetPixel) >= 3) {
            movingVisible = frame.time;
        }
    }
    const double final = player_time(window);
    std::printf("phase_ms=%.1f key_duration_ms=%.1f gpu_target_ms=%.1f target_visible_ms=%.1f "
                "gpu_next_ms=%.1f target_motion_ms=%.1f handoff_ms=%.1f final_s=%.3f desktop_frames=%zu initial_rgb=%06lx largest_change_rgb=%06lx after_handoff_ms=%.1f old_scene_frames=%d\n",
                1000.0 * (keyDown.QuadPart - reference) / frequency.QuadPart,
                delay(keyUp.QuadPart), delay(firstSubmit), delay(targetVisible), delay(nextSubmit),
                delay(movingVisible), delay(handoff), final, frames.size(), initial, brightest, delay(handoffMotion), oldSceneFrames);
    const bool followThrough = !mp4 || baseline || (handoffMotion && !oldSceneFrames);
    return (native || (delay(firstSubmit) >= 0 && delay(nextSubmit) >= 0)) && targetVisible && movingVisible &&
           followThrough && final > sourceTime + 5.0 && final < sourceTime + (mp4 ? 6.2 : 5.85) ? 0 : 3;
}

int measure_tap_frame_order(HWND window, bool exact) {
    const auto volume = GetDlgItem(window, 105);
    if (!IsZoomed(window) || !volume || SendMessageW(volume, WM_USER, 0, 0) != 1) return 2;
    const auto video = FindWindowExW(window, nullptr, L"FW3.MediaPlay.Video", nullptr);
    const auto renderer = FindWindowExW(video, nullptr, L"FW3.MediaPlay.Render", nullptr);
    const auto ready = Clock::now() + 5s;
    RECT bounds{};
    while (!renderer || !GetWindowRect(renderer, &bounds) || bounds.right - bounds.left < 320 ||
           GetForegroundWindow() != window || SendMessageW(window, WM_APP + 3, 13, 0) != 1) {
        if (Clock::now() >= ready) {
            std::fputs("Unable to warm the frame-tag fixture.\n", stderr);
            return 2;
        }
        std::this_thread::sleep_for(5ms);
    }

    fw3::qa::DesktopPixel capture;
    const POINT point{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
    if (FAILED(capture.open(point)) || !SendMessageW(window, WM_APP + 4, 330, 0)) return 2;
    const auto start = Clock::now() + 3s;
    for (;;) {
        DWORD pixel{};
        if (Clock::now() >= start) {
            std::fputs("The frame-tag fixture did not reach its starting segment.\n", stderr);
            return 2;
        }
        if (capture.sample(pixel) != S_OK) continue;
        const auto time = player_time(window);
        if (time > .4 && time < .75 && decode_frame_tag(pixel) >= 0 && decode_frame_tag(pixel) < 21) break;
    }

    LARGE_INTEGER key{}, hz{};
    QueryPerformanceFrequency(&hz);
    QueryPerformanceCounter(&key);
    const auto renderedBefore = SendMessageW(window, WM_APP + 3, 0, 0);
    if (exact) {
        if (!SendMessageW(window, WM_APP + 4, 5005, 0)) return 2;
    } else {
        PostMessageW(window, WM_KEYDOWN, VK_RIGHT, 1);
        PostMessageW(window, WM_KEYUP, VK_RIGHT, 0xc0000001);
    }

    bool reached = false;
    int previous = -1, backwards = 0, gaps = 0, invalid = 0;
    const auto end = Clock::now() + 525ms;
    std::printf("frames=");
    while (Clock::now() < end) {
        DWORD pixel{};
        LONGLONG displayed{};
        const auto hr = capture.sample(pixel, &displayed);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT || hr == S_FALSE) continue;
        if (FAILED(hr) || GetForegroundWindow() != window) return 2;
        const int current = decode_frame_tag(pixel);
        if (!reached && current >= 120 && current < 145) {
            reached = true;
            if (exact) gaps += current - 120;
        }
        if (!reached || current == previous) continue;
        std::printf("%d@%.1f[%lld],", current, 1000.0 * (displayed - key.QuadPart) / hz.QuadPart,
                    static_cast<long long>(SendMessageW(window, WM_APP + 3, 0, 0)));
        if (current < 0) ++invalid;
        else if (previous >= 0 && current < previous) ++backwards;
        else if (previous >= 0 && current > previous + 1) gaps += current - previous - 1;
        previous = current;
    }
    const auto hidden = SendMessageW(window, WM_APP + 3, 12, 0);
    std::printf(" handoff_ms=%.1f backwards=%d gaps=%d invalid=%d rendered_before=%lld\n",
                hidden >= key.QuadPart ? 1000.0 * (hidden - key.QuadPart) / hz.QuadPart : -1.0,
                backwards, gaps, invalid, static_cast<long long>(renderedBefore));
    return reached && previous >= 124 && !backwards && !gaps && !invalid ? 0 : 3;
}
