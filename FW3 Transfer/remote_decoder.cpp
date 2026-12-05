#include "remote_decoder.hpp"

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>
#include <dynlink_cuda.h>
#include <dynlink_nvcuvid.h>

#include <exception>
#include <limits>
#include <stdexcept>
#include <string>

namespace fw3::transfer::remote {
namespace {

using Microsoft::WRL::ComPtr;

void check(CUresult result, const char* operation) {
    if (result != CUDA_SUCCESS)
        throw std::runtime_error(std::string(operation) + " (CUDA " + std::to_string(result) + ")");
}

class Library {
public:
    explicit Library(const wchar_t* name) : handle_(LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        if (!handle_) throw std::runtime_error("NVIDIA video decoder driver unavailable");
    }
    ~Library() { FreeLibrary(handle_); }
    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;

    template<class Fn> Fn* get(const char* name) const {
        const auto address = GetProcAddress(handle_, name);
        if (!address) throw std::runtime_error(std::string("NVIDIA driver entry point unavailable: ") + name);
        return reinterpret_cast<Fn*>(address);
    }
private:
    HMODULE handle_;
};

} // namespace

struct VideoDecoder::State {
    Library cuda{L"nvcuda.dll"}, cuvid{L"nvcuvid.dll"};
    tcuCtxPushCurrent_v2* push = cuda.get<tcuCtxPushCurrent_v2>("cuCtxPushCurrent_v2");
    tcuCtxPopCurrent_v2* pop = cuda.get<tcuCtxPopCurrent_v2>("cuCtxPopCurrent_v2");
    tcuDevicePrimaryCtxRelease* release = cuda.get<tcuDevicePrimaryCtxRelease>("cuDevicePrimaryCtxRelease_v2");
    tcuGraphicsUnregisterResource* unregister = cuda.get<tcuGraphicsUnregisterResource>("cuGraphicsUnregisterResource");
    tcuGraphicsMapResources* mapResources = cuda.get<tcuGraphicsMapResources>("cuGraphicsMapResources");
    tcuGraphicsUnmapResources* unmapResources = cuda.get<tcuGraphicsUnmapResources>("cuGraphicsUnmapResources");
    tcuGraphicsSubResourceGetMappedArray* mappedArray =
        cuda.get<tcuGraphicsSubResourceGetMappedArray>("cuGraphicsSubResourceGetMappedArray");
    tcuMemcpy2D_v2* copy = cuda.get<tcuMemcpy2D_v2>("cuMemcpy2D_v2");
    tcuvidParseVideoData* parse = cuvid.get<tcuvidParseVideoData>("cuvidParseVideoData");
    tcuvidCreateDecoder* createDecoder = cuvid.get<tcuvidCreateDecoder>("cuvidCreateDecoder");
    tcuvidDestroyDecoder* destroyDecoder = cuvid.get<tcuvidDestroyDecoder>("cuvidDestroyDecoder");
    tcuvidDestroyVideoParser* destroyParser = cuvid.get<tcuvidDestroyVideoParser>("cuvidDestroyVideoParser");
    tcuvidDecodePicture* decodePicture = cuvid.get<tcuvidDecodePicture>("cuvidDecodePicture");
    tcuvidMapVideoFrame* mapFrame = cuvid.get<tcuvidMapVideoFrame>("cuvidMapVideoFrame64");
    tcuvidUnmapVideoFrame* unmapFrame = cuvid.get<tcuvidUnmapVideoFrame>("cuvidUnmapVideoFrame64");
    CUdevice gpu{};
    CUcontext context{};
    CUvideoparser parser{};
    CUvideodecoder decoder{};
    std::array<ComPtr<ID3D11Texture2D>, 3> surface;
    std::array<CUgraphicsResource, 3> resources{};
    std::uint32_t width{}, height{};
    bool hevc{};
    std::exception_ptr failure;
    bool presented{};

    struct CurrentContext {
        State& owner;
        explicit CurrentContext(State& state) : owner(state) { check(owner.push(owner.context), "Activate CUDA context"); }
        ~CurrentContext() { CUcontext previous{}; owner.pop(&previous); }
    };

    ~State() {
        if (!context) return;
        if (push(context) == CUDA_SUCCESS) {
            if (parser) destroyParser(parser);
            if (decoder) destroyDecoder(decoder);
            for (const auto resource : resources) if (resource) unregister(resource);
            CUcontext previous{};
            pop(&previous);
        }
        release(gpu);
    }

    static int CUDAAPI sequence(void* context, CUVIDEOFORMAT* format) noexcept {
        auto& state = *static_cast<State*>(context);
        try {
            const auto& area = format->display_area;
            const auto codec = state.hevc ? cudaVideoCodec_HEVC : cudaVideoCodec_H264;
            const auto chroma = state.hevc ? cudaVideoChromaFormat_444 : cudaVideoChromaFormat_420;
            if (format->codec != codec || format->chroma_format != chroma ||
                format->bit_depth_luma_minus8 != 0 || format->bit_depth_chroma_minus8 != 0 ||
                area.left < 0 || area.top < 0 || area.right - area.left != static_cast<int>(state.width) ||
                area.bottom - area.top != static_cast<int>(state.height) ||
                format->coded_width > state.width + 63 || format->coded_height > state.height + 63)
                throw std::runtime_error("Video stream does not match the negotiated display mode");
            if (state.decoder) return 1;
            CUVIDDECODECREATEINFO init{};
            init.ulWidth = format->coded_width;
            init.ulHeight = format->coded_height;
            init.display_area = {static_cast<short>(area.left), static_cast<short>(area.top),
                                 static_cast<short>(area.right), static_cast<short>(area.bottom)};
            init.ulNumDecodeSurfaces = format->min_num_decode_surfaces;
            init.CodecType = codec;
            init.ChromaFormat = chroma;
            init.OutputFormat = state.hevc ? cudaVideoSurfaceFormat_YUV444 : cudaVideoSurfaceFormat_NV12;
            init.ulTargetWidth = state.width;
            init.ulTargetHeight = state.height;
            init.ulNumOutputSurfaces = 1;
            init.DeinterlaceMode = cudaVideoDeinterlaceMode_Weave;
            check(state.createDecoder(&state.decoder, &init), state.hevc ? "Create HEVC decoder" : "Create H.264 decoder");
            return static_cast<int>(init.ulNumDecodeSurfaces);
        } catch (...) { state.failure = std::current_exception(); return 0; }
    }

    static int CUDAAPI decode(void* context, CUVIDPICPARAMS* parameters) noexcept {
        auto& state = *static_cast<State*>(context);
        try { check(state.decodePicture(state.decoder, parameters), "Decode remote video picture"); return 1; }
        catch (...) { state.failure = std::current_exception(); return 0; }
    }

    static int CUDAAPI display(void* context, CUVIDPARSERDISPINFO* info) noexcept {
        auto& state = *static_cast<State*>(context);
        if (!info) return 1;
        try {
            CUVIDPROCPARAMS process{};
            process.progressive_frame = info->progressive_frame;
            process.top_field_first = info->top_field_first;
            process.unpaired_field = 1;
            unsigned long long decoded{};
            unsigned int pitch{};
            check(state.mapFrame(state.decoder, info->picture_index, &decoded, &pitch, &process), "Map decoded frame");
            struct ReleaseFrame {
                State& state;
                unsigned long long frame;
                ~ReleaseFrame() { state.unmapFrame(state.decoder, frame); }
            } releaseFrame{state, decoded};
            const unsigned count = state.hevc ? 3 : 2;
            check(state.mapResources(count, state.resources.data(), nullptr), "Map D3D11 output planes");
            struct ReleaseResources {
                State& state;
                unsigned count;
                ~ReleaseResources() { state.unmapResources(count, state.resources.data(), nullptr); }
            } releaseResources{state, count};
            for (unsigned plane = 0; plane < count; ++plane) {
                CUDA_MEMCPY2D region{};
                region.srcMemoryType = CU_MEMORYTYPE_DEVICE;
                region.srcDevice = decoded + static_cast<std::size_t>(pitch) * state.height * plane;
                region.srcPitch = pitch;
                region.dstMemoryType = CU_MEMORYTYPE_ARRAY;
                region.WidthInBytes = state.width;
                region.Height = !state.hevc && plane ? state.height / 2 : state.height;
                check(state.mappedArray(&region.dstArray, state.resources[plane], 0, 0), "Get D3D11 output plane");
                check(state.copy(&region), "Copy decoded plane on GPU");
            }
            state.presented = true;
            return 1;
        } catch (...) { state.failure = std::current_exception(); return 0; }
    }
};

VideoDecoder::VideoDecoder(ID3D11Device& device, std::uint32_t width, std::uint32_t height, Codec codec)
    : state_(std::make_unique<State>()) {
    if (!width || !height || width % 2 || height % 2 || width > 7680 || height > 4320)
        throw std::invalid_argument("Invalid remote video decoder size");
    auto& state = *state_;
    state.width = width;
    state.height = height;
    state.hevc = codec == Codec::hevc;
    const auto initialize = state.cuda.get<tcuInit>("cuInit");
    check(initialize(0), "Initialize CUDA");
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(device.QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter)))
        throw std::runtime_error("Cannot find the renderer's DXGI adapter");
    check(state.cuda.get<tcuD3D11GetDevice>("cuD3D11GetDevice")(&state.gpu, adapter.Get()), "Find NVIDIA rendering GPU");
    check(state.cuda.get<tcuDevicePrimaryCtxRetain>("cuDevicePrimaryCtxRetain")(&state.context, state.gpu),
          "Open CUDA context");
    State::CurrentContext current(state);
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_R8_UNORM;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const auto registerResource = state.cuda.get<tcuGraphicsD3D11RegisterResource>("cuGraphicsD3D11RegisterResource");
    const unsigned count = state.hevc ? 3 : 2;
    for (unsigned i = 0; i < count; ++i) {
        if (!state.hevc && i) {
            desc.Width = width / 2;
            desc.Height = height / 2;
            desc.Format = DXGI_FORMAT_R8G8_UNORM;
        }
        if (FAILED(device.CreateTexture2D(&desc, nullptr, &state.surface[i])))
            throw std::runtime_error("Cannot create D3D11 decoder output plane");
        check(registerResource(&state.resources[i], state.surface[i].Get(), 0), "Register D3D11 decoder output plane");
    }
    CUVIDPARSERPARAMS config{};
    config.CodecType = state.hevc ? cudaVideoCodec_HEVC : cudaVideoCodec_H264;
    config.ulMaxNumDecodeSurfaces = 1;
    config.pUserData = &state;
    config.pfnSequenceCallback = State::sequence;
    config.pfnDecodePicture = State::decode;
    config.pfnDisplayPicture = State::display;
    check(state.cuvid.get<tcuvidCreateVideoParser>("cuvidCreateVideoParser")(&state.parser, &config),
          "Create remote video parser");
}

VideoDecoder::~VideoDecoder() = default;

bool VideoDecoder::decode(std::span<const std::byte> accessUnit) {
    auto& state = *state_;
    if (accessUnit.empty() || accessUnit.size() > std::numeric_limits<tcu_ulong>::max())
        throw std::invalid_argument("Invalid video access unit length");
    State::CurrentContext current(state);
    CUVIDSOURCEDATAPACKET packet{};
    packet.payload = reinterpret_cast<const unsigned char*>(accessUnit.data());
    packet.payload_size = static_cast<tcu_ulong>(accessUnit.size());
    packet.flags = CUVID_PKT_ENDOFPICTURE;
    state.presented = false;
    const auto result = state.parse(state.parser, &packet);
    if (state.failure) std::rethrow_exception(state.failure);
    check(result, "Parse remote video access unit");
    return state.presented;
}

std::array<ID3D11Texture2D*, 3> VideoDecoder::planes() const {
    return {state_->surface[0].Get(), state_->surface[1].Get(), state_->surface[2].Get()};
}

} // namespace fw3::transfer::remote
