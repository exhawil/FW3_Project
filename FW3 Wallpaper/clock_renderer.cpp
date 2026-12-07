#include "clock_renderer.hpp"
#include "clock_art.hpp"
#include "widget_art.hpp"
#include "clock_dashboard.h"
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

HRESULT make_digits(ID3D11Device& device, ID3D11ShaderResourceView** view, bool widget = false) {
    using namespace Gdiplus;
    constexpr int cell = 180, width = cell * 20, height = 288;
    if (!clock_art_ready()) return E_FAIL;
    Bitmap atlas(width, height, PixelFormat32bppARGB);
    {
        Graphics drawing(&atlas);
        drawing.Clear(Color(0, 0, 0, 0));
        drawing.SetSmoothingMode(SmoothingModeAntiAlias);
        if (widget) {
            FontFamily family(L"Segoe UI");
            const auto* format = StringFormat::GenericTypographic();
            SolidBrush paint(Color(255, 255, 255));
            for (unsigned i = 0; i < 10; ++i) {
                const wchar_t digit = static_cast<wchar_t>(L'0' + i);
                GraphicsPath path;
                path.AddString(&digit, 1, &family, FontStyleBold, 310.0f, PointF(0, 0), format);
                RectF bounds;
                path.GetBounds(&bounds);
                if (bounds.Width <= 0 || bounds.Height <= 0) return E_FAIL;
                const float scale = std::min(152.0f / bounds.Width, 245.0f / bounds.Height);
                const float x = cell * (static_cast<float>(i) + .5f) - scale * (bounds.X + bounds.Width * .5f);
                const float y = height * .5f - scale * (bounds.Y + bounds.Height * .5f);
                Matrix transform(scale, 0, 0, scale, x, y);
                path.Transform(&transform);
                drawing.FillPath(&paint, &path);
            }
        } else {
            for (unsigned i = 0; i < 10; ++i)
                paint_clock_digit(drawing, {cell * static_cast<float>(i), 0, cell, height}, i, Color(255, 255, 255));
            for (unsigned i = 0; i < 10; ++i)
                paint_clock_korean(drawing, {cell * static_cast<float>(i + 10), 0, cell, height}, i, Color(255, 255, 255));
        }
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
    FW3_TRY(device_->CreateVertexShader(clockVertex, sizeof(clockVertex), nullptr, &vertexShader));
    FW3_TRY(device_->CreatePixelShader(clockPixel, sizeof(clockPixel), nullptr, &clockPixel_));
    const D3D11_BUFFER_DESC constants{sizeof(Params), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER};
    FW3_TRY(device_->CreateBuffer(&constants, nullptr, &constants_));
    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    ComPtr<ID3D11SamplerState> samples;
    FW3_TRY(device_->CreateSamplerState(&sampler, &samples));
    viewport_ = {0, 0, static_cast<float>(desc.Width), static_cast<float>(desc.Height), 0, 1};
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->VSSetShader(vertexShader.Get(), nullptr, 0);
    context_->PSSetConstantBuffers(0, 1, constants_.GetAddressOf());
    context_->PSSetSamplers(0, 1, samples.GetAddressOf());
    return S_OK;
}

HRESULT ClockRenderer::update_board(const WidgetLayout& layout, const WidgetData& data, const ClockDate& date,
                                    unsigned dateFlags) {
    if (boardView_ && layout == boardLayout_ && data == boardData_ && date == boardDate_ && dateFlags == boardClockFlags_)
        return S_OK;
    const auto width = static_cast<UINT>(viewport_.Width), height = static_cast<UINT>(viewport_.Height);
    if (!boardView_) {
        if (!clock_art_ready()) return E_FAIL;
        FW3_TRY(device_->CreatePixelShader(dashboardPixel, sizeof(dashboardPixel), nullptr, &boardPixel_));
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = width;
        desc.Height = height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        FW3_TRY(device_->CreateTexture2D(&desc, nullptr, &boardTexture_));
        FW3_TRY(device_->CreateShaderResourceView(boardTexture_.Get(), nullptr, &boardView_));
        boardPixels_.resize(static_cast<size_t>(width) * height);
    }
    const UINT stride = width * sizeof(DWORD);
    Gdiplus::Bitmap bitmap(static_cast<INT>(width), static_cast<INT>(height), static_cast<INT>(stride),
        PixelFormat32bppRGB, reinterpret_cast<BYTE*>(boardPixels_.data()));
    if (bitmap.GetLastStatus() != Gdiplus::Ok) return E_FAIL;
    {
        Gdiplus::Graphics graphics(&bitmap);
        paint_widget_board(graphics, static_cast<int>(width), static_cast<int>(height), layout, data, date, dateFlags);
        graphics.Flush(Gdiplus::FlushIntentionSync);
    }
    context_->UpdateSubresource(boardTexture_.Get(), 0, nullptr, boardPixels_.data(), stride, 0);
    boardLayout_ = layout;
    boardData_ = data;
    boardDate_ = date;
    boardClockFlags_ = dateFlags;
    return S_OK;
}

void ClockRenderer::draw_clock(const D3D11_VIEWPORT& view, ClockTime before, ClockTime after, ClockDate date,
                              float phase, unsigned options, bool widget) {
    const float width = widget ? 2.15f : 2.29f;
    const float height = widget ? .82f : 1.20f;
    const float span = std::min(view.Width / width, view.Height / height);
    const Params params{view.Width / span, view.Height / span, phase, options | (widget ? 16u : 0u), before, after, date};
    context_->RSSetViewports(1, &view);
    context_->PSSetShader(clockPixel_.Get(), nullptr, 0);
    context_->PSSetShaderResources(0, 1, widget ? widgetDigits_.GetAddressOf() : clockDigits_.GetAddressOf());
    context_->UpdateSubresource(constants_.Get(), 0, nullptr, &params, 0, 0);
    context_->Draw(3, 0);
}

HRESULT ClockRenderer::draw(ClockTime before, ClockTime after, ClockDate date, float phase, const ClockOptions& options,
                            const WidgetLayout& layout, const WidgetData& data) {
    context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
    if (layout.grid) {
        FW3_TRY(update_board(layout, data, date, options.flags & calendarOptions));
        context_->RSSetViewports(1, &viewport_);
        context_->PSSetShader(boardPixel_.Get(), nullptr, 0);
        context_->PSSetShaderResources(1, 1, boardView_.GetAddressOf());
        context_->Draw(3, 0);
        if (layout.shows(Widget::clock) && !widgetDigits_)
            FW3_TRY(make_digits(*device_.Get(), &widgetDigits_, true));
        for (unsigned i = 0; i < layout.slots.size(); ++i) {
            if (layout.slots[i] != Widget::clock) continue;
            const auto area = widget_clock_area(widget_card(i, viewport_.Width, viewport_.Height), options.flags);
            draw_clock({area.X, area.Y, area.Width, area.Height, 0, 1}, before, after, date, phase, options.flags, true);
        }
    } else {
        if (!clockDigits_) FW3_TRY(make_digits(*device_.Get(), &clockDigits_));
        draw_clock(viewport_, before, after, date, phase, options.flags, false);
    }
    ++presents_;
    lastPresent_ = swap_->Present(1, 0);
    if (lastPresent_ == S_OK) ++displayed_;
    return lastPresent_;
}
