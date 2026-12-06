#include "clock_renderer.hpp"
#include "clock_art.hpp"
#include "clock_pixel.h"
#include "clock_vertex.h"

#include <algorithm>
#include <vector>
#include <cmath>

using Microsoft::WRL::ComPtr;

namespace {
struct Params {
    float relativeWidth, relativeHeight, phase;
    UINT flags;
    ClockTime before, after;
    ClockDate date;
};
static_assert(sizeof(Params) == 48);

HRESULT make_digits(ID3D11Device& device, ID3D11ShaderResourceView** view) {
    using namespace Gdiplus;
    constexpr int cell = 180, width = cell * 20, height = 288;
    if (!clock_art_ready()) return E_FAIL;
    Bitmap atlas(width, height, PixelFormat32bppARGB);
    {
        Graphics drawing(&atlas);
        drawing.Clear(Color(0, 0, 0, 0));
        drawing.SetSmoothingMode(SmoothingModeAntiAlias);
        for (unsigned i = 0; i < 10; ++i)
            paint_clock_digit(drawing, {cell * static_cast<float>(i), 0, cell, height}, i, Color(255, 255, 255));
        for (unsigned i = 0; i < 10; ++i)
            paint_clock_korean(drawing, {cell * static_cast<float>(i + 10), 0, cell, height}, i, Color(255, 255, 255));
        drawing.Flush(FlushIntentionSync);
    }
    BitmapData data{};
    const Rect bounds(0, 0, width, height);
    if (atlas.LockBits(&bounds, ImageLockModeRead, PixelFormat32bppARGB, &data) != Ok) return E_FAIL;
    std::vector<BYTE> coverage(width * height);
    for (int y = 0; y < height; ++y) {
        const auto* row = static_cast<const BYTE*>(data.Scan0) + static_cast<ptrdiff_t>(y) * data.Stride;
        for (int x = 0; x < width; ++x) coverage[y * width + x] = row[x * 4 + 3];
    }
    atlas.UnlockBits(&data);
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA textureData{coverage.data(), width, 0};
    ComPtr<ID3D11Texture2D> texture;
    const HRESULT hr = device.CreateTexture2D(&desc, &textureData, &texture);
    return FAILED(hr) ? hr : device.CreateShaderResourceView(texture.Get(), nullptr, view);
}
}

#define FW3_TRY(call) do { const HRESULT result = (call); if (FAILED(result)) return result; } while (false)

HRESULT ClockRenderer::initialize(HWND window, HMONITOR monitor, UINT width, UINT height) {
    ComPtr<IDXGIFactory2> factory;
    FW3_TRY(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    ComPtr<IDXGIAdapter1> selected;
    for (UINT i = 0; !selected; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(i, &adapter) != S_OK) break;
        for (UINT j = 0;; ++j) {
            ComPtr<IDXGIOutput> output;
            if (adapter->EnumOutputs(j, &output) != S_OK) break;
            DXGI_OUTPUT_DESC desc{};
            if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == monitor) {
                selected = adapter;
                break;
            }
        }
    }
    FW3_TRY(D3D11CreateDevice(selected.Get(), selected ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
        nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_SINGLETHREADED,
        nullptr, 0, D3D11_SDK_VERSION, &device_, nullptr, &context_));

    const float scale = std::min(1.0f, 1920.0f / static_cast<float>(std::max(width, height)));
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = static_cast<UINT>(std::ceil(width * scale));
    desc.Height = static_cast<UINT>(std::ceil(height * scale));
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    FW3_TRY(factory->CreateSwapChainForComposition(device_.Get(), &desc, nullptr, &swap_));

    ComPtr<IDXGIDevice> dxgi;
    FW3_TRY(device_.As(&dxgi));
    FW3_TRY(DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&composition_)));
    FW3_TRY(composition_->CreateTargetForHwnd(window, TRUE, &compositionTarget_));
    FW3_TRY(composition_->CreateVisual(&visual_));
    FW3_TRY(visual_->SetContent(swap_.Get()));
    D2D_MATRIX_3X2_F transform{static_cast<float>(width) / desc.Width, 0, 0,
                               static_cast<float>(height) / desc.Height, 0, 0};
    FW3_TRY(visual_->SetTransform(transform));
    FW3_TRY(compositionTarget_->SetRoot(visual_.Get()));
    FW3_TRY(composition_->Commit());

    ComPtr<ID3D11Texture2D> back;
    FW3_TRY(swap_->GetBuffer(0, IID_PPV_ARGS(&back)));
    FW3_TRY(device_->CreateRenderTargetView(back.Get(), nullptr, &target_));
    ComPtr<ID3D11VertexShader> vertexShader;
    ComPtr<ID3D11PixelShader> pixelShader;
    FW3_TRY(device_->CreateVertexShader(clockVertex, sizeof(clockVertex), nullptr, &vertexShader));
    FW3_TRY(device_->CreatePixelShader(clockPixel, sizeof(clockPixel), nullptr, &pixelShader));
    const D3D11_BUFFER_DESC constants{sizeof(Params), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER};
    FW3_TRY(device_->CreateBuffer(&constants, nullptr, &constants_));
    ComPtr<ID3D11ShaderResourceView> digits;
    FW3_TRY(make_digits(*device_.Get(), &digits));
    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    ComPtr<ID3D11SamplerState> samples;
    FW3_TRY(device_->CreateSamplerState(&sampler, &samples));
    const D3D11_VIEWPORT view{0, 0, static_cast<float>(desc.Width), static_cast<float>(desc.Height), 0, 1};
    context_->RSSetViewports(1, &view);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->VSSetShader(vertexShader.Get(), nullptr, 0);
    context_->PSSetShader(pixelShader.Get(), nullptr, 0);
    context_->PSSetConstantBuffers(0, 1, constants_.GetAddressOf());
    context_->PSSetShaderResources(0, 1, digits.GetAddressOf());
    context_->PSSetSamplers(0, 1, samples.GetAddressOf());
    const float span = std::min(static_cast<float>(width) / 2.29f, static_cast<float>(height) / 1.20f);
    relativeWidth_ = width / span;
    relativeHeight_ = height / span;
    return S_OK;
}

HRESULT ClockRenderer::draw(ClockTime before, ClockTime after, ClockDate date, float phase, const ClockOptions& options) {
    const Params params{relativeWidth_, relativeHeight_, phase, options.flags, before, after, date};
    context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
    context_->UpdateSubresource(constants_.Get(), 0, nullptr, &params, 0, 0);
    context_->Draw(3, 0);
    ++presents_;
    lastPresent_ = swap_->Present(1, 0);
    if (lastPresent_ == S_OK) ++displayed_;
    return lastPresent_;
}
