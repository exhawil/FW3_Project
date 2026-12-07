#include "remote_presenter.hpp"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <string>
#include <thread>

namespace fw3::transfer::remote {
namespace {

using Microsoft::WRL::ComPtr;

constexpr char shader[] = R"(
Texture2D<float> luma : register(t0);
Texture2D<float> cb : register(t1);
Texture2D<float> cr : register(t2);
Texture2D<float4> desktop : register(t3);
SamplerState linearClamp : register(s0);
Texture2D<float2> chroma420 : register(t4);

float4 vertex(uint id : SV_VertexID) : SV_Position {
    float2 pos = float2((id << 1) & 2, id & 2);
    return float4(pos * float2(2, -2) + float2(-1, 1), 0, 1);
}

float4 rgb(float l, float2 chroma) {
    // Rec.709 limited-range YCbCr, with one sample per pixel for each plane.
    float y = (l * 255.0 - 16.0) / 219.0;
    float2 uv = (chroma * 255.0 - 128.0) / 224.0;
    float u = uv.x, v = uv.y;
    return float4(saturate(float3(y + 1.5748 * v,
                                 y - 0.187324 * u - 0.468124 * v,
                                 y + 1.8556 * u)), 1);
}

float4 pixel(float4 pos : SV_Position) : SV_Target {
    int3 texel = int3(pos.xy, 0);
    return rgb(luma.Load(texel), float2(cb.Load(texel), cr.Load(texel)));
}

float4 pixel_nv12(float4 pos : SV_Position) : SV_Target {
    int3 texel = int3(pos.xy, 0);
    return rgb(luma.Load(texel), chroma420.Load(int3(texel.xy / 2, 0)));
}

struct ScaledVertex {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

ScaledVertex scale_vertex(uint id : SV_VertexID) {
    ScaledVertex result;
    result.uv = float2((id << 1) & 2, id & 2);
    result.position = float4(result.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return result;
}

float4 pixel_scaled(ScaledVertex fragment) : SV_Target {
    float2 uv = fragment.uv;
    return rgb(luma.Sample(linearClamp, uv), float2(cb.Sample(linearClamp, uv), cr.Sample(linearClamp, uv)));
}

float4 pixel_scaled_nv12(ScaledVertex fragment) : SV_Target {
    return rgb(luma.Sample(linearClamp, fragment.uv), chroma420.Sample(linearClamp, fragment.uv));
}

float4 scale_pixel(ScaledVertex fragment) : SV_Target {
    return float4(desktop.Sample(linearClamp, fragment.uv).rgb, 1);
}
)";

ComPtr<ID3DBlob> compile(const char* entry, const char* target) {
    ComPtr<ID3DBlob> code, error;
    if (FAILED(D3DCompile(shader, sizeof(shader) - 1, "FW3 remote display", nullptr, nullptr, entry, target,
                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &error))) {
        throw std::runtime_error(error ? static_cast<const char*>(error->GetBufferPointer()) : "Cannot compile display shader");
    }
    return code;
}

} // namespace

static void check(HRESULT result, const char* error) {
    if (FAILED(result)) throw std::runtime_error(error);
}

struct DisplayPresenter::State {
    using Clock = std::chrono::steady_clock;
    ComPtr<ID3D11Device> device;
    ComPtr<IDXGISwapChain1> swap;
    ComPtr<ID3D11RenderTargetView> target;
    HANDLE frameReady{};
    HANDLE pacingTimer{};
    Clock::time_point phase{}, previousReady{};

    State(HWND window, DisplaySize mode) {
        ComPtr<IDXGIFactory2> factory;
        check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "Cannot open the DirectX graphics factory");
        create_video_device(device.GetAddressOf());
        DXGI_SWAP_CHAIN_DESC1 config{};
        config.Width = mode.width;
        config.Height = mode.height;
        config.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        config.SampleDesc.Count = 1;
        config.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        config.BufferCount = 2;
        config.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        config.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        check(factory->CreateSwapChainForHwnd(device.Get(), window, &config, nullptr, nullptr, &swap),
              "Cannot create the remote display swap chain");
        factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);
        ComPtr<ID3D11Texture2D> surface;
        check(swap->GetBuffer(0, IID_PPV_ARGS(&surface)), "Cannot open the remote display back buffer");
        check(device->CreateRenderTargetView(surface.Get(), nullptr, &target), "Cannot open the remote display target");
        ComPtr<IDXGISwapChain2> pacedSwap;
        if (SUCCEEDED(swap.As(&pacedSwap)) && SUCCEEDED(pacedSwap->SetMaximumFrameLatency(1)))
            frameReady = pacedSwap->GetFrameLatencyWaitableObject();
        pacingTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                             TIMER_MODIFY_STATE | SYNCHRONIZE);
    }

    ~State() {
        if (frameReady) CloseHandle(frameReady);
        if (pacingTimer) CloseHandle(pacingTimer);
    }

    void pace_frame(Clock::time_point ready) {
        using namespace std::chrono;
        using namespace std::chrono_literals;
        if (!pacingTimer) return;

        const bool restart = previousReady == Clock::time_point{} || ready - previousReady > 80ms;
        previousReady = ready;
        if (restart) {
            phase = ready;
            return;
        }
        phase += duration_cast<Clock::duration>(1s) / 60;
        const auto error = ready - phase;
        if (error > 42ms || error < -42ms) {
            phase = ready;
            return;
        }
        // Track the host's average cadence without making the viewer follow brief arrival bursts.
        constexpr auto correction = duration_cast<Clock::duration>(1200us);
        phase += std::clamp(error / 16, -correction, correction);
        constexpr auto maximumHold = 6ms;
        wait_until(std::min(phase + maximumHold, ready + maximumHold));
    }

    void wait_until(Clock::time_point due) {
        using namespace std::chrono;
        using namespace std::chrono_literals;
        const auto now = Clock::now();
        if (due <= now + 250us) return;
        if (!pacingTimer) {
            std::this_thread::sleep_until(due);
            return;
        }
        using TimerUnits = duration<LONGLONG, std::ratio<1, 10'000'000>>;
        LARGE_INTEGER start{};
        start.QuadPart = -duration_cast<TimerUnits>(due - now).count();
        if (SetWaitableTimerEx(pacingTimer, &start, 0, nullptr, nullptr, nullptr, 0))
            WaitForSingleObject(pacingTimer, 102);
    }

    bool show(FramePresenter& presenter, Clock::time_point deadline) {
        const auto ready = Clock::now();
        // Avoid drawing a frame into a busy presentation queue while keeping the wait
        // bounded to one refresh interval when the viewer is hidden or throttled.
        if (frameReady && WaitForSingleObject(frameReady, 16) == WAIT_TIMEOUT) return false;
        // An already-busy swap chain consumes the pacing budget before we consider waiting.
        if (deadline == Clock::time_point{}) pace_frame(ready);
        else wait_until(deadline);
        presenter.draw(*target.Get());
        const auto result = swap->Present(0, DXGI_PRESENT_DO_NOT_WAIT);
        if (result != DXGI_ERROR_WAS_STILL_DRAWING) check(result, "Cannot present the remote display");
        return result == S_OK;
    }
};

DisplayPresenter::DisplayPresenter(HWND window, DisplaySize size)
    : state_(std::make_unique<State>(window, size)) {}
DisplayPresenter::~DisplayPresenter() = default;
ID3D11Device& DisplayPresenter::device() const { return *state_->device.Get(); }
bool DisplayPresenter::show(FramePresenter& presenter, std::chrono::steady_clock::time_point deadline) {
    return state_->show(presenter, deadline);
}

struct FramePresenter::State {
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    std::array<ComPtr<ID3D11ShaderResourceView>, 3> views;
    ComPtr<ID3D11SamplerState> sampler;
    bool nv12{};
    bool padded{};
    D3D11_VIEWPORT viewport{};
};

FramePresenter::FramePresenter(ID3D11Device& device, const std::array<ID3D11Texture2D*, 3>& planes, DisplaySize output)
    : state_(std::make_unique<State>()) {
    auto& state = *state_;
    state.nv12 = !planes[2];
    const std::size_t count = state.nv12 ? 2 : 3;
    D3D11_TEXTURE2D_DESC first{};
    for (std::size_t i = 0; i < count; ++i) {
        if (!planes[i]) throw std::invalid_argument("Missing decoded output plane");
        D3D11_TEXTURE2D_DESC desc{};
        planes[i]->GetDesc(&desc);
        if (i == 0) first = desc;
        const bool subsampled = state.nv12 && i == 1;
        if (desc.Format != (subsampled ? DXGI_FORMAT_R8G8_UNORM : DXGI_FORMAT_R8_UNORM) ||
            desc.Width != first.Width / (subsampled ? 2u : 1u) || desc.Height != first.Height / (subsampled ? 2u : 1u))
            throw std::invalid_argument("Decoded planes do not match the selected video format");
        if (FAILED(device.CreateShaderResourceView(planes[i], nullptr, &state.views[i])))
            throw std::runtime_error("Cannot bind decoded YUV plane to the display shader");
    }
    if (!output.width || !output.height) output = {first.Width, first.Height};
    const auto picture = fit_picture({first.Width, first.Height}, output);
    state.viewport = {static_cast<float>(picture.x), static_cast<float>(picture.y),
                      static_cast<float>(picture.width), static_cast<float>(picture.height), 0.0f, 1.0f};
    state.padded = picture.width != output.width || picture.height != output.height;
    const bool scaled = state.padded || picture.width != first.Width || picture.height != first.Height;
    const auto vertex = compile(scaled ? "scale_vertex" : "vertex", "vs_4_0");
    const auto pixel = compile(scaled ? (state.nv12 ? "pixel_scaled_nv12" : "pixel_scaled")
                                      : (state.nv12 ? "pixel_nv12" : "pixel"), "ps_4_0");
    if (scaled) {
        D3D11_SAMPLER_DESC sampling{};
        sampling.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sampling.AddressU = sampling.AddressV = sampling.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampling.ComparisonFunc = D3D11_COMPARISON_NEVER;
        if (FAILED(device.CreateSamplerState(&sampling, &state.sampler)))
            throw std::runtime_error("Cannot create the remote video sampler");
    }
    if (FAILED(device.CreateVertexShader(vertex->GetBufferPointer(), vertex->GetBufferSize(), nullptr, &state.vertex)) ||
        FAILED(device.CreatePixelShader(pixel->GetBufferPointer(), pixel->GetBufferSize(), nullptr, &state.pixel)))
        throw std::runtime_error("Cannot create YUV display shaders");
    device.GetImmediateContext(&state.context);
}

FramePresenter::~FramePresenter() = default;

void FramePresenter::draw(ID3D11RenderTargetView& target) {
    auto& state = *state_;
    auto& context = *state.context.Get();
    ID3D11RenderTargetView* targets[]{&target};
    if (state.padded) {
        constexpr float black[]{0, 0, 0, 1};
        context.ClearRenderTargetView(&target, black);
    }
    ID3D11ShaderResourceView* planes[]{state.views[0].Get(), state.nv12 ? nullptr : state.views[1].Get(),
                                      state.views[2].Get(), nullptr, state.nv12 ? state.views[1].Get() : nullptr};
    context.OMSetRenderTargets(1, targets, nullptr);
    context.RSSetViewports(1, &state.viewport);
    context.IASetInputLayout(nullptr);
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.VSSetShader(state.vertex.Get(), nullptr, 0);
    context.PSSetShader(state.pixel.Get(), nullptr, 0);
    context.PSSetShaderResources(0, 5, planes);
    if (state.sampler) {
        ID3D11SamplerState* sampler[]{state.sampler.Get()};
        context.PSSetSamplers(0, 1, sampler);
    }
    context.Draw(3, 0);
    ID3D11ShaderResourceView* clear[5]{};
    context.PSSetShaderResources(0, 5, clear);
    context.OMSetRenderTargets(0, nullptr, nullptr);
}

struct FrameScaler::State {
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> input, output;
    ComPtr<ID3D11ShaderResourceView> image;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    D3D11_VIEWPORT viewport{};
    bool padded{};
};

FrameScaler::FrameScaler(ID3D11Device& device, DisplaySize source, DisplaySize target, FrameBounds bounds)
    : state_(std::make_unique<State>()) {
    auto& state = *state_;
    D3D11_TEXTURE2D_DESC texture{};
    texture.Width = source.width;
    texture.Height = source.height;
    texture.MipLevels = texture.ArraySize = texture.SampleDesc.Count = 1;
    texture.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    texture.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device.CreateTexture2D(&texture, nullptr, &state.input)) ||
        FAILED(device.CreateShaderResourceView(state.input.Get(), nullptr, &state.image)))
        throw std::runtime_error("Cannot allocate the remote scaling input");
    texture.Width = target.width;
    texture.Height = target.height;
    texture.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(device.CreateTexture2D(&texture, nullptr, &state.output)) ||
        FAILED(device.CreateRenderTargetView(state.output.Get(), nullptr, &state.target)))
        throw std::runtime_error("Cannot allocate the remote scaling output");
    D3D11_SAMPLER_DESC sample{};
    sample.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sample.AddressU = sample.AddressV = sample.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sample.ComparisonFunc = D3D11_COMPARISON_NEVER;
    if (FAILED(device.CreateSamplerState(&sample, &state.sampler)))
        throw std::runtime_error("Cannot create the remote scaling sampler");
    const auto vertex = compile("scale_vertex", "vs_4_0");
    const auto pixel = compile("scale_pixel", "ps_4_0");
    if (FAILED(device.CreateVertexShader(vertex->GetBufferPointer(), vertex->GetBufferSize(), nullptr, &state.vertex)) ||
        FAILED(device.CreatePixelShader(pixel->GetBufferPointer(), pixel->GetBufferSize(), nullptr, &state.pixel)))
        throw std::runtime_error("Cannot create the remote scaling shaders");
    state.viewport = {static_cast<float>(bounds.x), static_cast<float>(bounds.y), static_cast<float>(bounds.width),
                      static_cast<float>(bounds.height), 0.0f, 1.0f};
    state.padded = bounds.width != target.width || bounds.height != target.height;
    device.GetImmediateContext(&state.context);
}

FrameScaler::~FrameScaler() = default;

ID3D11Texture2D& FrameScaler::draw(ID3D11Texture2D& source) {
    auto& state = *state_;
    auto& context = *state.context.Get();
    context.CopyResource(state.input.Get(), &source);
    if (state.padded) {
        constexpr float black[]{0, 0, 0, 1};
        context.ClearRenderTargetView(state.target.Get(), black);
    }
    ID3D11RenderTargetView* targets[]{state.target.Get()};
    ID3D11ShaderResourceView* images[]{state.image.Get()};
    ID3D11SamplerState* samplers[]{state.sampler.Get()};
    context.OMSetRenderTargets(1, targets, nullptr);
    context.RSSetViewports(1, &state.viewport);
    context.IASetInputLayout(nullptr);
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.VSSetShader(state.vertex.Get(), nullptr, 0);
    context.PSSetShader(state.pixel.Get(), nullptr, 0);
    context.PSSetShaderResources(3, 1, images);
    context.PSSetSamplers(0, 1, samplers);
    context.Draw(3, 0);
    ID3D11ShaderResourceView* clear[]{nullptr};
    context.PSSetShaderResources(3, 1, clear);
    context.OMSetRenderTargets(0, nullptr, nullptr);
    return *state.output.Get();
}

} // namespace fw3::transfer::remote
