#include "remote_presenter.hpp"
#include "remote_nvidia_video.hpp"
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
#include <optional>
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
Texture2D<float> oldLuma : register(t5);
Texture2D<float> oldCb : register(t6);
Texture2D<float> oldCr : register(t7);
Texture2D<float2> oldChroma : register(t8);
Texture2D<float4> motion : register(t9);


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

float match_cost(int2 center, int2 halfMotion, int2 bounds) {
    const int2 taps[5] = {int2(0,0), int2(-5,-5), int2(5,-5), int2(-5,5), int2(5,5)};
    float error = 0;
    [unroll] for (int i = 0; i < 5; ++i) {
        int2 p = center + taps[i];
        float a = oldLuma.Load(int3(clamp(p - halfMotion, int2(0,0), bounds), 0));
        float b = luma.Load(int3(clamp(p + halfMotion, int2(0,0), bounds), 0));
        error += abs(a - b);
    }
    return error * 0.2 + 0.0005 * (abs(halfMotion.x) + abs(halfMotion.y));
}

float4 estimate_motion(float4 pos : SV_Position) : SV_Target {
    uint width, height;
    luma.GetDimensions(width, height);
    int2 bounds = int2(width, height) - 1;
    int blockSize = width >= 2560 ? 24 : 16;
    int2 center = min(int2(pos.xy) * blockSize + blockSize / 2, bounds);
    int2 best = 0;
    float unchanged = match_cost(center, best, bounds);
    float error = unchanged;
    if (error > 0.012) {
        [loop] for (int y = -2; y <= 2; ++y) {
            [loop] for (int x = -2; x <= 2; ++x) {
                int2 trial = int2(x,y) * 6;
                float cost = match_cost(center, trial, bounds);
                if (cost < error) { error = cost; best = trial; }
            }
        }
        [unroll] for (int step = 3; step >= 1; step -= 2) {
            int2 base = best;
            [unroll] for (int y = -1; y <= 1; ++y) {
                [unroll] for (int x = -1; x <= 1; ++x) {
                    int2 trial = base + int2(x,y) * step;
                    float cost = match_cost(center, trial, bounds);
                    if (cost < error) { error = cost; best = trial; }
                }
            }
        }
    }
    return float4(best, saturate((0.1 - error) * 20.0), saturate((unchanged - error) * 18.0));
}

float4 interpolate(ScaledVertex fragment, bool interleaved) {
    uint width, height, columns, rows;
    luma.GetDimensions(width, height);
    motion.GetDimensions(columns, rows);
    float2 size = float2(width, height);
    float2 center = fragment.uv;
    float blockSize = width >= 2560 ? 24.0 : 16.0;
    float4 flow = motion.SampleLevel(linearClamp, center * size / (blockSize * float2(columns,rows)), 0);
    float2 oldPos = center - flow.xy / size;
    float2 newPos = center + flow.xy / size;
    float a = oldLuma.SampleLevel(linearClamp, oldPos, 0);
    float b = luma.SampleLevel(linearClamp, newPos, 0);
    float blend = flow.z * saturate((0.12 - abs(a - b)) * 15.0);
    float2 original = interleaved ? chroma.SampleLevel(linearClamp, center, 0) :
        float2(cb.SampleLevel(linearClamp, center, 0), cr.SampleLevel(linearClamp, center, 0));
    float2 oldUv = interleaved ? oldChroma.SampleLevel(linearClamp, oldPos, 0) :
        float2(oldCb.SampleLevel(linearClamp, oldPos, 0), oldCr.SampleLevel(linearClamp, oldPos, 0));
    float2 newUv = interleaved ? chroma.SampleLevel(linearClamp, newPos, 0) :
        float2(cb.SampleLevel(linearClamp, newPos, 0), cr.SampleLevel(linearClamp, newPos, 0));
    return rgb(lerp(luma.SampleLevel(linearClamp, center, 0), (a+b)*0.5, blend),
               lerp(original, (oldUv+newUv)*0.5, blend));
}
float4 interpolate_planar(ScaledVertex fragment) : SV_Target { return interpolate(fragment, false); }
float4 interpolate_interleaved(ScaledVertex fragment) : SV_Target { return interpolate(fragment, true); }

)";

enum class Shader { vertex, scaledVertex, planar, nv12, interleaved444, scaledPlanar, scaledInterleaved, scaler,
                    motion, interpolatePlanar, interpolateInterleaved };

const ComPtr<ID3DBlob>& bytecode(Shader kind) {
    static constexpr auto entries = std::to_array<const char*>({
        "vertex", "scale_vertex", "pixel", "pixel_nv12", "pixel_interleaved_444",
        "pixel_scaled", "pixel_scaled_interleaved", "scale_pixel", "estimate_motion",
        "interpolate_planar", "interpolate_interleaved"});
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
    std::optional<std::uint32_t> previousCapture;
    std::chrono::microseconds interpolationHold{};
    const FramePresenter* historyOwner{};
    const std::stop_token stop;
    StopEvent stopping;

    std::chrono::microseconds interpolation_gap(std::uint32_t captureTime) const noexcept {
        if (!previousCapture) return {};
        const auto interval = static_cast<std::uint32_t>(captureTime - *previousCapture);
        if (interval < 23'000 || interval > 83'000) return {};
        return std::chrono::microseconds(interval);
    }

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

    enum class PresentResult { skipped, presented, timedOut };

    PresentResult show(FramePresenter& presenter, Clock::time_point deadline, bool intermediate,
                       Clock::time_point expires = {}) {
        using namespace std::chrono;
        if (expires == Clock::time_point{} && deadline != Clock::time_point{})
            expires = deadline + microseconds(RemotePlayout::frameIntervalUs);
        if (stop.stop_requested()) return PresentResult::skipped;
        const auto expired = [&] { return expires != Clock::time_point{} && Clock::now() >= expires; };
        if (expired()) return PresentResult::timedOut;
        presenter.prepare_draw(intermediate);
        const auto ready = Clock::now();
        if (stop.stop_requested()) return PresentResult::skipped;
        if (expired()) return PresentResult::timedOut;
        if (frameReady && !frameSlot) {
            const auto limit = milliseconds(16);
            const auto budget = expires - ready;
            const auto remaining = expires == Clock::time_point{} ? limit :
                std::clamp(intermediate ? floor<milliseconds>(budget) : ceil<milliseconds>(budget),
                           milliseconds::zero(), limit);
            const auto result = wait_for(frameReady, static_cast<DWORD>(remaining.count()));
            if (result == WAIT_TIMEOUT)
                return expires != Clock::time_point{} && budget <= limit ? PresentResult::timedOut : PresentResult::skipped;
            if (result == WAIT_OBJECT_0 + 1 || stop.stop_requested()) return PresentResult::skipped;
            if (result != WAIT_OBJECT_0) throw std::runtime_error("Cannot wait for the remote display");
            frameSlot = true;
        }
        if (!wait_until(deadline)) return PresentResult::skipped;
        // Keep the acquired slot for the next frame if this one expired while waiting.
        if (expired()) return PresentResult::timedOut;
        presenter.draw(*target.Get(), intermediate);
        if (intermediate && expired()) return PresentResult::timedOut;
        const auto result = swap->Present(0, DXGI_PRESENT_DO_NOT_WAIT);
        frameSlot = false;
        if (result != DXGI_ERROR_WAS_STILL_DRAWING) check(result, "Cannot present the remote display");
        return result == S_OK ? PresentResult::presented : PresentResult::skipped;
    }
};

DisplayPresenter::DisplayPresenter(HWND window, DisplaySize size, std::stop_token stop)
    : state_(std::make_unique<State>(window, size, stop)) {}
DisplayPresenter::~DisplayPresenter() = default;
ID3D11Device& DisplayPresenter::device() const { return *state_->device.Get(); }
bool DisplayPresenter::show(FramePresenter& presenter, std::chrono::steady_clock::time_point deadline, bool intermediate) {
    return state_->show(presenter, deadline, intermediate) == State::PresentResult::presented;
}

void DisplayPresenter::discard_history(FramePresenter& presenter) noexcept {
    state_->previousCapture.reset();
    state_->interpolationHold = {};
    state_->historyOwner = nullptr;
    presenter.forget();
}

std::chrono::steady_clock::time_point DisplayPresenter::frame_deadline(std::chrono::steady_clock::time_point scheduled,
    std::chrono::steady_clock::time_point received, std::uint32_t captureTime, bool interpolate) {
    using namespace std::chrono_literals;
    auto& hold = state_->interpolationHold;
    if (!interpolate || !state_->previousCapture || captureTime - *state_->previousCapture > 83'000) {
        hold = {};
        return scheduled;
    }
    const auto gap = state_->interpolation_gap(captureTime);
    // Preserve display order when a shorter interval follows a longer one.
    hold = std::max(0us, hold - 1ms);
    if (gap.count()) hold = std::max({35'000us, hold, gap / 2 + 15ms});
    return hold.count() ? std::max(scheduled, received + hold) : scheduled;
}

DisplayPresenter::Presentation DisplayPresenter::show_frame(FramePresenter& presenter,
    std::chrono::steady_clock::time_point deadline, std::uint32_t captureTime, bool interpolate, bool enhance) {
    using namespace std::chrono;
    using namespace std::chrono_literals;
    auto& state = *state_;
    Presentation result{};
    if (!interpolate || state.historyOwner != &presenter) discard_history(presenter);
    presenter.begin_frame(enhance);
    const auto gap = state.interpolation_gap(captureTime);
    if (interpolate && gap.count() && deadline != steady_clock::time_point{}) {
        result.interpolationCandidate = true;
        const auto now = steady_clock::now();
        const auto midpoint = std::max(deadline - gap / 2, now + 1ms);
        constexpr auto originalReserve = 4ms;
        const auto expires = deadline - originalReserve;
        // Allow work already underway to finish closer to the original's deadline.
        // A late input must leave time to prepare the intermediate and free a display slot.
        constexpr auto preparationBudget = 6ms;
        if (now >= expires - preparationBudget || midpoint >= expires) result.interpolationTimedOut = true;
        else {
            const auto prepared = presenter.prepare_intermediate();
            result.nvidiaRepeated = prepared == FramePresenter::Intermediate::nvidiaRepeated;
            if (prepared == FramePresenter::Intermediate::ready) {
                const auto shown = state.show(presenter, midpoint, true, expires);
                result.interpolationTimedOut = shown == State::PresentResult::timedOut;
                result.intermediate = shown == State::PresentResult::presented;
                if (result.intermediate) {
                    result.intermediateAt = steady_clock::now();
                    result.nvidiaIntermediate = presenter.nvidia_intermediate();
                }
            }
        }
    }
    result.original = show(presenter, deadline);
    if (result.original) result.originalAt = steady_clock::now();
    result.enhanced = result.original && presenter.enhancement_applied();
    if (result.original && interpolate) {
        try {
            presenter.remember();
            state.historyOwner = &presenter;
            state.previousCapture = captureTime;
        } catch (const std::exception&) {
            discard_history(presenter);
            result.interpolationUnavailable = true;
        }
    } else if (presenter.nvidia_history_advanced()) discard_history(presenter);
    return result;
}

struct FramePresenter::State {
    struct Surface {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> view;
        ComPtr<ID3D11RenderTargetView> target;
    };
    struct Rgb {
        Surface source, intermediate, enhanced;
        ComPtr<ID3D11VertexShader> vertex;
        ComPtr<ID3D11PixelShader> yuv, blit;
        ComPtr<ID3D11SamplerState> sampler;
        bool current{};
    };
    struct Interpolation {
        std::array<ComPtr<ID3D11Texture2D>, 3> history;
        std::array<ComPtr<ID3D11ShaderResourceView>, 3> historyViews;
        ComPtr<ID3D11RenderTargetView> flowTarget;
        ComPtr<ID3D11ShaderResourceView> flow;
        ComPtr<ID3D11VertexShader> vertex;
        ComPtr<ID3D11PixelShader> estimate, midpoint;
        ComPtr<ID3D11SamplerState> linear;
        D3D11_VIEWPORT grid{};
        bool ready{};
    };
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    std::array<ComPtr<ID3D11ShaderResourceView>, 3> views;
    std::array<ComPtr<ID3D11Texture2D>, 3> planes;
    ComPtr<ID3D11SamplerState> sampler;
    std::unique_ptr<Interpolation> interpolation;
    std::unique_ptr<Rgb> rgb;
    std::unique_ptr<NvidiaInterpolation> nvidiaFruc;
    std::unique_ptr<NvidiaEnhancement> nvidiaVsr;
    DisplaySize sourceSize{}, pictureSize{};
    Shader fullSizePixel{};
    bool frucAttempted{}, frucFed{}, frucMidpoint{};
    bool enhancementEnabled{}, enhancementAttempted{}, enhanced{};
    bool motionReady{};
    bool interleaved{};
    bool padded{};
    D3D11_VIEWPORT viewport{};

    Surface surface(DisplaySize size, UINT flags) const;
    Rgb& rgb_surfaces();
    Surface& rgb_intermediate();
    ID3D11Texture2D& rgb_source();
    void draw_yuv(ID3D11RenderTargetView& target, const D3D11_VIEWPORT& area, bool intermediate, bool nativeSize);
    void blit(ID3D11RenderTargetView& target, ID3D11ShaderResourceView& source);
    void ensure_motion();
    bool estimate_motion();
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
        state.planes[i] = planes[i];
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
    state.sourceSize = {first.Width, first.Height};
    state.pictureSize = {picture.width, picture.height};
    state.viewport = {static_cast<float>(picture.x), static_cast<float>(picture.y),
                      static_cast<float>(picture.width), static_cast<float>(picture.height), 0.0f, 1.0f};
    state.padded = picture.width != output.width || picture.height != output.height;
    const bool scaled = state.padded || picture.width != first.Width || picture.height != first.Height;
    const auto& vertex = bytecode(scaled ? Shader::scaledVertex : Shader::vertex);
    const auto fullSizePixel = state.interleaved ? (fullChroma ? Shader::interleaved444 : Shader::nv12) : Shader::planar;
    state.fullSizePixel = fullSizePixel;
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

FramePresenter::State::Surface FramePresenter::State::surface(DisplaySize size, UINT flags) const {
    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = size.width;
    desc.Height = size.height;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.BindFlags = flags | D3D11_BIND_SHADER_RESOURCE;
    Surface result;
    check(device->CreateTexture2D(&desc, nullptr, &result.texture), "Cannot allocate NVIDIA video surface");
    check(device->CreateShaderResourceView(result.texture.Get(), nullptr, &result.view), "Cannot bind NVIDIA video surface");
    if (flags & D3D11_BIND_RENDER_TARGET)
        check(device->CreateRenderTargetView(result.texture.Get(), nullptr, &result.target), "Cannot render NVIDIA video surface");
    return result;
}

FramePresenter::State::Rgb& FramePresenter::State::rgb_surfaces() {
    if (!rgb) {
        auto result = std::make_unique<Rgb>();
        ComPtr<ID3D11Device> device;
        context->GetDevice(&device);
        result->source = surface(sourceSize, D3D11_BIND_RENDER_TARGET);
        const auto& scale = bytecode(Shader::scaledVertex);
        const auto& sample = bytecode(Shader::scaler);
        const auto& convert = bytecode(fullSizePixel);
        check(device->CreateVertexShader(scale->GetBufferPointer(), scale->GetBufferSize(), nullptr, &result->vertex),
              "Cannot create NVIDIA video vertex shader");
        check(device->CreatePixelShader(sample->GetBufferPointer(), sample->GetBufferSize(), nullptr, &result->blit),
              "Cannot create NVIDIA video blit shader");
        check(device->CreatePixelShader(convert->GetBufferPointer(), convert->GetBufferSize(), nullptr, &result->yuv),
              "Cannot create NVIDIA video conversion shader");
        D3D11_SAMPLER_DESC sampling{};
        sampling.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sampling.AddressU = sampling.AddressV = sampling.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampling.ComparisonFunc = D3D11_COMPARISON_NEVER;
        check(device->CreateSamplerState(&sampling, &result->sampler), "Cannot create NVIDIA video sampler");
        rgb = std::move(result);
    }
    return *rgb;
}

ID3D11Texture2D& FramePresenter::State::rgb_source() {
    auto& textures = rgb_surfaces();
    if (!textures.current) {
        const D3D11_VIEWPORT area{0, 0, static_cast<float>(sourceSize.width), static_cast<float>(sourceSize.height), 0, 1};
        draw_yuv(*textures.source.target.Get(), area, false, true);
        textures.current = true;
    }
    return *textures.source.texture.Get();
}

FramePresenter::State::Surface& FramePresenter::State::rgb_intermediate() {
    auto& textures = rgb_surfaces();
    if (!textures.intermediate.texture) textures.intermediate = surface(sourceSize, D3D11_BIND_RENDER_TARGET);
    return textures.intermediate;
}

void FramePresenter::begin_frame(bool enhance) {
    auto& s = *state_;
    s.frucFed = s.frucMidpoint = s.enhanced = false;
    s.motionReady = false;
    if (s.rgb) s.rgb->current = false;
    if (s.enhancementEnabled && !enhance) {
        s.nvidiaVsr.reset();
        s.enhancementAttempted = false;
        if (s.rgb) s.rgb->enhanced = {};
    }
    s.enhancementEnabled = enhance;
}

bool FramePresenter::nvidia_intermediate() const noexcept { return state_->frucMidpoint; }
bool FramePresenter::nvidia_history_advanced() const noexcept { return state_->frucFed; }
bool FramePresenter::enhancement_applied() const noexcept { return state_->enhanced; }

void FramePresenter::initialize_interpolation() {
    auto& state = *state_;
    if (state.frucAttempted) return;
    state.frucAttempted = true;
    ComPtr<ID3D11Device> device;
    state.context->GetDevice(&device);
    try { state.nvidiaFruc = NvidiaInterpolation::open(*device.Get(), state.sourceSize); }
    catch (const std::exception&) {}
}

void FramePresenter::remember() {
    auto& state = *state_;
    initialize_interpolation();
    if (state.nvidiaFruc && !state.frucFed) {
        try {
            if (state.nvidiaFruc->submit(state.rgb_source(), false) != NvidiaInterpolation::Result::failed) {
                state.frucFed = true;
            }
        } catch (const std::exception&) {}
        if (!state.frucFed) state.nvidiaFruc.reset();
    }
    if (state.nvidiaFruc) return;
    state.ensure_motion();
    auto& interpolation = *state.interpolation;
    for (std::size_t plane = 0; plane < state.planes.size() && state.planes[plane]; ++plane)
        state.context->CopyResource(interpolation.history[plane].Get(), state.planes[plane].Get());
    interpolation.ready = true;
}

void FramePresenter::State::ensure_motion() {
    auto& state = *this;
    if (!state.interpolation) {
        auto resources = std::make_unique<State::Interpolation>();
        ComPtr<ID3D11Device> device;
        state.context->GetDevice(&device);
        for (std::size_t plane = 0; plane < state.planes.size() && state.planes[plane]; ++plane) {
            D3D11_TEXTURE2D_DESC desc{};
            state.planes[plane]->GetDesc(&desc);
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            desc.CPUAccessFlags = desc.MiscFlags = 0;
            check(device->CreateTexture2D(&desc, nullptr, &resources->history[plane]), "Cannot allocate interpolation history");
            check(device->CreateShaderResourceView(resources->history[plane].Get(), nullptr,
                  &resources->historyViews[plane]), "Cannot bind interpolation history");
        }
        D3D11_TEXTURE2D_DESC grid{};
        state.planes[0]->GetDesc(&grid);
        const auto blockSize = grid.Width >= 2560 ? 24u : 16u;
        grid.Width = (grid.Width + blockSize - 1) / blockSize;
        grid.Height = (grid.Height + blockSize - 1) / blockSize;
        grid.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        grid.Usage = D3D11_USAGE_DEFAULT;
        grid.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        grid.CPUAccessFlags = grid.MiscFlags = 0;
        ComPtr<ID3D11Texture2D> field;
        check(device->CreateTexture2D(&grid, nullptr, &field), "Cannot allocate the interpolation motion field");
        check(device->CreateRenderTargetView(field.Get(), nullptr, &resources->flowTarget), "Cannot render the motion field");
        check(device->CreateShaderResourceView(field.Get(), nullptr, &resources->flow), "Cannot sample the motion field");
        resources->grid = {0, 0, static_cast<float>(grid.Width), static_cast<float>(grid.Height), 0, 1};
        const auto& vertexCode = bytecode(Shader::scaledVertex);
        const auto& motion = bytecode(Shader::motion);
        const auto& midpoint = bytecode(state.interleaved ? Shader::interpolateInterleaved : Shader::interpolatePlanar);
        check(device->CreateVertexShader(vertexCode->GetBufferPointer(), vertexCode->GetBufferSize(), nullptr,
              &resources->vertex), "Cannot create the interpolation vertex shader");
        check(device->CreatePixelShader(motion->GetBufferPointer(), motion->GetBufferSize(), nullptr,
              &resources->estimate), "Cannot create the motion shader");
        check(device->CreatePixelShader(midpoint->GetBufferPointer(), midpoint->GetBufferSize(), nullptr,
              &resources->midpoint), "Cannot create the interpolation shader");
        D3D11_SAMPLER_DESC sample{};
        sample.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sample.AddressU = sample.AddressV = sample.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sample.ComparisonFunc = D3D11_COMPARISON_NEVER;
        check(device->CreateSamplerState(&sample, &resources->linear), "Cannot create the interpolation sampler");
        state.interpolation = std::move(resources);
    }
}

void FramePresenter::forget() noexcept {
    if (state_->interpolation) state_->interpolation->ready = false;
}

FramePresenter::Intermediate FramePresenter::prepare_intermediate() {
    auto& state = *state_;
    if (state.nvidiaFruc) {
        try {
            const auto result = state.nvidiaFruc->submit(state.rgb_source(), true);
            if (result != NvidiaInterpolation::Result::failed) {
                state.frucFed = true;
                if (result == NvidiaInterpolation::Result::repeated) return Intermediate::nvidiaRepeated;
                state.context->CopyResource(state.rgb_intermediate().texture.Get(), &state.nvidiaFruc->output());
                state.frucMidpoint = true;
                return Intermediate::ready;
            }
        } catch (const std::exception&) {}
        state.nvidiaFruc.reset();
    }
    return state.estimate_motion() ? Intermediate::ready : Intermediate::unavailable;
}

bool FramePresenter::State::estimate_motion() {
    auto& state = *this;
    if (motionReady) return true;
    if (!state.interpolation || !state.interpolation->ready) return false;
    const auto& flow = *state.interpolation;
    auto& gpu = *context.Get();
    ID3D11RenderTargetView* target = flow.flowTarget.Get();
    ID3D11ShaderResourceView* luma = state.views[0].Get();
    ID3D11ShaderResourceView* old = flow.historyViews[0].Get();
    gpu.OMSetRenderTargets(1, &target, nullptr);
    gpu.RSSetViewports(1, &flow.grid);
    gpu.IASetInputLayout(nullptr);
    gpu.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    gpu.VSSetShader(flow.vertex.Get(), nullptr, 0);
    gpu.PSSetShader(flow.estimate.Get(), nullptr, 0);
    gpu.PSSetShaderResources(0, 1, &luma);
    gpu.PSSetShaderResources(5, 1, &old);
    gpu.Draw(3, 0);
    ID3D11ShaderResourceView* clear[6]{};
    gpu.PSSetShaderResources(0, 6, clear);
    gpu.OMSetRenderTargets(0, nullptr, nullptr);
    motionReady = true;
    return true;
}

void FramePresenter::State::draw_yuv(ID3D11RenderTargetView& target, const D3D11_VIEWPORT& area,
                                    bool intermediate, bool nativeSize) {
    auto& gpu = *context.Get();
    ID3D11RenderTargetView* targets[]{&target};
    ID3D11ShaderResourceView* inputs[]{views[0].Get(), interleaved ? nullptr : views[1].Get(),
                                       views[2].Get(), nullptr, interleaved ? views[1].Get() : nullptr,
                                       nullptr, nullptr, nullptr, nullptr, nullptr};
    const auto* blend = intermediate ? interpolation.get() : nullptr;
    if (blend) {
        inputs[5] = blend->historyViews[0].Get();
        inputs[interleaved ? 8 : 6] = blend->historyViews[1].Get();
        if (!interleaved) inputs[7] = blend->historyViews[2].Get();
        inputs[9] = blend->flow.Get();
    }
    gpu.OMSetRenderTargets(1, targets, nullptr);
    gpu.RSSetViewports(1, &area);
    gpu.IASetInputLayout(nullptr);
    gpu.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    gpu.VSSetShader(blend ? blend->vertex.Get() : nativeSize ? rgb->vertex.Get() : vertex.Get(), nullptr, 0);
    gpu.PSSetShader(blend ? blend->midpoint.Get() : nativeSize ? rgb->yuv.Get() : pixel.Get(), nullptr, 0);
    const UINT count = blend ? 10 : 5;
    gpu.PSSetShaderResources(0, count, inputs);
    if (auto* sampling = blend ? blend->linear.Get() : sampler.Get()) {
        gpu.PSSetSamplers(0, 1, &sampling);
    }
    gpu.Draw(3, 0);
    ID3D11ShaderResourceView* clear[10]{};
    gpu.PSSetShaderResources(0, count, clear);
    gpu.OMSetRenderTargets(0, nullptr, nullptr);
}

void FramePresenter::State::blit(ID3D11RenderTargetView& target, ID3D11ShaderResourceView& source) {
    auto* renderTarget = &target;
    auto* view = &source;
    auto* sampling = rgb->sampler.Get();
    context->OMSetRenderTargets(1, &renderTarget, nullptr);
    context->RSSetViewports(1, &viewport);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(rgb->vertex.Get(), nullptr, 0);
    context->PSSetShader(rgb->blit.Get(), nullptr, 0);
    context->PSSetShaderResources(3, 1, &view);
    context->PSSetSamplers(0, 1, &sampling);
    context->Draw(3, 0);
    view = nullptr;
    context->PSSetShaderResources(3, 1, &view);
    context->OMSetRenderTargets(0, nullptr, nullptr);
}

void FramePresenter::initialize_enhancement() {
    auto& s = *state_;
    if (s.enhancementAttempted) return;
    s.enhancementAttempted = true;
    ComPtr<ID3D11Device> device;
    s.context->GetDevice(&device);
    try { s.nvidiaVsr = NvidiaEnhancement::open(*device.Get()); }
    catch (const std::exception&) {}
}

void FramePresenter::prepare_draw(bool intermediate) {
    auto& s = *state_;
    s.enhanced = false;
    if (!s.enhancementEnabled) return;
    initialize_enhancement();
    const bool nativeMidpoint = intermediate && s.frucMidpoint;
    if (s.nvidiaVsr) {
        try {
            if (intermediate && !nativeMidpoint) {
                const D3D11_VIEWPORT area{0, 0, static_cast<float>(s.sourceSize.width), static_cast<float>(s.sourceSize.height), 0, 1};
                s.draw_yuv(*s.rgb_intermediate().target.Get(), area, true, true);
            }
            auto& input = intermediate ? *s.rgb->intermediate.texture.Get() : s.rgb_source();
            const auto enhancedSize = s.pictureSize.width >= s.sourceSize.width && s.pictureSize.height >= s.sourceSize.height
                ? s.pictureSize : s.sourceSize;
            if (!s.rgb->enhanced.texture)
                s.rgb->enhanced = s.surface(enhancedSize, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET);
            if (s.nvidiaVsr->process(input, *s.rgb->enhanced.texture.Get(), s.sourceSize, enhancedSize)) {
                // Submit the compute dispatch while the presentation timer is still running.
                s.context->Flush();
                s.enhanced = true;
                return;
            }
        } catch (const std::exception&) {}
        s.nvidiaVsr.reset();
    }
}

void FramePresenter::draw(ID3D11RenderTargetView& target, bool intermediate) {
    auto& s = *state_;
    if (s.padded) {
        constexpr float black[]{0, 0, 0, 1};
        s.context->ClearRenderTargetView(&target, black);
    }
    if (s.enhanced) s.blit(target, *s.rgb->enhanced.view.Get());
    else if (intermediate && s.frucMidpoint) s.blit(target, *s.rgb->intermediate.view.Get());
    else s.draw_yuv(target, s.viewport, intermediate, false);
}

struct FrameScaler::State {
    struct SourceView {
        ID3D11Texture2D* texture{};
        ComPtr<ID3D11ShaderResourceView> view;
    };
    struct Output {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11RenderTargetView> view;
    };
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> input;
    std::array<Output, 2> outputs;
    ComPtr<ID3D11ShaderResourceView> image;
    std::array<SourceView, 3> captureViews;
    std::size_t nextView{};
    DisplaySize sourceSize;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    D3D11_VIEWPORT viewport{};
    bool padded{};
};

FrameScaler::FrameScaler(ID3D11Device& device, DisplaySize source, DisplaySize target, FrameBounds bounds, bool doubleBuffered)
    : state_(std::make_unique<State>()) {
    auto& state = *state_;
    state.sourceSize = source;
    D3D11_TEXTURE2D_DESC texture{};
    texture.MipLevels = texture.ArraySize = texture.SampleDesc.Count = 1;
    texture.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    texture.Width = target.width;
    texture.Height = target.height;
    texture.BindFlags = D3D11_BIND_RENDER_TARGET;
    const auto count = doubleBuffered ? state.outputs.size() : std::size_t{1};
    for (std::size_t index = 0; index < count; ++index) {
        auto& output = state.outputs[index];
        if (FAILED(device.CreateTexture2D(&texture, nullptr, &output.texture)) ||
            FAILED(device.CreateRenderTargetView(output.texture.Get(), nullptr, &output.view)))
            throw std::runtime_error("Cannot allocate the remote scaling output");
    }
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

ID3D11Texture2D& FrameScaler::draw(ID3D11Texture2D& source, std::size_t index) {
    auto& state = *state_;
    auto& output = state.outputs.at(index);
    if (!output.texture) throw std::logic_error("Remote scaling output was not allocated");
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
        context.ClearRenderTargetView(output.view.Get(), black);
    }
    ID3D11RenderTargetView* targets[]{output.view.Get()};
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
    return *output.texture.Get();
}

} // namespace fw3::transfer::remote
