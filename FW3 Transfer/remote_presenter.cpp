#include "remote_presenter.hpp"
#include "remote_playout.hpp"
#include "wait_stop.hpp"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <mutex>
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
Texture2D<float2> chroma : register(t4);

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
    return rgb(luma.Load(texel), chroma.Load(int3(texel.xy / 2, 0)));
}

float4 pixel_interleaved_444(float4 pos : SV_Position) : SV_Target {
    int3 texel = int3(pos.xy, 0);
    return rgb(luma.Load(texel), chroma.Load(texel));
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

float4 pixel_scaled_interleaved(ScaledVertex fragment) : SV_Target {
    return rgb(luma.Sample(linearClamp, fragment.uv), chroma.Sample(linearClamp, fragment.uv));
}

float4 scale_pixel(ScaledVertex fragment) : SV_Target {
    return float4(desktop.Sample(linearClamp, fragment.uv).rgb, 1);
}
)";

enum class Shader { vertex, scaledVertex, planar, nv12, interleaved444, scaledPlanar, scaledInterleaved, scaler };

const ComPtr<ID3DBlob>& bytecode(Shader kind) {
    static constexpr std::array<const char*, 8> entries{
        "vertex", "scale_vertex", "pixel", "pixel_nv12", "pixel_interleaved_444",
        "pixel_scaled", "pixel_scaled_interleaved", "scale_pixel"};
    static std::array<ComPtr<ID3DBlob>, entries.size()> codes;
    static std::array<std::once_flag, entries.size()> compiled;
    const auto index = static_cast<std::size_t>(kind);
    std::call_once(compiled[index], [index] {
        ComPtr<ID3DBlob> code, error;
        const auto target = index <= static_cast<std::size_t>(Shader::scaledVertex) ? "vs_4_0" : "ps_4_0";
        if (FAILED(D3DCompile(shader, sizeof(shader) - 1, "FW3 remote display", nullptr, nullptr, entries[index], target,
                              D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &error))) {
            throw std::runtime_error(error ? static_cast<const char*>(error->GetBufferPointer()) : "Cannot compile display shader");
        }
        codes[index] = std::move(code);
    });
    return codes[index];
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
    bool frameSlot{};
    const std::stop_token stop;
    StopEvent stopping;

    State(HWND window, DisplaySize mode, std::stop_token token) : stop(token), stopping(stop) {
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

    DWORD wait_for(HANDLE handle, DWORD timeout) const {
        if (!stopping) return WaitForSingleObject(handle, timeout);
        const HANDLE events[]{handle, stopping.get()};
        return WaitForMultipleObjects(2, events, FALSE, timeout);
    }

    bool wait_until(Clock::time_point due) {
        using namespace std::chrono;
        using namespace std::chrono_literals;
        auto now = Clock::now();
        if (stop.stop_requested() || due <= now) return !stop.stop_requested();
        const auto waitCoarse = [&] {
            const auto remaining = ceil<milliseconds>(due - Clock::now());
            if (remaining > 0ms) {
                if (stopping) WaitForSingleObject(stopping.get(), static_cast<DWORD>(remaining.count()));
                else std::this_thread::sleep_until(due);
            }
            return !stop.stop_requested();
        };
        if (!pacingTimer) return waitCoarse();

        // Leave a short, bounded final wait to absorb timer wake-up jitter.
        constexpr auto precision = 400us;
        const auto wake = due - precision;
        if (wake > now) {
            using TimerUnits = duration<LONGLONG, std::ratio<1, 10'000'000>>;
            LARGE_INTEGER start{};
            start.QuadPart = -ceil<TimerUnits>(wake - now).count();
            if (!SetWaitableTimerEx(pacingTimer, &start, 0, nullptr, nullptr, nullptr, 0)) return waitCoarse();
            const auto result = wait_for(pacingTimer, 102);
            if (result == WAIT_OBJECT_0 + 1 || stop.stop_requested()) return false;
            if (result != WAIT_OBJECT_0) return waitCoarse();
            now = Clock::now();
        }
        if (due - now > precision) return waitCoarse();
        while (!stop.stop_requested() && Clock::now() < due) YieldProcessor();
        return !stop.stop_requested();
    }

    bool show(FramePresenter& presenter, Clock::time_point deadline) {
        using namespace std::chrono;
        const auto ready = Clock::now();
        if (stop.stop_requested() || !RemotePlayout::fresh(deadline, ready)) return false;
        if (frameReady && !frameSlot) {
            const auto limit = milliseconds(16);
            const auto remaining = deadline == Clock::time_point{} ? limit :
                std::clamp(ceil<milliseconds>(deadline + microseconds(RemotePlayout::frameIntervalUs) - ready),
                           milliseconds::zero(), limit);
            const auto result = wait_for(frameReady, static_cast<DWORD>(remaining.count()));
            if (result == WAIT_TIMEOUT || result == WAIT_OBJECT_0 + 1 || stop.stop_requested()) return false;
            if (result != WAIT_OBJECT_0) throw std::runtime_error("Cannot wait for the remote display");
            frameSlot = true;
        }
        if (!wait_until(deadline)) return false;
        // Keep the acquired slot for the next frame if this one expired while waiting.
        if (!RemotePlayout::fresh(deadline, Clock::now())) return false;
        presenter.draw(*target.Get());
        const auto result = swap->Present(0, DXGI_PRESENT_DO_NOT_WAIT);
        frameSlot = false;
        if (result != DXGI_ERROR_WAS_STILL_DRAWING) check(result, "Cannot present the remote display");
        return result == S_OK;
    }
};

DisplayPresenter::DisplayPresenter(HWND window, DisplaySize size, std::stop_token stop)
    : state_(std::make_unique<State>(window, size, stop)) {}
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
    bool interleaved{};
    bool padded{};
    D3D11_VIEWPORT viewport{};
};

FramePresenter::FramePresenter(ID3D11Device& device, const std::array<ID3D11Texture2D*, 3>& planes, DisplaySize output)
    : state_(std::make_unique<State>()) {
    auto& state = *state_;
    state.interleaved = !planes[2];
    const std::size_t count = state.interleaved ? 2 : 3;
    D3D11_TEXTURE2D_DESC first{};
    bool fullChroma{};
    for (std::size_t i = 0; i < count; ++i) {
        if (!planes[i]) throw std::invalid_argument("Missing decoded output plane");
        D3D11_TEXTURE2D_DESC desc{};
        planes[i]->GetDesc(&desc);
        if (i == 0) first = desc;
        const bool interleaved = state.interleaved && i == 1;
        if (interleaved) fullChroma = desc.Width == first.Width && desc.Height == first.Height;
        const bool subsampled = interleaved && !fullChroma;
        if (desc.Format != (interleaved ? DXGI_FORMAT_R8G8_UNORM : DXGI_FORMAT_R8_UNORM) ||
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
    const auto& vertex = bytecode(scaled ? Shader::scaledVertex : Shader::vertex);
    const auto fullSizePixel = state.interleaved ? (fullChroma ? Shader::interleaved444 : Shader::nv12) : Shader::planar;
    const auto scaledPixel = state.interleaved ? Shader::scaledInterleaved : Shader::scaledPlanar;
    const auto& pixel = bytecode(scaled ? scaledPixel : fullSizePixel);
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
    ID3D11ShaderResourceView* planes[]{state.views[0].Get(), state.interleaved ? nullptr : state.views[1].Get(),
                                      state.views[2].Get(), nullptr, state.interleaved ? state.views[1].Get() : nullptr};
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
    struct SourceView {
        ID3D11Texture2D* texture{};
        ComPtr<ID3D11ShaderResourceView> view;
    };
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> input, output;
    ComPtr<ID3D11ShaderResourceView> image;
    // Windows Graphics Capture uses two frame surfaces.
    std::array<SourceView, 2> captureViews;
    std::size_t nextView{};
    DisplaySize sourceSize;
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
    state.sourceSize = source;
    D3D11_TEXTURE2D_DESC texture{};
    texture.MipLevels = texture.ArraySize = texture.SampleDesc.Count = 1;
    texture.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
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
    const auto& vertex = bytecode(Shader::scaledVertex);
    const auto& pixel = bytecode(Shader::scaler);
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
    const auto cached = std::ranges::find(state.captureViews, &source, &State::SourceView::texture);
    auto* image = cached != state.captureViews.end() ? cached->view.Get() : nullptr;
    if (!image) {
        D3D11_TEXTURE2D_DESC desc{};
        source.GetDesc(&desc);
        if (desc.BindFlags & D3D11_BIND_SHADER_RESOURCE) {
            ComPtr<ID3D11Device> device;
            context.GetDevice(&device);
            ComPtr<ID3D11ShaderResourceView> view;
            if (SUCCEEDED(device->CreateShaderResourceView(&source, nullptr, &view))) {
                image = view.Get();
                state.captureViews[state.nextView] = {&source, std::move(view)};
                state.nextView = (state.nextView + 1) % state.captureViews.size();
            }
        }
    }
    if (!image) {
        if (!state.image) {
            ComPtr<ID3D11Device> device;
            context.GetDevice(&device);
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = state.sourceSize.width;
            desc.Height = state.sourceSize.height;
            desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            ComPtr<ID3D11Texture2D> input;
            if (FAILED(device->CreateTexture2D(&desc, nullptr, &input)) ||
                FAILED(device->CreateShaderResourceView(input.Get(), nullptr, &state.image)))
                throw std::runtime_error("Cannot allocate the remote scaling input");
            state.input = std::move(input);
        }
        context.CopyResource(state.input.Get(), &source);
        image = state.image.Get();
    }
    if (state.padded) {
        constexpr float black[]{0, 0, 0, 1};
        context.ClearRenderTargetView(state.target.Get(), black);
    }
    ID3D11RenderTargetView* targets[]{state.target.Get()};
    ID3D11ShaderResourceView* images[]{image};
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
