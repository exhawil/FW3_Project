#include "remote_presenter.hpp"
#include "gpu_client.hpp"
#include "../FW3 UI_Core/Fw3Cli.hpp"
#include "remote_playout.hpp"
#include "remote_incoming_frames.hpp"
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
Texture2D<float4> desktop : register(t3);
SamplerState linearClamp : register(s0);
Texture2D<float2> chroma : register(t1);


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

float4 pixel_nv12(float4 pos : SV_Position) : SV_Target {
    int3 texel = int3(pos.xy, 0);
    return rgb(luma.Load(texel), chroma.Load(int3(texel.xy / 2, 0)));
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

float4 pixel_scaled_interleaved(ScaledVertex fragment) : SV_Target {
    return rgb(luma.Sample(linearClamp, fragment.uv), chroma.Sample(linearClamp, fragment.uv));
}

float4 scale_pixel(ScaledVertex fragment) : SV_Target {
    return float4(desktop.Sample(linearClamp, fragment.uv).rgb, 1);
}

)";

constexpr char effects[] =
#include "gpu_quality.inc"
;

enum class Shader { vertex, scaledVertex, nv12, scaledNv12, scaler, clean, detail };

const ComPtr<ID3DBlob>& bytecode(Shader kind) {
    static constexpr auto entries = std::to_array<const char*>({
        "vertex", "scale_vertex", "pixel_nv12", "pixel_scaled_interleaved", "scale_pixel", "clean_pixel", "detail_pixel"});
    static std::array<ComPtr<ID3DBlob>, entries.size()> codes;
    static std::array<std::once_flag, entries.size()> compiled;
    const auto index = static_cast<std::size_t>(kind);
    std::call_once(compiled[index], [index] {
        ComPtr<ID3DBlob> code, error;
        const auto target = index <= static_cast<std::size_t>(Shader::scaledVertex) ? "vs_4_0" : "ps_4_0";
        std::string combined;
        if (index >= static_cast<std::size_t>(Shader::clean)) combined = std::string(shader) + effects;
        if (FAILED(D3DCompile(combined.empty() ? shader : combined.data(), combined.empty() ? sizeof(shader)-1 : combined.size(), "FW3 remote display", nullptr, nullptr, entries[index], target,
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
    HWND window{};
    HMONITOR monitor{};
    std::chrono::microseconds refreshInterval{};
    std::optional<std::uint32_t> previousCapture;
    std::chrono::microseconds interpolationHold{};
    const std::stop_token stop;
    StopEvent stopping;

    std::chrono::microseconds interpolation_gap(std::uint32_t captureTime) noexcept {
        if (!previousCapture) return {};
        const auto output = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
        if (monitor != output) {
            monitor = output;
            MONITORINFOEXW info{};
            info.cbSize = sizeof(info);
            DEVMODEW mode{};
            mode.dmSize = sizeof(mode);
            auto hz = 60u;
            if (GetMonitorInfoW(monitor, &info) && EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) &&
                mode.dmDisplayFrequency > 1)
                hz = mode.dmDisplayFrequency;
            refreshInterval = std::chrono::microseconds(1'000'000 / hz);
        }
        const auto interval = static_cast<std::uint32_t>(captureTime - *previousCapture);
        const std::chrono::microseconds gap(interval);
        // Leave one output slot for the midpoint and one for the original.
        return interval && interval <= 83'000 && gap + std::chrono::microseconds(750) >= 2 * refreshInterval
            ? gap : std::chrono::microseconds{};
    }

    State(HWND targetWindow, DisplaySize mode, std::stop_token token) : window(targetWindow), stop(token), stopping(stop) {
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

    PresentResult show(FramePresenter& presenter, IncomingFrames& incoming, Clock::time_point deadline, bool intermediate,
                       Clock::time_point expires = {}) {
        using namespace std::chrono;
        if (expires == Clock::time_point{} && deadline != Clock::time_point{})
            expires = deadline + microseconds(RemotePlayout::frameIntervalUs);
        if (stop.stop_requested()) return PresentResult::skipped;
        // A late original can be the last change before the desktop goes idle.
        // Recheck the queue across GPU waits, never extend an intermediate.
        const auto expired = [&] {
            return expires != Clock::time_point{} && Clock::now() >= expires &&
                   (intermediate || incoming.has_newer_video());
        };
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
            auto result = wait_for(frameReady, static_cast<DWORD>(remaining.count()));
            if (result == WAIT_TIMEOUT && !intermediate && !incoming.has_newer_video())
                result = wait_for(frameReady, 34);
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
        if (expired()) return PresentResult::timedOut;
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
void DisplayPresenter::discard_history() noexcept {
    state_->previousCapture.reset();
    state_->interpolationHold = {};
}

std::chrono::steady_clock::time_point DisplayPresenter::frame_deadline(RemotePlayout& playout, std::int64_t budgetUs,
    std::chrono::steady_clock::time_point received, std::uint32_t captureTime, bool interpolate) {
    using namespace std::chrono_literals;
    auto& hold = state_->interpolationHold;
    if (!interpolate || !state_->previousCapture || captureTime - *state_->previousCapture > 83'000) {
        hold = {};
    } else {
        const auto gap = state_->interpolation_gap(captureTime);
        hold = std::max(0us, hold - 1ms);
        // Reserve 2 ms for phase correction while the midpoint needs GPU time.
        if (gap.count()) hold = std::max({37'000us, hold, gap / 2 + 17ms});
    }
    // Use one source clock. A delayed packet must not restart the hold on arrival.
    return playout.presentation_time(captureTime, received, std::max<std::int64_t>(budgetUs, hold.count()),
                                     hold.count() ? 2000 : RemotePlayout::frameIntervalUs);
}

DisplayPresenter::Presentation DisplayPresenter::show_frame(FramePresenter& presenter, IncomingFrames& incoming,
    std::chrono::steady_clock::time_point deadline, std::uint32_t captureTime, bool interpolate, bool enhance) {
    using namespace std::chrono;
    using namespace std::chrono_literals;
    auto& state = *state_;
    Presentation result{};
    if (!interpolate) discard_history();
    presenter.begin_frame(enhance, interpolate);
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
        if (now >= expires - preparationBudget || midpoint >= expires) result.preparationTimedOut = true;
        else {
            const auto prepared = presenter.prepare_intermediate(expires);
            result.preparationTimedOut = prepared == FramePresenter::Intermediate::timedOut;
            if (prepared == FramePresenter::Intermediate::ready) {
                const auto shown = state.show(presenter, incoming, midpoint, true, expires);
                result.presentationTimedOut = shown == State::PresentResult::timedOut;
                result.intermediate = shown == State::PresentResult::presented;
                if (result.intermediate) result.intermediateAt = steady_clock::now();
            }
        }
    }
    result.original = state.show(presenter, incoming, deadline, false) == State::PresentResult::presented;
    if (result.original) result.originalAt = steady_clock::now();
    result.enhanced = result.original && presenter.enhancement_applied();
    if (result.original && interpolate) {
        if (presenter.remember()) {
            if (presenter.has_history()) state.previousCapture = captureTime;
            else discard_history();
        }
        else {
            discard_history();
            result.interpolationUnavailable = true;
        }
    } else discard_history();
    return result;
}

struct FramePresenter::State {
    struct Surface {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> view;
        ComPtr<ID3D11RenderTargetView> target;
    };
    struct Rgb {
        Surface source;
        ComPtr<ID3D11VertexShader> vertex;
        ComPtr<ID3D11PixelShader> yuv, blit, clean, detail;
        ComPtr<ID3D11SamplerState> sampler;

    };
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    std::array<ComPtr<ID3D11ShaderResourceView>, 2> views;
    ComPtr<ID3D11SamplerState> sampler;
    std::unique_ptr<Rgb> rgb;
    using Client=fw3::media::gpu::Client;
    std::unique_ptr<Client> worker;
    DisplaySize sourceSize{};
    bool history{}, shared{}, continuous{}, submitted{}, enhanced{}, enhancementAttempted{};
    bool padded{};
    D3D11_VIEWPORT viewport{};

    Surface surface(DisplaySize size, UINT flags) const;
    Rgb& rgb_surfaces();
    void draw_yuv(ID3D11RenderTargetView& target, const D3D11_VIEWPORT& area, bool nativeSize);
    void blit(ID3D11RenderTargetView& target, ID3D11ShaderResourceView& source);
};

FramePresenter::FramePresenter(ID3D11Device& device, const std::array<ID3D11Texture2D*, 2>& planes, DisplaySize output)
    : state_(std::make_unique<State>()) {
    auto& state = *state_;
    D3D11_TEXTURE2D_DESC first{};
    for (std::size_t i = 0; i < planes.size(); ++i) {
        if (!planes[i]) throw std::invalid_argument("Missing decoded output plane");
        D3D11_TEXTURE2D_DESC desc{};
        planes[i]->GetDesc(&desc);
        if (i == 0) first = desc;
        const unsigned subsampling = i ? 2 : 1;
        if (desc.Format != (i ? DXGI_FORMAT_R8G8_UNORM : DXGI_FORMAT_R8_UNORM) ||
            desc.Width != first.Width / subsampling || desc.Height != first.Height / subsampling)
            throw std::invalid_argument("Decoded planes are not NV12");
        if (FAILED(device.CreateShaderResourceView(planes[i], nullptr, &state.views[i])))
            throw std::runtime_error("Cannot bind decoded YUV plane to the display shader");
    }
    if (!output.width || !output.height) output = {first.Width, first.Height};
    const auto picture = fit_picture({first.Width, first.Height}, output);
    state.sourceSize = {first.Width, first.Height};
    state.viewport = {static_cast<float>(picture.x), static_cast<float>(picture.y),
                      static_cast<float>(picture.width), static_cast<float>(picture.height), 0.0f, 1.0f};
    state.padded = picture.width != output.width || picture.height != output.height;
    const bool scaled = state.padded || picture.width != first.Width || picture.height != first.Height;
    const auto& vertex = bytecode(scaled ? Shader::scaledVertex : Shader::vertex);
    const auto& pixel = bytecode(scaled ? Shader::scaledNv12 : Shader::nv12);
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
    check(device->CreateTexture2D(&desc, nullptr, &result.texture), "Cannot allocate MediaPlay video surface");
    check(device->CreateShaderResourceView(result.texture.Get(), nullptr, &result.view), "Cannot bind MediaPlay video surface");
    if (flags & D3D11_BIND_RENDER_TARGET)
        check(device->CreateRenderTargetView(result.texture.Get(), nullptr, &result.target), "Cannot render MediaPlay video surface");
    return result;
}

FramePresenter::State::Rgb& FramePresenter::State::rgb_surfaces() {
    if (!rgb) {
        auto result = std::make_unique<Rgb>();
        ComPtr<ID3D11Device> device;
        context->GetDevice(&device);
        const auto& scale = bytecode(Shader::scaledVertex);
        const auto& sample = bytecode(Shader::scaler);
        const auto& convert = bytecode(Shader::nv12);
        check(device->CreateVertexShader(scale->GetBufferPointer(), scale->GetBufferSize(), nullptr, &result->vertex),
              "Cannot create MediaPlay video vertex shader");
        check(device->CreatePixelShader(sample->GetBufferPointer(), sample->GetBufferSize(), nullptr, &result->blit),
              "Cannot create MediaPlay video blit shader");
        check(device->CreatePixelShader(convert->GetBufferPointer(), convert->GetBufferSize(), nullptr, &result->yuv),
              "Cannot create MediaPlay video conversion shader");
        D3D11_SAMPLER_DESC sampling{};
        sampling.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sampling.AddressU = sampling.AddressV = sampling.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampling.ComparisonFunc = D3D11_COMPARISON_NEVER;
        check(device->CreateSamplerState(&sampling, &result->sampler), "Cannot create MediaPlay video sampler");
        rgb = std::move(result);
    }
    return *rgb;
}

void FramePresenter::initialize_interpolation() {
    auto& s = *state_;
    if (s.worker) return;
    s.worker = std::make_unique<State::Client>();
    const auto exe = fw3::cli::installed_path(fw3::cli::mediaPlay);
    if (exe.empty()) return;
    ComPtr<ID3D11Device> device;
    s.context->GetDevice(&device);
    if (s.worker->open(*device.Get(), s.sourceSize.width, s.sourceSize.height, exe.native())) {
        try { s.rgb_surfaces(); }
        catch (const std::runtime_error&) { s.worker = std::make_unique<State::Client>(); }
    }
}

void FramePresenter::initialize_enhancement() {
    auto& s = *state_;
    if (s.enhancementAttempted) return;
    s.enhancementAttempted = true;
    try {
        auto& rgb = s.rgb_surfaces();
        ComPtr<ID3D11Device> device;
        s.context->GetDevice(&device);
        const auto& clean = bytecode(Shader::clean);
        const auto& detail = bytecode(Shader::detail);
        if (FAILED(device->CreatePixelShader(clean->GetBufferPointer(), clean->GetBufferSize(), nullptr, &rgb.clean)) ||
            FAILED(device->CreatePixelShader(detail->GetBufferPointer(), detail->GetBufferSize(), nullptr, &rgb.detail)))
            rgb.clean.Reset();
    } catch (const std::runtime_error&) {
        // The ordinary NV12 shader remains usable.
    }
}

void FramePresenter::begin_frame(bool enhance, bool interpolate) {
    auto& s = *state_;
    const bool lastEnhanced = s.enhanced;
    s.enhanced = s.shared = false;
    if (!interpolate) s.worker.reset();
    else {
        initialize_interpolation();
        s.shared = s.worker->poll() == State::Client::Status::ready;
    }
    if (enhance) {
        initialize_enhancement();
        s.enhanced = s.rgb && s.rgb->clean && s.rgb->detail;
    }
    if (!s.shared || lastEnhanced != s.enhanced) s.history = false;
    s.continuous = s.submitted && s.history;
    s.submitted = false;
    if (s.shared) {
        const D3D11_VIEWPORT area{0, 0, float(s.sourceSize.width), float(s.sourceSize.height), 0, 1};
        // Decode planes -> shared BGRA, no intermediate copy or frame readback.
        s.draw_yuv(*s.worker->next(), area, true);
    }
}

bool FramePresenter::has_history() const noexcept { return state_->history; }
bool FramePresenter::enhancement_applied() const noexcept { return state_->enhanced; }

bool FramePresenter::remember() {
    auto& s = *state_;
    s.history = s.shared;
    return s.worker && s.worker->poll() != State::Client::Status::failed;
}

FramePresenter::Intermediate FramePresenter::prepare_intermediate(std::chrono::steady_clock::time_point expires) {
    using namespace std::chrono;
    auto& s = *state_;
    if (!s.shared || !s.history) return Intermediate::unavailable;
    const auto ms = duration_cast<milliseconds>(expires - steady_clock::now()).count();
    if (ms <= 0) return Intermediate::timedOut;
    const auto status = s.worker->submit(!s.continuous, DWORD(std::min<std::int64_t>(ms, 24)));
    if (status == State::Client::Status::ready) {
        s.submitted = true;
        return Intermediate::ready;
    }
    // Until the worker releases both endpoints, present directly from decoder planes.
    s.shared = s.history = false;
    return status == State::Client::Status::busy ? Intermediate::timedOut : Intermediate::unavailable;
}

void FramePresenter::State::draw_yuv(ID3D11RenderTargetView& target, const D3D11_VIEWPORT& area,
                                    bool nativeSize) {
    auto& gpu = *context.Get();
    ID3D11RenderTargetView* targets[]{&target};
    ID3D11ShaderResourceView* inputs[]{views[0].Get(), views[1].Get()};
    gpu.OMSetRenderTargets(1, targets, nullptr);
    gpu.RSSetViewports(1, &area);
    gpu.IASetInputLayout(nullptr);
    gpu.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    gpu.VSSetShader(nativeSize ? rgb->vertex.Get() : vertex.Get(), nullptr, 0);
    gpu.PSSetShader(nativeSize ? (enhanced ? rgb->clean.Get() : rgb->yuv.Get()) : pixel.Get(), nullptr, 0);
    gpu.PSSetShaderResources(0, 2, inputs);
    if (auto* sampling = sampler.Get()) {
        gpu.PSSetSamplers(0, 1, &sampling);
    }
    gpu.Draw(3, 0);
    ID3D11ShaderResourceView* clear[2]{};
    gpu.PSSetShaderResources(0, 2, clear);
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
    context->PSSetShader(enhanced ? rgb->detail.Get() : rgb->blit.Get(), nullptr, 0);
    context->PSSetShaderResources(3, 1, &view);
    context->PSSetSamplers(0, 1, &sampling);
    context->Draw(3, 0);
    view = nullptr;
    context->PSSetShaderResources(3, 1, &view);
    context->OMSetRenderTargets(0, nullptr, nullptr);
}

void FramePresenter::prepare_draw(bool intermediate) {
    auto& s = *state_;
    if (intermediate || !s.enhanced || s.shared) return;
    try {
        auto& local = s.rgb->source;
        if (!local.texture) local = s.surface(s.sourceSize, D3D11_BIND_RENDER_TARGET);
        const D3D11_VIEWPORT area{0, 0, float(s.sourceSize.width), float(s.sourceSize.height), 0, 1};
        s.draw_yuv(*local.target.Get(), area, true);
    } catch (const std::runtime_error&) {
        s.enhanced = false;
    }
}

void FramePresenter::draw(ID3D11RenderTargetView& target, bool intermediate) {
    auto& s = *state_;
    if (s.padded) {
        constexpr float black[]{0, 0, 0, 1};
        s.context->ClearRenderTargetView(&target, black);
    }
    if (s.shared) s.blit(target, *s.worker->picture(intermediate));
    else if (s.enhanced) s.blit(target, *s.rgb->source.view.Get());
    else s.draw_yuv(target, s.viewport, false);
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
