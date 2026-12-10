#include "remote_encoder.hpp"

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <nvEncodeAPI.h>

#include <array>
#include <stdexcept>
#include <string>

namespace fw3::transfer::remote {
namespace {

void check(NVENCSTATUS status, const char* operation) {
    if (status != NV_ENC_SUCCESS)
        throw std::runtime_error(std::string(operation) + " (NVENC " + std::to_string(status) + ")");
}

template<class Fn>
Fn entry_point(HMODULE module, const char* name) {
    const auto address = GetProcAddress(module, name);
    if (!address) throw std::runtime_error(std::string("NVIDIA driver entry point unavailable: ") + name);
    return reinterpret_cast<Fn>(address);
}

void apply_bitrate(NV_ENC_RC_PARAMS& config, std::uint32_t framesPerSecond, std::uint32_t bitsPerSecond) {
    config.averageBitRate = bitsPerSecond;
    config.maxBitRate = bitsPerSecond;
    config.vbvBufferSize = bitsPerSecond / framesPerSecond;
    config.vbvInitialDelay = config.vbvBufferSize;
}

} // namespace

struct VideoEncoder::State {
    HMODULE library{};
    NV_ENCODE_API_FUNCTION_LIST api{};
    void* encoder{};
    struct Input {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        NV_ENC_REGISTERED_PTR handle{};
    };
    std::array<Input, 2> ownedInputs{};
    std::size_t nextOwnedInput{};
    struct Slot {
        Input captureInput;
        NV_ENC_INPUT_PTR mappedInput{};
        NV_ENC_OUTPUT_PTR output{};
        HANDLE ready{};
        bool eventRegistered{}, outputLocked{};
        DesktopCapture::FrameLease lease{nullptr, nullptr};
        FrameMeasurements measurements{};
        std::chrono::steady_clock::time_point started{};
    };
    // NVENC recommends at least four output buffers. Keep at most two submissions in flight.
    std::array<Slot, 4> slots{};
    std::size_t head{}, queued{};
    bool asynchronous{};
    NV_ENC_CONFIG config{};
    NV_ENC_INITIALIZE_PARAMS initialization{};
    std::uint32_t width{}, height{};

    NV_ENC_REGISTERED_PTR register_input(ID3D11Texture2D& texture) {
        NV_ENC_REGISTER_RESOURCE resource{};
        resource.version = NV_ENC_REGISTER_RESOURCE_VER;
        resource.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
        resource.resourceToRegister = &texture;
        resource.width = width;
        resource.height = height;
        resource.bufferFormat = NV_ENC_BUFFER_FORMAT_ARGB;
        resource.bufferUsage = NV_ENC_INPUT_IMAGE;
        check(api.nvEncRegisterResource(encoder, &resource), "Register D3D11 NVENC input");
        return resource.registeredResource;
    }

    NV_ENC_REGISTERED_PTR input_for(ID3D11Texture2D& frame) {
        for (const auto& input : ownedInputs)
            if (input.texture.Get() == &frame) return input.handle;

        auto& input = ownedInputs[nextOwnedInput];
        if (input.handle) check(api.nvEncUnregisterResource(encoder, input.handle), "Unregister D3D11 NVENC input");
        input = {};
        const auto handle = register_input(frame);
        input.texture = &frame;
        input.handle = handle;
        nextOwnedInput = (nextOwnedInput + 1) % ownedInputs.size();
        return handle;
    }

    NVENCSTATUS unlock_output(Slot& slot) noexcept {
        if (!slot.outputLocked) return NV_ENC_SUCCESS;
        const auto status = api.nvEncUnlockBitstream(encoder, slot.output);
        if (status == NV_ENC_SUCCESS) slot.outputLocked = false;
        return status;
    }

    NVENCSTATUS unmap_input(Slot& slot) noexcept {
        if (!slot.mappedInput) return NV_ENC_SUCCESS;
        const auto status = api.nvEncUnmapInputResource(encoder, slot.mappedInput);
        if (status == NV_ENC_SUCCESS) slot.mappedInput = nullptr;
        return status;
    }

    NVENCSTATUS unregister_capture(Slot& slot) noexcept {
        if (!slot.captureInput.handle) return NV_ENC_SUCCESS;
        const auto status = api.nvEncUnregisterResource(encoder, slot.captureInput.handle);
        if (status == NV_ENC_SUCCESS) slot.captureInput = {};
        return status;
    }

    void release_frame(Slot& slot) noexcept {
        unlock_output(slot);
        unmap_input(slot);
        unregister_capture(slot);
        if (!slot.mappedInput && !slot.captureInput.handle) slot.lease.reset();
    }

    void register_event(Slot& slot) {
        slot.ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!slot.ready) throw std::runtime_error("Cannot create the NVENC completion event");
        NV_ENC_EVENT_PARAMS event{};
        event.version = NV_ENC_EVENT_PARAMS_VER;
        event.completionEvent = slot.ready;
        check(api.nvEncRegisterAsyncEvent(encoder, &event), "Register the NVENC completion event");
        slot.eventRegistered = true;
    }

    void unregister_event(Slot& slot) noexcept {
        if (!slot.eventRegistered) return;
        NV_ENC_EVENT_PARAMS event{};
        event.version = NV_ENC_EVENT_PARAMS_VER;
        event.completionEvent = slot.ready;
        api.nvEncUnregisterAsyncEvent(encoder, &event);
        slot.eventRegistered = false;
    }

    ~State() {
        if (encoder) {
            // Keep capture leases alive until the driver finishes or tears down its session.
            bool completed = true;
            if (asynchronous) {
                const auto deadline = GetTickCount64() + 1000;
                for (std::size_t index = 0; index < queued; ++index) {
                    const auto now = GetTickCount64();
                    const auto ready = slots[(head + index) % slots.size()].ready;
                    if (WaitForSingleObject(ready, static_cast<DWORD>(now < deadline ? deadline - now : 0)) != WAIT_OBJECT_0)
                        completed = false;
                }
            }
            if (completed) {
                for (auto& slot : slots) {
                    release_frame(slot);
                    unregister_event(slot);
                    if (slot.output) api.nvEncDestroyBitstreamBuffer(encoder, slot.output);
                }
                for (const auto& input : ownedInputs)
                    if (input.handle) api.nvEncUnregisterResource(encoder, input.handle);
            }
            api.nvEncDestroyEncoder(encoder);
        }
        for (auto& slot : slots)
            if (slot.ready) CloseHandle(slot.ready);
        if (library) FreeLibrary(library);
    }
};

VideoEncoder::VideoEncoder(ID3D11Device& device, std::uint32_t width, std::uint32_t height,
                           std::uint32_t framesPerSecond, std::uint32_t bitsPerSecond, Codec codec, bool gameStream)
    : state_(std::make_unique<State>()) {
    if (!width || !height || width % 2 || height % 2 || !framesPerSecond || !bitsPerSecond)
        throw std::invalid_argument("Invalid video frame size, frame rate, or bitrate");
    const bool hevc = codec == Codec::hevc;
    const auto codecGuid = hevc ? NV_ENC_CODEC_HEVC_GUID : NV_ENC_CODEC_H264_GUID;
    auto& state = *state_;
    state.width = width;
    state.height = height;
    state.library = LoadLibraryExW(L"nvEncodeAPI64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!state.library) throw std::runtime_error("NVIDIA NVENC driver unavailable");

    std::uint32_t supported{};
    check(entry_point<decltype(&NvEncodeAPIGetMaxSupportedVersion)>(state.library,
          "NvEncodeAPIGetMaxSupportedVersion")(&supported), "Read NVENC API version");
    constexpr auto required = (NVENCAPI_MAJOR_VERSION << 4) | NVENCAPI_MINOR_VERSION;
    if (supported < required) throw std::runtime_error("NVIDIA driver does not support the required NVENC API");

    state.api.version = NV_ENCODE_API_FUNCTION_LIST_VER;
    check(entry_point<decltype(&NvEncodeAPICreateInstance)>(state.library, "NvEncodeAPICreateInstance")(&state.api),
          "Load NVENC API");
    NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS session{};
    session.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
    session.apiVersion = NVENCAPI_VERSION;
    session.deviceType = NV_ENC_DEVICE_TYPE_DIRECTX;
    session.device = &device;
    check(state.api.nvEncOpenEncodeSessionEx(&session, &state.encoder), "Open D3D11 NVENC session");

    if (hevc) {
        NV_ENC_CAPS_PARAM caps{};
        caps.version = NV_ENC_CAPS_PARAM_VER;
        caps.capsToQuery = NV_ENC_CAPS_SUPPORT_YUV444_ENCODE;
        int supports444{};
        check(state.api.nvEncGetEncodeCaps(state.encoder, codecGuid, &caps, &supports444), "Query HEVC 4:4:4 support");
        if (!supports444) throw std::runtime_error("GPU does not support HEVC 4:4:4 encoding");
    }

    constexpr auto tuning = NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY;
    NV_ENC_PRESET_CONFIG preset{};
    preset.version = NV_ENC_PRESET_CONFIG_VER;
    preset.presetCfg.version = NV_ENC_CONFIG_VER;
    check(state.api.nvEncGetEncodePresetConfigEx(state.encoder, codecGuid, NV_ENC_PRESET_P2_GUID,
          tuning, &preset), "Read low-latency encoder preset");
    state.config = preset.presetCfg;
    auto& cfg = state.config;
    cfg.profileGUID = hevc ? NV_ENC_HEVC_PROFILE_FREXT_GUID : NV_ENC_H264_PROFILE_HIGH_GUID;
    // The ordered stream sends every encoded frame. Insert a full refresh only when
    // starting the stream or changing its configuration to avoid periodic quality dips.
    cfg.gopLength = NVENC_INFINITE_GOPLENGTH;
    cfg.frameIntervalP = 1;
    cfg.rcParams.rateControlMode = NV_ENC_PARAMS_RC_CBR;
    apply_bitrate(cfg.rcParams, framesPerSecond, bitsPerSecond);
    cfg.rcParams.enableLookahead = 0;
    if (gameStream && !hevc) {
        cfg.rcParams.multiPass = NV_ENC_MULTI_PASS_DISABLED;
        cfg.rcParams.zeroReorderDelay = 1;
    }
    auto& format = cfg.encodeCodecConfig;
    const auto configure = [&](auto& parameters, unsigned chroma) {
        parameters.chromaFormatIDC = chroma;
        parameters.inputBitDepth = NV_ENC_BIT_DEPTH_8;
        parameters.outputBitDepth = NV_ENC_BIT_DEPTH_8;
        parameters.idrPeriod = cfg.gopLength;
        parameters.repeatSPSPPS = 1;
    };
    if (hevc) configure(format.hevcConfig, 3);
    else configure(format.h264Config, 1);
    auto& color = hevc ? format.hevcConfig.hevcVUIParameters : format.h264Config.h264VUIParameters;
    color.videoSignalTypePresentFlag = 1;
    color.colourDescriptionPresentFlag = 1;
    color.colourPrimaries = NV_ENC_VUI_COLOR_PRIMARIES_BT709;
    color.transferCharacteristics = NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709;
    color.colourMatrix = NV_ENC_VUI_MATRIX_COEFFS_BT709;

    auto& init = state.initialization;
    init.version = NV_ENC_INITIALIZE_PARAMS_VER;
    init.encodeGUID = codecGuid;
    init.presetGUID = NV_ENC_PRESET_P2_GUID;
    init.tuningInfo = tuning;
    init.encodeWidth = init.darWidth = width;
    init.encodeHeight = init.darHeight = height;
    init.frameRateNum = framesPerSecond;
    init.frameRateDen = 1;
    init.enablePTD = 1;
    NV_ENC_CAPS_PARAM asyncCaps{};
    asyncCaps.version = NV_ENC_CAPS_PARAM_VER;
    asyncCaps.capsToQuery = NV_ENC_CAPS_ASYNC_ENCODE_SUPPORT;
    int asyncSupported{};
    state.asynchronous = state.api.nvEncGetEncodeCaps(state.encoder, codecGuid, &asyncCaps, &asyncSupported)
        == NV_ENC_SUCCESS && asyncSupported != 0;
    init.enableEncodeAsync = state.asynchronous ? 1u : 0u;
    init.encodeConfig = &cfg;
    check(state.api.nvEncInitializeEncoder(state.encoder, &init), hevc
        ? "Initialize HEVC 4:4:4 encoder" : "Initialize H.264 4:2:0 encoder");

    const auto bufferCount = state.asynchronous ? state.slots.size() : std::size_t{1};
    for (std::size_t index = 0; index < bufferCount; ++index) {
        auto& slot = state.slots[index];
        NV_ENC_CREATE_BITSTREAM_BUFFER bitstream{};
        bitstream.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
        check(state.api.nvEncCreateBitstreamBuffer(state.encoder, &bitstream), "Create NVENC output buffer");
        slot.output = bitstream.bitstreamBuffer;
        if (state.asynchronous) state.register_event(slot);
    }
}

VideoEncoder::~VideoEncoder() = default;

void VideoEncoder::clear_input_surfaces() {
    auto& state = *state_;
    if (pending()) throw std::logic_error("Cannot release NVENC input surfaces while frames are pending");
    for (auto& input : state.ownedInputs) {
        if (!input.handle) continue;
        check(state.api.nvEncUnregisterResource(state.encoder, input.handle), "Unregister D3D11 NVENC input");
        input = {};
    }
    state.nextOwnedInput = 0;
}

void VideoEncoder::set_bitrate(std::uint32_t bitsPerSecond) {
    auto& state = *state_;
    if (pending()) throw std::logic_error("Cannot change the NVENC bitrate while frames are pending");
    auto config = state.config;
    apply_bitrate(config.rcParams, state.initialization.frameRateNum, bitsPerSecond);
    NV_ENC_RECONFIGURE_PARAMS request{};
    request.version = NV_ENC_RECONFIGURE_PARAMS_VER;
    request.reInitEncodeParams = state.initialization;
    request.reInitEncodeParams.encodeConfig = &config;
    request.resetEncoder = 1;
    request.forceIDR = 1;
    check(state.api.nvEncReconfigureEncoder(state.encoder, &request), "Change video bitrate");
    state.config = config;
}

bool VideoEncoder::accepts_input() const noexcept { return state_->queued < (state_->asynchronous ? 2u : 1u); }
bool VideoEncoder::pending() const noexcept { return state_->queued != 0; }
HANDLE VideoEncoder::completion_event() const noexcept {
    return pending() ? state_->slots[state_->head].ready : nullptr;
}
std::size_t VideoEncoder::input_index() const noexcept {
    return state_->asynchronous ? (state_->head + state_->queued) % state_->ownedInputs.size() : 0;
}

bool VideoEncoder::submit(ID3D11Texture2D& frame, bool keyFrame, Surface surface, DesktopCapture::FrameLease lease,
                          const FrameMeasurements& measurements, std::chrono::steady_clock::time_point started) {
    auto& state = *state_;
    if (!accepts_input()) return false;
    const auto index = state.asynchronous ? (state.head + state.queued) % state.slots.size() : 0;
    auto& slot = state.slots[index];
    if (slot.outputLocked || slot.mappedInput || slot.captureInput.handle)
        throw std::runtime_error("Previous NVENC frame did not release its resources");
    D3D11_TEXTURE2D_DESC desc{};
    frame.GetDesc(&desc);
    if (desc.Width != state.width || desc.Height != state.height || desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM ||
        desc.SampleDesc.Count != 1 || desc.MipLevels != 1 || desc.ArraySize != 1)
        throw std::invalid_argument("NVENC input must match the encoder's BGRA surface");

    struct ReleaseUnsubmitted {
        State& state;
        State::Slot& slot;
        bool submitted{};
        ~ReleaseUnsubmitted() { if (!submitted) state.release_frame(slot); }
    } release{state, slot};
    slot.lease = std::move(lease);

    // Windows Graphics Capture owns its back buffers and can recycle them when the frame closes.
    NV_ENC_MAP_INPUT_RESOURCE mapped{};
    mapped.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
    if (surface == Surface::capture) {
        slot.captureInput.handle = state.register_input(frame);
        slot.captureInput.texture = &frame;
        mapped.registeredResource = slot.captureInput.handle;
    } else {
        mapped.registeredResource = state.input_for(frame);
    }
    check(state.api.nvEncMapInputResource(state.encoder, &mapped), "Map NVENC input surface");
    slot.mappedInput = mapped.mappedResource;

    NV_ENC_PIC_PARAMS pic{};
    pic.version = NV_ENC_PIC_PARAMS_VER;
    pic.inputWidth = state.width;
    pic.inputHeight = state.height;
    pic.inputBuffer = mapped.mappedResource;
    pic.bufferFmt = mapped.mappedBufferFmt;
    pic.outputBitstream = slot.output;
    pic.completionEvent = slot.ready;
    pic.pictureStruct = NV_ENC_PIC_STRUCT_FRAME;
    if (keyFrame) pic.encodePicFlags = NV_ENC_PIC_FLAG_FORCEIDR | NV_ENC_PIC_FLAG_OUTPUT_SPSPPS;
    if (slot.ready && !ResetEvent(slot.ready)) throw std::runtime_error("Cannot reset the NVENC completion event");
    const auto submitted = state.api.nvEncEncodePicture(state.encoder, &pic);
    if (submitted == NV_ENC_ERR_ENCODER_BUSY) return false;
    if (submitted != NV_ENC_ERR_NEED_MORE_INPUT || !state.asynchronous)
        check(submitted, "Encode remote video frame");
    slot.started = started;
    slot.measurements = measurements;
    ++state.queued;
    release.submitted = true;
    return true;
}

std::optional<VideoEncoder::Completed> VideoEncoder::receive(std::vector<std::byte>& packet) {
    auto& state = *state_;
    if (!pending()) return std::nullopt;
    auto& slot = state.slots[state.head];
    if (slot.ready) {
        const auto ready = WaitForSingleObject(slot.ready, 0);
        if (ready == WAIT_TIMEOUT) return std::nullopt;
        if (ready != WAIT_OBJECT_0) throw std::runtime_error("Cannot read the NVENC completion event");
    }
    NV_ENC_LOCK_BITSTREAM bits{};
    bits.version = NV_ENC_LOCK_BITSTREAM_VER;
    bits.outputBitstream = slot.output;
    check(state.api.nvEncLockBitstream(state.encoder, &bits), "Read encoded video frame");
    slot.outputLocked = true;
    const auto* begin = static_cast<const std::byte*>(bits.bitstreamBufferPtr);
    packet.assign(begin, begin + bits.bitstreamSizeInBytes);
    check(state.unlock_output(slot), "Unlock NVENC bitstream");
    check(state.unmap_input(slot), "Unmap NVENC input surface");
    check(state.unregister_capture(slot), "Unregister D3D11 NVENC capture surface");
    slot.lease.reset();
    if (state.asynchronous) state.head = (state.head + 1) % state.slots.size();
    --state.queued;
    const auto now = std::chrono::steady_clock::now();
    slot.measurements[encodeUs] = static_cast<std::uint32_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(now - slot.started).count());
    return Completed{slot.measurements, now};
}

} // namespace fw3::transfer::remote
