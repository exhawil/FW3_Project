#include "remote_capture.hpp"
#include "wait_stop.hpp"

#include <d3d11.h>
#include <dxgi1_3.h>
#include <roapi.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <wrl/client.h>

#include <atomic>
#include <chrono>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace fw3::transfer::remote {
namespace {

using Microsoft::WRL::ComPtr;
using namespace winrt::Windows::Graphics::Capture;
using winrt::Windows::Graphics::DirectX::DirectXPixelFormat;
using winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice;
using ::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess;

void check(HRESULT result, const char* message) {
    if (FAILED(result)) throw std::runtime_error(message);
}

struct Apartment {
    HRESULT status;
    Apartment() : status(initialize()) {
        if (status != RPC_E_CHANGED_MODE) check(status, "Cannot initialize Windows graphics capture");
    }
    ~Apartment() { if (SUCCEEDED(status)) RoUninitialize(); }

    static HRESULT initialize() {
        // Keep the MTA available between captures on the host listener thread.
        struct MtaUsage {
            CO_MTA_USAGE_COOKIE cookie{};
            MtaUsage() { check(CoIncrementMTAUsage(&cookie), "Cannot keep the graphics capture runtime available"); }
            ~MtaUsage() { CoDecrementMTAUsage(cookie); }
        };
        static const MtaUsage usage;
        return RoInitialize(RO_INIT_MULTITHREADED);
    }
};

struct FrameSignal {
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::atomic<bool> closed{};
    FrameSignal() {
        if (!event) throw std::runtime_error("Cannot allocate screen capture event");
    }
    ~FrameSignal() { CloseHandle(event); }
};

template<class Object>
void close_capture(Object& object) noexcept {
    if (object) {
        try { object.Close(); } catch (const winrt::hresult_error&) {}
    }
}

struct CaptureFrame {
    Direct3D11CaptureFrame value;

    ~CaptureFrame() { close_capture(value); }

    void replace(Direct3D11CaptureFrame next) {
        if (auto previous = std::exchange(value, std::move(next))) previous.Close();
    }

    DesktopCapture::FrameLease lease() {
        return {winrt::detach_abi(value), [](void* frame) noexcept {
            Direct3D11CaptureFrame owned{frame, winrt::take_ownership_from_abi};
            close_capture(owned);
        }};
    }
};

// NVENC can retain two captures while a snapshot is pinned for an idle keyframe.
constexpr int capturePoolSize = 4;

DEVMODEW active_display_mode(HMONITOR monitor) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (!GetMonitorInfoW(monitor, &info) || !EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode))
        throw std::runtime_error("Cannot read the display's active pixel dimensions");
    return mode;
}

} // namespace

DisplaySize active_display_size(HMONITOR monitor) {
    const auto mode = active_display_mode(monitor);
    return {mode.dmPelsWidth, mode.dmPelsHeight};
}

struct DesktopCapture::State {
    Apartment apartment;
    ComPtr<ID3D11Device> device;
    IDirect3DDevice captureDevice{nullptr};
    GraphicsCaptureItem item{nullptr};
    Direct3D11CaptureFramePool pool{nullptr};
    GraphicsCaptureSession capture{nullptr};
    GraphicsCaptureItem::Closed_revoker closed;
    Direct3D11CaptureFramePool::FrameArrived_revoker arrived;
    std::shared_ptr<FrameSignal> signal = std::make_shared<FrameSignal>();
    DisplaySize size;
    winrt::com_ptr<ID3D11Texture2D> latest;
    FrameLease latestLease;
    bool followsWindow{};
    winrt::Windows::Foundation::TimeSpan interval{}, nextFrame{};

    ~State() {
        arrived.revoke();
        closed.revoke();
        latest = nullptr;
        latestLease.reset();
        close_capture(capture);
        close_capture(pool);
    }
};

void create_video_device(ID3D11Device** device) {
    ComPtr<IDXGIFactory1> factory;
    check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "Cannot enumerate DXGI display adapters");
    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> adapter;
        const auto status = factory->EnumAdapters1(index, &adapter);
        if (status == DXGI_ERROR_NOT_FOUND) break;
        check(status, "Cannot enumerate DXGI display adapter");
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && desc.VendorId == 0x10de &&
            SUCCEEDED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, device, nullptr, nullptr)))
            return;
    }
    throw std::runtime_error("No NVIDIA GPU is available for remote video");
}

DesktopCapture::DesktopCapture(HMONITOR monitor, unsigned maxFramesPerSecond, ID3D11Device* device)
    : DesktopCapture(monitor, nullptr, maxFramesPerSecond, device) {}

DesktopCapture::DesktopCapture(HWND window, unsigned maxFramesPerSecond, ID3D11Device* device)
    : DesktopCapture(nullptr, window, maxFramesPerSecond, device) {}

DesktopCapture::DesktopCapture(HMONITOR monitor, HWND window, unsigned maxFramesPerSecond, ID3D11Device* device)
try : state_(std::make_unique<State>()) {
    auto& state = *state_;
    state.followsWindow = window != nullptr;
    if (maxFramesPerSecond)
        state.interval = std::chrono::duration_cast<decltype(state.interval)>(std::chrono::seconds(1)) / maxFramesPerSecond;
    if (!window) {
        const auto mode = active_display_mode(monitor);
        state.size = {mode.dmPelsWidth, mode.dmPelsHeight};
        // A display already running at the stream rate supplies its own cadence.
        if ((mode.dmFields & DM_DISPLAYFREQUENCY) && mode.dmDisplayFrequency > 1 &&
            mode.dmDisplayFrequency <= maxFramesPerSecond)
            state.interval = {};
    }
    if (!GraphicsCaptureSession::IsSupported()) throw std::runtime_error("Windows screen capture is unavailable");
    const auto interop = winrt::get_activation_factory<GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    if (window) {
        const auto result = interop->CreateForWindow(window, winrt::guid_of<GraphicsCaptureItem>(),
                                                     winrt::put_abi(state.item));
        if (result == E_HANDLE || result == HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE) ||
            (FAILED(result) && !IsWindow(window))) throw WindowCaptureUnavailable{};
        winrt::check_hresult(result);
    } else {
        winrt::check_hresult(interop->CreateForMonitor(monitor, winrt::guid_of<GraphicsCaptureItem>(),
                                                       winrt::put_abi(state.item)));
    }
    const auto size = state.item.Size();
    if (window) {
        if (size.Width < 1 || size.Height < 1) throw WindowCaptureUnavailable{};
        state.size = {static_cast<std::uint32_t>(size.Width), static_cast<std::uint32_t>(size.Height)};
    } else if (size.Width != static_cast<int>(state.size.width) || size.Height != static_cast<int>(state.size.height))
        throw std::runtime_error("Windows capture size does not match the active display");
    if (device) state.device = device;
    else create_video_device(state.device.GetAddressOf());
    ComPtr<IDXGIDevice> dxgi;
    check(state.device.As(&dxgi), "Cannot obtain the capture GPU interface");
    winrt::com_ptr<::IInspectable> directX;
    winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(), directX.put()));
    state.captureDevice = directX.as<IDirect3DDevice>();
    state.pool = Direct3D11CaptureFramePool::CreateFreeThreaded(state.captureDevice,
                     DirectXPixelFormat::B8G8R8A8UIntNormalized, capturePoolSize, size);
    state.capture = state.pool.CreateCaptureSession(state.item);
    state.closed = state.item.Closed(winrt::auto_revoke, [signal = state.signal](auto&&, auto&&) {
        signal->closed.store(true);
        SetEvent(signal->event);
    });
    state.arrived = state.pool.FrameArrived(winrt::auto_revoke, [signal = state.signal](auto&&, auto&&) {
        SetEvent(signal->event);
    });
    // The viewer already renders its own pointer with local latency.
    try { state.capture.IsCursorCaptureEnabled(false); } catch (const winrt::hresult_no_interface&) {}
    if (maxFramesPerSecond) {
        // Capture timestamps already pace the encoder. Avoid applying a second 60 Hz gate in Windows.
        try { state.capture.MinUpdateInterval(std::chrono::milliseconds(4)); }
        catch (const winrt::hresult_error&) {}
    }
    state.capture.StartCapture();
} catch (const winrt::hresult_error& error) {
    throw std::system_error(error.code().value, std::system_category(), "Cannot start Windows graphics capture");
}

DesktopCapture::~DesktopCapture() = default;

ID3D11Device& DesktopCapture::device() const { return *state_->device.Get(); }
DisplaySize DesktopCapture::size() const { return state_->size; }
bool DesktopCapture::closed() const noexcept { return state_->signal->closed.load(); }

void DesktopCapture::read_latest(const FrameConsumer& consume) const {
    if (state_->latest && !state_->signal->closed)
        consume(*state_->latest.get(), std::chrono::steady_clock::now(), state_->latestLease);
}

bool DesktopCapture::read_frame(std::uint32_t timeoutMs, const FrameConsumer& consume, const StopEvent& cancelled,
                                HANDLE encoderReady, HANDLE videoFeedback, bool allowResize, bool retainLatest) try {
    auto& state = *state_;
    HANDLE events[4]{};
    DWORD count{};
    if (cancelled) events[count++] = cancelled.get();
    if (encoderReady) events[count++] = encoderReady;
    if (videoFeedback) events[count++] = videoFeedback;
    events[count++] = state.signal->event;
    const auto ready = WaitForMultipleObjects(count, events, FALSE, timeoutMs);
    if (ready < WAIT_OBJECT_0 + count - 1) return false;
    if (state.signal->closed) throw std::runtime_error("The controlled display was disconnected");
    if (ready == WAIT_TIMEOUT) return false;
    if (ready != WAIT_OBJECT_0 + count - 1) throw std::runtime_error("Cannot wait for the controlled display");
    CaptureFrame frame{state.pool.TryGetNextFrame()};
    if (!frame.value) return false;
    for (int index = 1; index < capturePoolSize; ++index) {
        auto newer = state.pool.TryGetNextFrame();
        if (!newer) break;
        frame.replace(std::move(newer));
    }
    const auto timestamp = frame.value.SystemRelativeTime();
    if (state.interval.count()) {
        // Match capture timestamps to the stream cadence. A small tolerance prevents a
        // 59.94 Hz source or capture jitter from dropping every other 60 Hz frame.
        constexpr auto tolerance = std::chrono::microseconds(750);
        if (timestamp + tolerance < state.nextFrame) return false;
        if (timestamp > state.nextFrame + state.interval) state.nextFrame = timestamp;
        state.nextFrame += state.interval;
    }
    const auto size = frame.value.ContentSize();
    if (size.Width != static_cast<int>(state.size.width) || size.Height != static_cast<int>(state.size.height)) {
        if (state.followsWindow) {
            if (!allowResize || size.Width < 1 || size.Height < 1) return false;
            state.latest = nullptr;
            state.latestLease.reset();
            frame.replace(nullptr);
            state.pool.Recreate(state.captureDevice, DirectXPixelFormat::B8G8R8A8UIntNormalized, capturePoolSize, size);
            state.size = {static_cast<std::uint32_t>(size.Width), static_cast<std::uint32_t>(size.Height)};
            return false;
        }
        throw std::runtime_error("The controlled display resolution changed");
    }
    winrt::com_ptr<ID3D11Texture2D> texture;
    winrt::check_hresult(frame.value.Surface().as<IDirect3DDxgiInterfaceAccess>()->GetInterface(
        __uuidof(ID3D11Texture2D), texture.put_void()));
    // The frame time and MSVC's steady clock both use the Windows QPC epoch.
    using Clock = std::chrono::steady_clock;
    const auto captured = Clock::time_point(std::chrono::duration_cast<Clock::duration>(timestamp));
    auto lease = frame.lease();
    if (retainLatest) {
        state.latest = texture;
        state.latestLease = lease;
    }
    consume(*texture.get(), captured, std::move(lease));
    return true;
} catch (const winrt::hresult_error& error) {
    throw std::system_error(error.code().value, std::system_category(), "Cannot read the controlled display");
}

} // namespace fw3::transfer::remote
