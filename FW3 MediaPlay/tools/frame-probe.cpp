#include "../playback.hpp"
#include "../preview_surface.hpp"
#include "desktop-pixel.hpp"

#include <d3d10.h>
#include <d3d11.h>
#include <mferror.h>
#include <mfreadwrite.h>
#include <chrono>
#include <cstdio>
#include <cwchar>

namespace {

using fw3::media::ComPtr;
using fw3::media::PreviewSurface;
using Clock = std::chrono::steady_clock;
constexpr DWORD videoStream = MF_SOURCE_READER_FIRST_VIDEO_STREAM;

double elapsed_ms(Clock::time_point begin) {
    return std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
}

class PreviewDot {
public:
    ~PreviewDot() {
        if (window_) DestroyWindow(window_);
    }

    HRESULT open(ID3D11Device& device, IMFSourceReader& reader) {
        ComPtr<IMFMediaType> mediaType;
        UINT width{}, height{};
        HRESULT hr = reader.GetCurrentMediaType(videoStream, &mediaType);
        if (SUCCEEDED(hr)) hr = MFGetAttributeSize(mediaType.Get(), MF_MT_FRAME_SIZE, &width, &height);
        if (SUCCEEDED(hr)) hr = surface.open(device, width, height);
        if (FAILED(hr)) return hr;
        x_ = GetSystemMetrics(SM_CXSCREEN) / 2;
        y_ = GetSystemMetrics(SM_CYSCREEN) / 2;
        constexpr int probeWidth = 640, probeHeight = 360;
        constexpr int dotX = probeWidth / 2, dotY = probeHeight / 2;
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", nullptr, WS_POPUP,
                                  x_ - dotX, y_ - dotY, probeWidth, probeHeight,
                                  nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!window_) return HRESULT_FROM_WIN32(GetLastError());
        const HRGN region = CreateRectRgn(dotX, dotY, dotX + 1, dotY + 1);
        if (!region || !SetWindowRgn(window_, region, FALSE)) {
            if (region) DeleteObject(region);
            return E_FAIL;
        }
        ComPtr<IDXGIDevice> dxgi;
        hr = device.QueryInterface(IID_PPV_ARGS(&dxgi));
        if (SUCCEEDED(hr)) hr = DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&composition_));
        if (SUCCEEDED(hr)) hr = composition_->CreateTargetForHwnd(window_, TRUE, &target_);
        if (SUCCEEDED(hr)) hr = composition_->CreateVisual(&visual_);
        if (SUCCEEDED(hr)) hr = visual_->SetContent(surface.swap_chain());
        const D2D_MATRIX_3X2_F scale{probeWidth / static_cast<float>(width), 0,
                                    0, probeHeight / static_cast<float>(height), 0, 0};
        if (SUCCEEDED(hr)) hr = visual_->SetTransform(scale);
        if (SUCCEEDED(hr)) hr = target_->SetRoot(visual_.Get());
        if (FAILED(hr)) return hr;
        if (!SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0,
                                  SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW)) return E_FAIL;
        hr = composition_->Commit();
        if (SUCCEEDED(hr)) hr = composition_->WaitForCommitCompletion();
        if (SUCCEEDED(hr)) hr = capture_.open({x_, y_});
        return hr;
    }

    double until_visible(Clock::time_point start) {
        while (elapsed_ms(start) < 300.0) {
            MSG message;
            while (PeekMessageW(&message, window_, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
            DWORD pixel{};
            if (capture_.sample(pixel) != S_OK || !pixel || pixel == lastPixel_) continue;
            lastPixel_ = pixel;
            return elapsed_ms(start);
        }
        return -1;
    }

    PreviewSurface surface;
private:
    HWND window_{};
    int x_{}, y_{};
    DWORD lastPixel_{};
    fw3::qa::DesktopPixel capture_;
    ComPtr<IDCompositionDevice> composition_;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual> visual_;
};

HRESULT first_frame(IMFSourceReader& reader, LONGLONG target, bool exact, PreviewDot* dot) {
    const auto begin = Clock::now();
    PROPVARIANT position{};
    position.vt = VT_I8;
    position.hVal.QuadPart = target;
    HRESULT hr = reader.SetCurrentPosition(GUID_NULL, position);
    const double seekMs = elapsed_ms(begin);
    if (FAILED(hr)) return hr;

    for (unsigned reads = 1; reads <= 600; ++reads) {
        ComPtr<IMFSample> sample;
        DWORD flags{};
        LONGLONG pts{};
        hr = reader.ReadSample(videoStream, 0, nullptr, &flags, &pts, &sample);
        if (FAILED(hr)) return hr;
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return MF_E_END_OF_STREAM;
        if (!sample || (exact && pts < target)) continue;

        const double frameMs = elapsed_ms(begin);
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFDXGIBuffer> dxgi;
        ComPtr<ID3D11Texture2D> texture;
        const bool gpu = SUCCEEDED(sample->GetBufferByIndex(0, &buffer)) &&
                         SUCCEEDED(buffer.As(&dxgi)) &&
                         SUCCEEDED(dxgi->GetResource(IID_PPV_ARGS(&texture)));
        double visible = -1;
        if (dot && gpu) {
            UINT slice{};
            hr = dxgi->GetSubresourceIndex(&slice);
            if (SUCCEEDED(hr)) hr = dot->surface.present(*texture.Get(), slice);
            if (FAILED(hr)) return hr;
            visible = dot->until_visible(begin);
        }
        std::printf("mode=%s target_s=%.3f frame_s=%.3f seek_ms=%.1f frame_ms=%.1f visible_ms=%.1f reads=%u gpu=%d\n",
                    exact ? "exact" : "first", target / 10000000.0, pts / 10000000.0,
                    seekMs, frameMs, visible, reads, gpu);
        return gpu ? S_OK : E_NOINTERFACE;
    }
    return MF_E_TRANSFORM_NEED_MORE_INPUT;
}

int probe(const wchar_t* path, bool display) {
    fw3::media::Platform platform;
    HRESULT hr = platform.start();
    const char* stage = "platform";
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D10Multithread> multithread;
    ComPtr<IMFDXGIDeviceManager> manager;
    ComPtr<IMFAttributes> attributes;
    ComPtr<IMFSourceReader> reader;
    ComPtr<IMFMediaType> output;
    UINT token{};
    const auto begin = Clock::now();
    if (SUCCEEDED(hr)) {
        stage = "device";
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                              D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0,
                              D3D11_SDK_VERSION, &device, nullptr, nullptr);
    }
    if (SUCCEEDED(hr) && SUCCEEDED(device.As(&multithread))) multithread->SetMultithreadProtected(TRUE);
    if (SUCCEEDED(hr)) hr = MFCreateDXGIDeviceManager(&token, &manager);
    if (SUCCEEDED(hr)) hr = manager->ResetDevice(device.Get(), token);
    if (SUCCEEDED(hr)) hr = MFCreateAttributes(&attributes, 3);
    if (SUCCEEDED(hr)) hr = attributes->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, manager.Get());
    if (SUCCEEDED(hr)) hr = attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    if (SUCCEEDED(hr)) hr = attributes->SetUINT32(MF_LOW_LATENCY, TRUE);
    const double deviceMs = elapsed_ms(begin);
    if (SUCCEEDED(hr)) {
        stage = "open";
        hr = MFCreateSourceReaderFromURL(path, attributes.Get(), &reader);
    }
    if (SUCCEEDED(hr)) {
        stage = "video selection";
        hr = reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
        if (SUCCEEDED(hr)) hr = reader->SetStreamSelection(videoStream, TRUE);
    }
    if (SUCCEEDED(hr)) {
        stage = "NV12";
        ComPtr<IMFMediaType> native;
        if (SUCCEEDED(reader->GetNativeMediaType(videoStream, 0, &native))) {
            std::printf("transfer=%lu matrix=%lu range=%lu\n",
                MFGetAttributeUINT32(native.Get(), MF_MT_TRANSFER_FUNCTION, 0),
                MFGetAttributeUINT32(native.Get(), MF_MT_YUV_MATRIX, 0),
                MFGetAttributeUINT32(native.Get(), MF_MT_VIDEO_NOMINAL_RANGE, 0));
        }
        hr = MFCreateMediaType(&output);
        if (SUCCEEDED(hr)) hr = output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        if (SUCCEEDED(hr)) hr = output->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        if (SUCCEEDED(hr)) hr = reader->SetCurrentMediaType(videoStream, nullptr, output.Get());
    }
    PreviewDot dot;
    if (SUCCEEDED(hr) && display) {
        stage = "preview surface";
        hr = dot.open(*device.Get(), *reader.Get());
    }
    if (SUCCEEDED(hr)) {
        stage = "read";
        std::printf("device_ms=%.1f ready_ms=%.1f\n", deviceMs, elapsed_ms(begin));
        for (const LONGLONG ticks : {103000000LL, 653000000LL, 1103000000LL}) {
            hr = first_frame(*reader.Get(), ticks, false, display ? &dot : nullptr);
            if (SUCCEEDED(hr)) hr = first_frame(*reader.Get(), ticks, true, nullptr);
            if (FAILED(hr)) break;
        }
    }
    if (FAILED(hr)) std::fprintf(stderr, "%s failed: 0x%08lx\n", stage, hr);
    return FAILED(hr) ? 1 : 0;
}

}

int wmain(int argc, wchar_t** argv) {
    if (argc != 2 && (argc != 3 || std::wcscmp(argv[2], L"--display"))) {
        std::fputs("Usage: FW3FrameProbe <local video of at least 111 seconds> [--display]\n", stderr);
        return 2;
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 2;
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const int result = probe(argv[1], argc == 3);
    CoUninitialize();
    return result;
}
