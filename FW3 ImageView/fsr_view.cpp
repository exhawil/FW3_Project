#include "fsr_view.hpp"
#include <dxgi.h>
#include <bit>
#include "fw3_EASU.hpp"
#include "fw3_RCAS.hpp"

namespace imageview {
namespace {
struct Parameters {
    float crop[4];
    UINT output[2], input[2];
    UINT alpha, padding[3]{};
};
static_assert(sizeof(Parameters) == 48);
}

bool FsrView::initialize(ID3D11Device* device) {
    device->GetImmediateContext(&context);
    D3D11_BUFFER_DESC buffer{};
    buffer.ByteWidth = sizeof(Parameters);
    buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SAMPLER_DESC options{};
    options.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    options.AddressU = options.AddressV = options.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    options.MaxAnisotropy = 1;
    options.ComparisonFunc = D3D11_COMPARISON_NEVER;
    options.MaxLOD = D3D11_FLOAT32_MAX;
    return SUCCEEDED(device->CreateComputeShader(fw3EASU, sizeof(fw3EASU), nullptr, &easu)) &&
           SUCCEEDED(device->CreateComputeShader(fw3RCAS, sizeof(fw3RCAS), nullptr, &rcas)) &&
           SUCCEEDED(device->CreateBuffer(&buffer, nullptr, &constants)) &&
           SUCCEEDED(device->CreateSamplerState(&options, &sampler));
}

bool FsrView::allocate(ID3D11Device* device, SIZE size) {
    Ptr<ID3D11Texture2D> temporary, final;
    Ptr<ID3D11ShaderResourceView> newIntermediateInput;
    Ptr<ID3D11UnorderedAccessView> newIntermediateOutput, newOutput;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(size.cx);
    desc.Height = static_cast<UINT>(size.cy);
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, &temporary)) ||
        FAILED(device->CreateTexture2D(&desc, nullptr, &final)) ||
        FAILED(device->CreateShaderResourceView(temporary.Get(), nullptr, &newIntermediateInput)) ||
        FAILED(device->CreateUnorderedAccessView(temporary.Get(), nullptr, &newIntermediateOutput)) ||
        FAILED(device->CreateUnorderedAccessView(final.Get(), nullptr, &newOutput))) return false;
    intermediateInput = std::move(newIntermediateInput);
    intermediateOutput = std::move(newIntermediateOutput);
    output = std::move(newOutput);
    outputTexture = std::move(final);
    result.Reset();
    outputSize = size;
    return true;
}

void FsrView::dispatch(ID3D11ComputeShader* shader, ID3D11ShaderResourceView* source,
                       ID3D11UnorderedAccessView* dest) {
    context->CSSetShader(shader, nullptr, 0);
    context->CSSetShaderResources(0, 1, &source);
    context->CSSetUnorderedAccessViews(0, 1, &dest, nullptr);
    context->Dispatch(static_cast<UINT>(outputSize.cx + 7) / 8, static_cast<UINT>(outputSize.cy + 7) / 8, 1);
    ID3D11ShaderResourceView* noInput = nullptr;
    ID3D11UnorderedAccessView* noOutput = nullptr;
    context->CSSetShaderResources(0, 1, &noInput);
    context->CSSetUnorderedAccessViews(0, 1, &noOutput, nullptr);
}

ID3D11Texture2D* FsrView::upscale_texture(ID3D11Device* device, const std::shared_ptr<Image>& image,
                                        DrawRegion region) {
    if (!initialized) {
        initialized = true;
        available = initialize(device);
    }
    if (!available) return nullptr;
    const auto width = std::lround(region.right) - std::lround(region.left);
    const auto height = std::lround(region.bottom) - std::lround(region.top);
    if (width <= 0 || height <= 0 || width > 8192 || height > 8192 ||
        uint64_t(width) * height > 33554432) return nullptr;
    if (validResult && last == region && uploaded.lock() == image) return outputTexture.Get();
    validResult = false;

    if (!input || uploaded.lock() != image) {
        DIBSECTION dib{};
        if (GetObjectW(image->bitmap, sizeof(dib), &dib) != sizeof(dib) || !dib.dsBm.bmBits) return nullptr;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(image->width);
        desc.Height = static_cast<UINT>(image->height);
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA pixels{dib.dsBm.bmBits, static_cast<UINT>(dib.dsBm.bmWidthBytes), 0};
        Ptr<ID3D11Texture2D> texture;
        if (FAILED(device->CreateTexture2D(&desc, &pixels, &texture)) ||
            FAILED(device->CreateShaderResourceView(texture.Get(), nullptr, &input))) return nullptr;
        uploaded = image;
    }
    if ((outputSize.cx != width || outputSize.cy != height) && !allocate(device, {width, height}))
        return nullptr;
    const Parameters values{{float(region.sourceLeft), float(region.sourceTop),
        float(region.sourceRight - region.sourceLeft), float(region.sourceBottom - region.sourceTop)},
        {static_cast<UINT>(width), static_cast<UINT>(height)},
        {static_cast<UINT>(image->width), static_cast<UINT>(image->height)}, image->alpha ? 1u : 0u};
    context->UpdateSubresource(constants.Get(), 0, nullptr, &values, 0, 0);
    auto* constant = constants.Get();
    auto* edge = sampler.Get();
    context->CSSetConstantBuffers(0, 1, &constant);
    context->CSSetSamplers(0, 1, &edge);
    dispatch(easu.Get(), input.Get(), intermediateOutput.Get());
    dispatch(rcas.Get(), intermediateInput.Get(), output.Get());
    context->CSSetShader(nullptr, nullptr, 0);
    last = region;
    validResult = true;
    return outputTexture.Get();
}

ID2D1Bitmap1* FsrView::upscale(ID3D11Device* device, ID2D1DeviceContext* target,
                              const std::shared_ptr<Image>& image, DrawRegion region) {
    auto* texture = upscale_texture(device, image, region);
    if (!texture) return nullptr;
    if (!result) {
        Ptr<IDXGISurface> surface;
        const auto properties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_R8G8B8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
        if (FAILED(texture->QueryInterface(IID_PPV_ARGS(&surface))) ||
            FAILED(target->CreateBitmapFromDxgiSurface(surface.Get(), &properties, &result))) return nullptr;
    }
    return result.Get();
}

void FsrView::release_image() noexcept {
    input.Reset();
    uploaded.reset();
    intermediateInput.Reset();
    intermediateOutput.Reset();
    output.Reset();
    outputTexture.Reset();
    result.Reset();
    outputSize = {};
    validResult = false;
}

std::shared_ptr<Image> upscale_fsr_image(const std::shared_ptr<Image>& source, SIZE size) {
    using Microsoft::WRL::ComPtr;
    constexpr Error unavailable{L"AMD FSR 1을 실행할 수 없습니다. Direct3D 11 지원과 이미지 크기를 확인하세요."};
    if (source->width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        source->height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) throw unavailable;
    struct Library {
        HMODULE module = LoadLibraryExW(L"d3d11.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        ~Library() { if (module) FreeLibrary(module); }
    } library;
    if (!library.module) throw unavailable;
    const auto create = std::bit_cast<decltype(&D3D11CreateDevice)>(GetProcAddress(library.module, "D3D11CreateDevice"));
    if (!create) throw unavailable;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    constexpr auto flags = D3D11_CREATE_DEVICE_SINGLETHREADED;
    if (FAILED(create(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION,
                      &device, nullptr, &context)) &&
        FAILED(create(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION,
                      &device, nullptr, &context))) throw unavailable;

    BYTE* pixels = nullptr;
    auto image = make_image_bitmap(size, true, pixels, true);
    FsrView fsr;
    ComPtr<ID3D11Texture2D> staging;
    D3D11_TEXTURE2D_DESC staged{};
    constexpr LONG tileSize = 2048;
    const double horizontal = double(source->width) / size.cx, vertical = double(source->height) / size.cy;
    for (LONG y = 0; y < size.cy; y += tileSize) {
        for (LONG x = 0; x < size.cx; x += tileSize) {
            const auto right = std::min(x + tileSize, size.cx), bottom = std::min(y + tileSize, size.cy);
            // RCAS reads its immediate neighbours. Include a one-pixel halo across output tiles.
            const auto leftHalo = std::max(0L, x - 1), topHalo = std::max(0L, y - 1);
            const auto rightHalo = std::min(right + 1, size.cx), bottomHalo = std::min(bottom + 1, size.cy);
            const DrawRegion region{0, 0, double(rightHalo - leftHalo), double(bottomHalo - topHalo),
                                    leftHalo * horizontal, topHalo * vertical,
                                    rightHalo * horizontal, bottomHalo * vertical};
            auto* texture = fsr.upscale_texture(device.Get(), source, region);
            if (!texture) throw unavailable;
            D3D11_TEXTURE2D_DESC desc{};
            texture->GetDesc(&desc);
            if (!staging || staged.Width != desc.Width || staged.Height != desc.Height) {
                desc.Usage = D3D11_USAGE_STAGING;
                desc.BindFlags = 0;
                desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                if (FAILED(device->CreateTexture2D(&desc, nullptr, staging.ReleaseAndGetAddressOf()))) throw unavailable;
                staged = desc;
            }
            context->CopyResource(staging.Get(), texture);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) throw unavailable;
            for (auto row = y; row < bottom; ++row) {
                auto* dst = pixels + (size_t(row) * size.cx + x) * 4;
                auto* src = static_cast<const BYTE*>(mapped.pData) +
                    size_t(row - topHalo) * mapped.RowPitch + (x - leftHalo) * 4;
                for (auto col = x; col < right; ++col, dst += 4, src += 4) {
                    dst[0] = src[2];
                    dst[1] = src[1];
                    dst[2] = src[0];
                    dst[3] = src[3];
                }
            }
            context->Unmap(staging.Get(), 0);
        }
    }
    return image;
}
}
