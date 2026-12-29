#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <string>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
static void check(HRESULT hr)
{
    if (FAILED(hr))
        throw hr;
}
static long long tick()
{
    LARGE_INTEGER x;
    QueryPerformanceCounter(&x);
    return x.QuadPart;
}
static double ms(long long ticks)
{
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return ticks * 1000. / f.QuadPart;
}
// System utilization since the last sample, including the dwell between keys.
static int system_load()
{
    static ULONGLONG lastTotal{}, lastIdle{};
    FILETIME idle{}, kernel{}, user{};
    if (!GetSystemTimes(&idle, &kernel, &user))
        return -1;
    auto ticks = [](FILETIME t) { return (ULONGLONG(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    auto total = ticks(kernel) + ticks(user);
    auto elapsed = total - lastTotal;
    auto busy = elapsed - (ticks(idle) - lastIdle);
    lastTotal = total;
    lastIdle = ticks(idle);
    return elapsed && busy <= elapsed ? int((busy * 100 + elapsed / 2) / elapsed) : -1;
}
struct Sensor
{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIOutputDuplication> dupe;
    ComPtr<ID3D11Texture2D> sample;
    RECT screen{};
    void init(HWND root)
    {
        auto mon = MonitorFromWindow(root, MONITOR_DEFAULTTONEAREST);
        ComPtr<IDXGIFactory1> f;
        check(CreateDXGIFactory1(IID_PPV_ARGS(&f)));
        ComPtr<IDXGIAdapter1> a;
        for (UINT i = 0; SUCCEEDED(f->EnumAdapters1(i, a.ReleaseAndGetAddressOf())); ++i)
        {
            ComPtr<IDXGIOutput> o;
            for (UINT j = 0; SUCCEEDED(a->EnumOutputs(j, o.ReleaseAndGetAddressOf())); ++j)
            {
                DXGI_OUTPUT_DESC info{};
                check(o->GetDesc(&info));
                if (info.Monitor != mon)
                    continue;
                screen = info.DesktopCoordinates;
                check(D3D11CreateDevice(a.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0,
                                        D3D11_SDK_VERSION, &device, nullptr, &ctx));
                ComPtr<IDXGIOutput1> out;
                check(o.As(&out));
                check(out->DuplicateOutput(device.Get(), &dupe));
                D3D11_TEXTURE2D_DESC d{};
                d.Width = d.Height = d.ArraySize = d.MipLevels = d.SampleDesc.Count = 1;
                d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                d.Usage = D3D11_USAGE_STAGING;
                d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                check(device->CreateTexture2D(&d, nullptr, &sample));
                return;
            }
        }
        throw E_FAIL;
    }
    long long read(int x, int y, UINT &color, unsigned delay)
    {
        ComPtr<IDXGIResource> surface;
        DXGI_OUTDUPL_FRAME_INFO info{};
        auto hr = dupe->AcquireNextFrame(delay, &info, &surface);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT)
            return 0;
        check(hr);
        auto t = info.LastPresentTime.QuadPart;
        if (t && PtInRect(&screen, POINT{x, y}))
        {
            UINT px = x - screen.left, py = y - screen.top;
            D3D11_BOX region{px, py, 0, px + 1, py + 1, 1};
            ComPtr<ID3D11Texture2D> frame;
            check(surface.As(&frame));
            ctx->CopySubresourceRegion(sample.Get(), 0, 0, 0, 0, frame.Get(), 0, &region);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            check(ctx->Map(sample.Get(), 0, D3D11_MAP_READ, 0, &mapped));
            color = *static_cast<UINT *>(mapped.pData) & 0xffffff;
            ctx->Unmap(sample.Get(), 0);
        }
        dupe->ReleaseFrame();
        return t;
    }
};
int main(int argc, char **argv)
{
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc < 3)
        return 2;
    const int delay = argc > 4 ? atoi(argv[4]) : argc > 3 ? 200 : 390;
    if (delay < 0 || delay > 5000)
        return 2;
    HWND root = (HWND)std::stoull(argv[1]), body = GetDlgItem(root, 1021), list = GetDlgItem(root, 1012);
    if (!body || !list)
        return 3;
    try
    {
        Sensor s;
        s.init(root);
        UINT color = 0;
        const int n = atoi(argv[2]);
        auto step = [&](int key, int target, int dwell) {
            const auto matches = [target](UINT rgb) {
                return abs(int(rgb & 255) - (target & 255)) <= 5 &&
                       abs(int(rgb >> 8 & 255) - (target >> 8 & 255)) <= 5 &&
                       abs(int(rgb >> 16) - (target >> 16)) <= 5;
            };
            RECT rc{};
            GetWindowRect(body, &rc);
            int x = rc.left + 30, y = rc.top + 30;
            s.read(x, y, color, 0);
            auto begin = tick();
            PostMessageW(list, WM_KEYDOWN, key, 1);
            PostMessageW(list, WM_KEYUP, key, 0xc0000001);
            bool gap = false;
            int stale = 0;
            auto old = color;
            while (ms(tick() - begin) < 3000)
            {
                GetWindowRect(body, &rc);
                x = rc.left + 30;
                y = rc.top + 30;
                auto shown = s.read(x, y, color, 40);
                if (shown < begin)
                    continue;
                if (GetAncestor(WindowFromPoint({x, y}), GA_ROOT) != root)
                {
                    printf("obscured\n");
                    return false;
                }
                if (matches(color))
                {
                    const auto observed = tick();
                    const auto first = color;
                    const auto cpu = system_load();
                    // Watch the cached-to-live handoff within the existing dwell.
                    int lost = 0;
                    const int watch = std::min(dwell,100);
                    while (ms(tick()-observed) < watch) {
                        const auto remaining = watch - static_cast<int>(ms(tick()-observed));
                        if (remaining <= 0) break;
                        if (!s.read(x,y,color,remaining)) continue;
                        if (GetAncestor(WindowFromPoint({x,y}),GA_ROOT) != root) {
                            printf("obscured\n");
                            return false;
                        }
                        if (!matches(color)) ++lost;
                    }
                    printf("%06x %.2f %.2f %d %d %d\n", first, ms(shown - begin), ms(observed - begin), stale, cpu, lost);
                    fflush(stdout);
                    const auto rest = dwell - static_cast<int>(ms(tick()-observed));
                    if (rest > 0) Sleep(rest);
                    return true;
                }
                if (old != color)
                    gap = true;
                else if (gap)
                    ++stale;
            }
            printf("miss %06x wanted %06x\n", color, target);
            return false;
        };
        system_load();
        if (!step(VK_HOME, 0x11ee44, 390))
            return 4;
        for (int i = 0; i < n; ++i)
        {
            int key = i % 2 ? VK_HOME : VK_END;
            int color = i % 2 ? 0x11ee44 : 0xee1144;
            if (argc > 3)
            {
                key = VK_DOWN;
                color = 0x100000 + ((i + 1) * 9217) % 0xe00000;
            }
            if (!step(key, color, delay))
                return 5;
        }
    }
    catch (HRESULT hr)
    {
        printf("DXGI %08lx\n", hr);
        return 1;
    }
}
