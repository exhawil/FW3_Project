#include "../gpu_view.hpp"
#include <chrono>
#include <cstdio>
#include <cstring>

using namespace imageview;
using Clock = std::chrono::steady_clock;

namespace {
constexpr UINT ready = WM_APP + 1;
constexpr SIZE size4k{3840, 2160};

bool initialize(GpuView& view, HWND window) {
    const auto deadline = GetTickCount64() + 10000;
    if (view.prepare(window, ready)) return true;
    while (GetTickCount64() < deadline) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == ready) return view.collect();
            if (msg.message == WM_CLOSE || msg.message == WM_QUIT) return false;
            DispatchMessageW(&msg);
        }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
    }
    return false;
}

bool run(HWND window) {
    BYTE* pixels{};
    auto image = make_image_bitmap(size4k, false, pixels);
    for (int row = 0; row < size4k.cy; ++row)
        std::memset(pixels + row * size4k.cx * 4, row % 256, size4k.cx * 4);
    GpuView view;
    for (int pass = 0; pass < 2; ++pass) {
        if (!initialize(view, window)) return false;
        std::vector<double> samples;
        for (int i = 0; i < 128; ++i) {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_CLOSE || msg.message == WM_QUIT) return false;
                DispatchMessageW(&msg);
            }
            const double x = i;
            const DrawRegion region{0, 0, 3840, 2160, x, 0, x + 3200, 1800};
            const auto start = Clock::now();
            if (!view.paint(window, size4k, image, region, {}, pass ? Filter::fsr : Filter::linear, 0, 0))
                return false;
            const auto ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            if (i >= 8) samples.push_back(ms);
        }
        std::sort(samples.begin(), samples.end());
        std::printf("3840x2160 %s paint+Present n=%zu p50=%.3fms p95=%.3fms\n",
            pass ? "FSR request" : "linear", samples.size(), samples[samples.size() / 2],
            samples[samples.size() * 95 / 100]);
        view.release_image();
        view.release();
    }
    return true;
}
}

int main() {
    auto window = CreateWindowW(L"STATIC", L"ImageView GPU benchmark", WS_POPUP,
        0, 0, 480, 270, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) return 1;
    ShowWindow(window, SW_SHOWNOACTIVATE);
    bool success = false;
    try { success = run(window); }
    catch (...) { std::fputs("GPU benchmark failed\n", stderr); }
    DestroyWindow(window);
    return success ? 0 : 1;
}
