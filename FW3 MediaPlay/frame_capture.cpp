#include "frame_capture.hpp"
#include "Fw3Data.hpp"

#include <d3d11.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <wincodec.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <chrono>

namespace fw3::media {
namespace {

using namespace winrt::Windows::Graphics::Capture;
using namespace winrt::Windows::Graphics::DirectX;

std::filesystem::path frames_folder() {
    auto path = data::directory(L"FW3 MediaPlay");
    if (!path.empty()) path /= L"Captures";
    return path;
}

bool frame_bounds(HWND owner, HWND video, RECT& crop, SIZE& size) noexcept {
    RECT window{}, picture{};
    if (IsIconic(owner) || !IsWindowVisible(video) || !GetWindowRect(video, &picture) ||
        FAILED(DwmGetWindowAttribute(owner, DWMWA_EXTENDED_FRAME_BOUNDS, &window, sizeof(window)))) return false;
    size = {window.right - window.left, window.bottom - window.top};
    crop = picture;
    OffsetRect(&crop, -window.left, -window.top);
    return !IsRectEmpty(&crop) && crop.left >= 0 && crop.top >= 0 &&
           crop.right <= size.cx && crop.bottom <= size.cy;
}

void write_png(const std::filesystem::path& file, UINT width, UINT height,
               const D3D11_MAPPED_SUBRESOURCE& pixels, std::stop_token stop) {
    const auto folder = file.parent_path();
    std::filesystem::create_directories(folder);
    auto temporary = file;
    temporary += L".tmp";
    try {
        {
            auto factory = winrt::create_instance<IWICImagingFactory>(CLSID_WICImagingFactory);
            winrt::com_ptr<IWICStream> stream;
            winrt::check_hresult(factory->CreateStream(stream.put()));
            winrt::check_hresult(stream->InitializeFromFilename(temporary.c_str(), GENERIC_WRITE));
            winrt::com_ptr<IWICBitmapEncoder> encoder;
            winrt::check_hresult(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put()));
            winrt::check_hresult(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache));
            winrt::com_ptr<IWICBitmapFrameEncode> frame;
            winrt::check_hresult(encoder->CreateNewFrame(frame.put(), nullptr));
            winrt::check_hresult(frame->Initialize(nullptr));
            winrt::check_hresult(frame->SetSize(width, height));
            auto format = GUID_WICPixelFormat32bppBGRA;
            winrt::check_hresult(frame->SetPixelFormat(&format));
            if (format != GUID_WICPixelFormat32bppBGRA || pixels.RowPitch > UINT_MAX / height)
                winrt::throw_hresult(E_INVALIDARG);
            winrt::check_hresult(frame->WritePixels(height, pixels.RowPitch, pixels.RowPitch * height,
                                                   static_cast<BYTE*>(pixels.pData)));
            winrt::check_hresult(frame->Commit());
            winrt::check_hresult(encoder->Commit());
        }
        if (!stop.stop_requested() && MoveFileExW(temporary.c_str(), file.c_str(), 0)) return;
        if (!stop.stop_requested()) winrt::throw_last_error();
    } catch (...) {
        DeleteFileW(temporary.c_str());
        throw;
    }
    DeleteFileW(temporary.c_str());
}

bool capture_frame(HWND owner, HWND video, RECT crop, SIZE size, std::stop_token stop) {
    if (!GraphicsCaptureSession::IsSupported()) return false;
    const auto interop = winrt::get_activation_factory<GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    GraphicsCaptureItem item{nullptr};
    winrt::check_hresult(interop->CreateForWindow(owner, winrt::guid_of<IGraphicsCaptureItem>(),
                                                 winrt::put_abi(item)));
    const auto itemSize = item.Size();
    if (itemSize.Width != size.cx || itemSize.Height != size.cy) return false;

    winrt::com_ptr<ID3D11Device> device;
    winrt::com_ptr<ID3D11DeviceContext> context;
    winrt::check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr, 0, D3D11_SDK_VERSION, device.put(), nullptr, context.put()));
    const auto dxgi = device.as<IDXGIDevice>();
    winrt::com_ptr<::IInspectable> bridged;
    winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(), bridged.put()));
    const auto frameDevice = bridged.as<Direct3D11::IDirect3DDevice>();
    auto pool = Direct3D11CaptureFramePool::CreateFreeThreaded(frameDevice, DirectXPixelFormat::B8G8R8A8UIntNormalized,
                                                             1, itemSize);
    auto session = pool.CreateCaptureSession(item);
    try { session.IsCursorCaptureEnabled(false); } catch (const winrt::hresult_error&) {}
    session.StartCapture();

    Direct3D11CaptureFrame frame{nullptr};
    using namespace std::chrono_literals;
    const auto deadline = std::chrono::steady_clock::now() + 750ms;
    while (!stop.stop_requested() && std::chrono::steady_clock::now() < deadline) {
        frame = pool.TryGetNextFrame();
        if (frame) break;
        std::this_thread::sleep_for(8ms);
    }
    RECT latest{};
    SIZE latestSize{};
    if (!frame || stop.stop_requested() || !frame_bounds(owner, video, latest, latestSize) ||
        !EqualRect(&crop, &latest) || latestSize.cx != size.cx || latestSize.cy != size.cy ||
        frame.ContentSize().Width != size.cx || frame.ContentSize().Height != size.cy) return false;

    const auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
    winrt::com_ptr<ID3D11Texture2D> source;
    winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(source.put())));
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(crop.right - crop.left);
    desc.Height = static_cast<UINT>(crop.bottom - crop.top);
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    winrt::com_ptr<ID3D11Texture2D> staging;
    winrt::check_hresult(device->CreateTexture2D(&desc, nullptr, staging.put()));
    const D3D11_BOX box{static_cast<UINT>(crop.left), static_cast<UINT>(crop.top), 0,
                        static_cast<UINT>(crop.right), static_cast<UINT>(crop.bottom), 1};
    context->CopySubresourceRegion(staging.get(), 0, 0, 0, 0, source.get(), 0, &box);
    frame.Close();
    session.Close();
    pool.Close();

    const auto folder = frames_folder();
    if (stop.stop_requested() || folder.empty()) return false;
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t name[80]{};
    swprintf_s(name, L"Frame-%04u%02u%02u-%02u%02u%02u-%03u-%lu.png", now.wYear, now.wMonth,
               now.wDay, now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, GetCurrentProcessId());
    D3D11_MAPPED_SUBRESOURCE pixels{};
    winrt::check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &pixels));
    try {
        write_png(folder / name, desc.Width, desc.Height, pixels, stop);
    } catch (...) {
        context->Unmap(staging.get(), 0);
        throw;
    }
    context->Unmap(staging.get(), 0);
    return !stop.stop_requested();
}

}

bool FrameCapture::start(HWND owner, HWND video) noexcept {
    if (busy_.exchange(true)) return true;
    RECT crop{};
    SIZE size{};
    if (!frame_bounds(owner, video, crop, size)) {
        busy_.store(false);
        return false;
    }
    try {
        worker_ = std::jthread([this, owner, video, crop, size](std::stop_token stop) {
            bool saved = false;
            try {
                winrt::init_apartment();
                try { saved = capture_frame(owner, video, crop, size, stop); } catch (...) {}
                winrt::uninit_apartment();
            } catch (...) {}
            busy_.store(false);
            if (!stop.stop_requested()) PostMessageW(owner, frame_capture_ready, saved, 0);
        });
        return true;
    } catch (...) {
        busy_.store(false);
        return false;
    }
}

void open_frames_folder(HWND owner) {
    try {
        const auto folder = frames_folder();
        if (!folder.empty()) {
            std::filesystem::create_directories(folder);
            const auto result = ShellExecuteW(owner, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(result) > 32) return;
        }
    } catch (...) {}
    MessageBoxW(owner, L"캡처 폴더를 열 수 없습니다.", L"FW3 MediaPlay", MB_OK | MB_ICONWARNING);
}

}
