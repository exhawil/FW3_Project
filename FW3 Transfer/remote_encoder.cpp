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
    Input captureInput;
    NV_ENC_INPUT_PTR mappedInput{};
    NV_ENC_OUTPUT_PTR output{};
    bool outputLocked{};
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

    NVENCSTATUS unlock_output() noexcept {
        if (!outputLocked) return NV_ENC_SUCCESS;
        const auto status = api.nvEncUnlockBitstream(encoder, output);
        if (status == NV_ENC_SUCCESS) outputLocked = false;
        return status;
    }

    NVENCSTATUS unmap_input() noexcept {
        if (!mappedInput) return NV_ENC_SUCCESS;
        const auto status = api.nvEncUnmapInputResource(encoder, mappedInput);
        if (status == NV_ENC_SUCCESS) mappedInput = nullptr;
        return status;
    }

    NVENCSTATUS unregister_capture() noexcept {
        if (!captureInput.handle) return NV_ENC_SUCCESS;
        const auto status = api.nvEncUnregisterResource(encoder, captureInput.handle);
        if (status == NV_ENC_SUCCESS) captureInput = {};
        return status;
    }

    void release_frame() noexcept {
        unlock_output();
        unmap_input();
        unregister_capture();
    }

    ~State() {
        release_frame();
        for (const auto& input : ownedInputs)
            if (input.handle) api.nvEncUnregisterResource(encoder, input.handle);
        if (output) api.nvEncDestroyBitstreamBuffer(encoder, output);
        if (encoder) api.nvEncDestroyEncoder(encoder);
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
    init.encodeConfig = &cfg;
    check(state.api.nvEncInitializeEncoder(state.encoder, &init), hevc
        ? "Initialize HEVC 4:4:4 encoder" : "Initialize H.264 4:2:0 encoder");

    NV_ENC_CREATE_BITSTREAM_BUFFER bitstream{};
    bitstream.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
    check(state.api.nvEncCreateBitstreamBuffer(state.encoder, &bitstream), "Create NVENC output buffer");
    state.output = bitstream.bitstreamBuffer;
}

VideoEncoder::~VideoEncoder() = default;

void VideoEncoder::clear_input_surfaces() {
    auto& state = *state_;
    for (auto& input : state.ownedInputs) {
        if (!input.handle) continue;
        check(state.api.nvEncUnregisterResource(state.encoder, input.handle), "Unregister D3D11 NVENC input");
        input = {};
    }
    state.nextOwnedInput = 0;
}

void VideoEncoder::set_bitrate(std::uint32_t bitsPerSecond) {
    auto& state = *state_;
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

void VideoEncoder::encode(ID3D11Texture2D& frame, std::vector<std::byte>& packet, bool keyFrame, Surface surface) {
    auto& state = *state_;
    if (state.outputLocked || state.mappedInput || state.captureInput.handle)
        throw std::runtime_error("Previous NVENC frame did not release its resources");
    D3D11_TEXTURE2D_DESC desc{};
    frame.GetDesc(&desc);
    if (desc.Width != state.width || desc.Height != state.height || desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM ||
        desc.SampleDesc.Count != 1 || desc.MipLevels != 1 || desc.ArraySize != 1)
        throw std::invalid_argument("NVENC input must match the encoder's BGRA surface");

    struct ReleaseFrame {
        State& state;
        ~ReleaseFrame() { state.release_frame(); }
    } release{state};

    // Windows Graphics Capture owns its back buffers and can recycle them when the frame closes.
    NV_ENC_MAP_INPUT_RESOURCE mapped{};
    mapped.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
    if (surface == Surface::capture) {
        state.captureInput.handle = state.register_input(frame);
        state.captureInput.texture = &frame;
        mapped.registeredResource = state.captureInput.handle;
    } else {
        mapped.registeredResource = state.input_for(frame);
    }
    check(state.api.nvEncMapInputResource(state.encoder, &mapped), "Map NVENC input surface");
    state.mappedInput = mapped.mappedResource;

    NV_ENC_PIC_PARAMS pic{};
    pic.version = NV_ENC_PIC_PARAMS_VER;
    pic.inputWidth = state.width;
    pic.inputHeight = state.height;
    pic.inputBuffer = mapped.mappedResource;
    pic.bufferFmt = mapped.mappedBufferFmt;
    pic.outputBitstream = state.output;
    pic.pictureStruct = NV_ENC_PIC_STRUCT_FRAME;
    if (keyFrame) pic.encodePicFlags = NV_ENC_PIC_FLAG_FORCEIDR | NV_ENC_PIC_FLAG_OUTPUT_SPSPPS;
    check(state.api.nvEncEncodePicture(state.encoder, &pic), "Encode remote video frame");

    NV_ENC_LOCK_BITSTREAM bits{};
    bits.version = NV_ENC_LOCK_BITSTREAM_VER;
    bits.outputBitstream = state.output;
    check(state.api.nvEncLockBitstream(state.encoder, &bits), "Read encoded video frame");
    state.outputLocked = true;
    const auto* begin = static_cast<const std::byte*>(bits.bitstreamBufferPtr);
    packet.assign(begin, begin + bits.bitstreamSizeInBytes);
    check(state.unlock_output(), "Unlock NVENC bitstream");
    check(state.unmap_input(), "Unmap NVENC input surface");
    check(state.unregister_capture(), "Unregister D3D11 NVENC capture surface");
}

} // namespace fw3::transfer::remote
