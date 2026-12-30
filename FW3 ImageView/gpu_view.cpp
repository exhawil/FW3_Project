#include "gpu_view.hpp"
#include "fsr_view.hpp"
#include <d2d1_1.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <bit>

namespace imageview {
using Microsoft::WRL::ComPtr;

namespace {
struct Library {
    HMODULE handle;
    explicit Library(const wchar_t* name) : handle(LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {}
    ~Library() { if (handle) FreeLibrary(handle); }
    template<class T> T proc(const char* name) const {
        return handle ? std::bit_cast<T>(GetProcAddress(handle, name)) : nullptr;
    }
};
constexpr auto format = DXGI_FORMAT_B8G8R8A8_UNORM;
using CreateFactory = HRESULT (WINAPI*)(D2D1_FACTORY_TYPE, REFIID, const D2D1_FACTORY_OPTIONS*, void**);
}

struct GpuView::State {
    Library d3d{L"d3d11.dll"}, d2d{L"d2d1.dll"};
    ComPtr<ID3D11Device> d3dDevice;
    ComPtr<ID2D1DeviceContext> context;
    ComPtr<IDXGISwapChain1> swap;
    ComPtr<ID2D1Bitmap1> target, bitmap;
    ComPtr<ID2D1SolidColorBrush> matte;
    std::weak_ptr<Image> uploaded;
    FsrView fsr;
    SIZE size{};

    bool create_device() {
        const auto createDevice = d3d.proc<decltype(&D3D11CreateDevice)>("D3D11CreateDevice");
        if (!createDevice) return false;
        constexpr auto flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        auto result = createDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
            nullptr, 0, D3D11_SDK_VERSION, &d3dDevice, nullptr, nullptr);
        if (FAILED(result))
            result = createDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
                nullptr, 0, D3D11_SDK_VERSION, &d3dDevice, nullptr, nullptr);
        return SUCCEEDED(result);
    }

    bool initialize(HWND window, SIZE dimensions) {
        const auto createFactory = d2d.proc<CreateFactory>("D2D1CreateFactory");
        if (!createFactory) return false;
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> dxgiFactory;
        if (FAILED(d3dDevice.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) ||
            FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory)))) return false;
        ComPtr<ID2D1Factory1> factory;
        ComPtr<ID2D1Device> device;
        if (FAILED(createFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1),
                nullptr, reinterpret_cast<void**>(factory.GetAddressOf()))) ||
            FAILED(factory->CreateDevice(dxgi.Get(), &device)) ||
            FAILED(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &context))) return false;
        context->SetDpi(96, 96);
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = static_cast<UINT>(dimensions.cx);
        desc.Height = static_cast<UINT>(dimensions.cy);
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        if (FAILED(dxgiFactory->CreateSwapChainForHwnd(d3dDevice.Get(), window, &desc, nullptr, nullptr, &swap)))
            return false;
        dxgiFactory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);
        ComPtr<IDXGIDevice1> device1;
        if (SUCCEEDED(dxgi.As(&device1))) device1->SetMaximumFrameLatency(1);
        return bind(dimensions);
    }

    bool bind(SIZE dimensions) {
        ComPtr<IDXGISurface> surface;
        if (FAILED(swap->GetBuffer(0, IID_PPV_ARGS(&surface)))) return false;
        const auto properties = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(format, D2D1_ALPHA_MODE_IGNORE), 96, 96);
        if (FAILED(context->CreateBitmapFromDxgiSurface(surface.Get(), &properties, &target))) return false;
        context->SetTarget(target.Get());
        size = dimensions;
        return true;
    }
    bool resize(SIZE dimensions) {
        if (dimensions.cx == size.cx && dimensions.cy == size.cy) return true;
        context->SetTarget(nullptr);
        target.Reset();
        return SUCCEEDED(swap->ResizeBuffers(0, static_cast<UINT>(dimensions.cx),
            static_cast<UINT>(dimensions.cy), DXGI_FORMAT_UNKNOWN, 0)) && bind(dimensions);
    }
    bool draw(const std::shared_ptr<Image>& image, DrawRegion region, ViewTransform transform, Filter filter, COLORREF canvas, COLORREF background) {
        ID2D1Bitmap1* upscaled = nullptr;
        if (filter == Filter::fsr) {
            if (region.visible() && region.right - region.left > region.sourceRight - region.sourceLeft + 0.5 &&
                region.bottom - region.top > region.sourceBottom - region.sourceTop + 0.5)
                upscaled = fsr.upscale(d3dDevice.Get(), context.Get(), image, region);
            filter = Filter::cubic;
        }
        if (!upscaled && (uploaded.lock() != image || !bitmap)) {
            DIBSECTION dib{};
            if (GetObjectW(image->bitmap, sizeof(dib), &dib) != sizeof(dib) || !dib.dsBm.bmBits) return false;
            const auto properties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
                D2D1::PixelFormat(format, image->alpha ? D2D1_ALPHA_MODE_PREMULTIPLIED : D2D1_ALPHA_MODE_IGNORE),
                96, 96);
            if (FAILED(context->CreateBitmap(D2D1::SizeU(image->width, image->height), dib.dsBm.bmBits,
                    static_cast<UINT>(dib.dsBm.bmWidthBytes), &properties, &bitmap))) return false;
            uploaded = image;
        }
        constexpr D2D1_INTERPOLATION_MODE methods[] = {D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR,
            D2D1_INTERPOLATION_MODE_LINEAR, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC};
        const auto color = [](COLORREF c) {
            return D2D1::ColorF(GetRValue(c) / 255.f, GetGValue(c) / 255.f, GetBValue(c) / 255.f);
        };
        const bool fillImage = region.visible() && canvas != background;
        if (fillImage) {
            if (matte) matte->SetColor(color(background));
            else if (FAILED(context->CreateSolidColorBrush(color(background), &matte))) return false;
        }
        context->BeginDraw();
        context->Clear(color(canvas));
        context->SetTransform(D2D1::Matrix3x2F(float(transform.m11), float(transform.m12), float(transform.m21),
                                             float(transform.m22), float(transform.x), float(transform.y)));
        // Use the same transform and pixel bounds as the image, including FSR rounding.
        const auto dst = upscaled
            ? D2D1::RectF(float(std::lround(region.left)), float(std::lround(region.top)),
                          float(std::lround(region.right)), float(std::lround(region.bottom)))
            : D2D1::RectF(float(region.left), float(region.top), float(region.right), float(region.bottom));
        if (fillImage) context->FillRectangle(dst, matte.Get());
        if (upscaled) {
            const auto sampling = transform.active() ? D2D1_INTERPOLATION_MODE_LINEAR : D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR;
            context->DrawBitmap(upscaled, &dst, 1.f, sampling, nullptr, nullptr);
        } else if (region.visible()) {
            const auto src = D2D1::RectF(float(region.sourceLeft), float(region.sourceTop),
                                         float(region.sourceRight), float(region.sourceBottom));
            context->DrawBitmap(bitmap.Get(), dst, 1.f, methods[static_cast<size_t>(filter)], src);
        }
        return SUCCEEDED(context->EndDraw()) && SUCCEEDED(swap->Present(0, 0));
    }
};

GpuView::GpuView() = default;
GpuView::~GpuView() = default;

// Only the free-threaded D3D device is created off the UI thread. The
// immediate context, D2D factory and HWND swap chain stay on the UI thread.
bool GpuView::prepare(HWND owner, UINT notification) {
    if (state || collect()) return true;
    if (worker.joinable() || GetTickCount64() < retryAt) return false;
    try {
        worker = std::jthread([this, owner, notification] {
            auto next = std::unique_ptr<State>(new (std::nothrow) State);
            if (next && next->create_device()) staging = std::move(next);
            completed.store(true, std::memory_order_release);
            PostMessageW(owner, notification, 0, 0);
        });
    } catch (const std::system_error&) {
        retryAt = GetTickCount64() + 1000;
    }
    return false;
}

bool GpuView::collect() {
    if (!completed.exchange(false, std::memory_order_acquire)) return false;
    worker.join();
    state = std::move(staging);
    if (!state) retryAt = GetTickCount64() + 1000;
    return state != nullptr;
}

bool GpuView::paint(HWND output, SIZE size, const std::shared_ptr<Image>& image,
                    DrawRegion region, ViewTransform transform, Filter filter, COLORREF canvas, COLORREF background) {
    if (size.cx <= 0 || size.cy <= 0 || GetTickCount64() < retryAt) return false;
    if (!state) return false;
    if (!state->swap && !state->initialize(output, size)) state.reset();
    if (state && state->resize(size) && state->draw(image, region, transform, filter, canvas, background)) return true;
    state.reset();
    retryAt = GetTickCount64() + 1000;
    return false;
}
void GpuView::release_image() noexcept {
    if (state) {
        state->bitmap.Reset();
        state->uploaded.reset();
        state->fsr.release_image();
    }
}
void GpuView::release() noexcept { state.reset(); }
}
