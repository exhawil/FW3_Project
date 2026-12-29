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
#include <vector>

#if NVDECAPI_MAJOR_VERSION > 13 || (NVDECAPI_MAJOR_VERSION == 13 && NVDECAPI_MINOR_VERSION >= 1)
#define FW3_NVDEC_OPAQUE_OUTPUT
#endif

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
        const auto address = optional<Fn>(name);
        if (!address) throw std::runtime_error(std::string("NVIDIA driver entry point unavailable: ") + name);
        return address;
    }
    template<class Fn> Fn* optional(const char* name) const noexcept {
        return reinterpret_cast<Fn*>(GetProcAddress(handle_, name));
    }
private:
    HMODULE handle_;
};

#ifdef FW3_NVDEC_OPAQUE_OUTPUT
struct OpaqueOutput {
    tcuArray3DCreate* createArray;
    tcuArrayDestroy* destroyArray;
    tcuArrayGetPlane* getPlane;
    tcuMemcpy2DAsync_v2* copy;
    tcuStreamSynchronize* sync;
    tcuEventCreate* createEvent;
    tcuEventDestroy_v2* destroyEvent;
    tcuEventRecord* recordEvent;
    tcuEventSynchronize* waitEvent;
    CUevent completed{};
    tcuStreamDestroy_v2* destroyStream;
    tcuvidRegisterDecodeSurfaces* registerSurfaces;
    tcuvidDecodePictureAsync* decode;
    CUstream stream{};
    std::vector<CUarray> arrays;
    std::vector<std::array<CUarray, 2>> planes;
    unsigned left{}, top{};

    OpaqueOutput(const Library& cuda, const Library& cuvid)
        : createArray(cuda.get<tcuArray3DCreate>("cuArray3DCreate_v2")), destroyArray(cuda.get<tcuArrayDestroy>("cuArrayDestroy")),
          getPlane(cuda.get<tcuArrayGetPlane>("cuArrayGetPlane")), copy(cuda.get<tcuMemcpy2DAsync_v2>("cuMemcpy2DAsync_v2")),
          sync(cuda.get<tcuStreamSynchronize>("cuStreamSynchronize")),
          createEvent(cuda.get<tcuEventCreate>("cuEventCreate")),
          destroyEvent(cuda.get<tcuEventDestroy_v2>("cuEventDestroy_v2")),
          recordEvent(cuda.get<tcuEventRecord>("cuEventRecord")),
          waitEvent(cuda.get<tcuEventSynchronize>("cuEventSynchronize")),
          destroyStream(cuda.get<tcuStreamDestroy_v2>("cuStreamDestroy_v2")),
          registerSurfaces(cuvid.get<tcuvidRegisterDecodeSurfaces>("cuvidRegisterDecodeSurfaces")),
          decode(cuvid.get<tcuvidDecodePictureAsync>("cuvidDecodePictureAsync")) {
        check(cuda.get<tcuStreamCreate>("cuStreamCreate")(&stream, CU_STREAM_NON_BLOCKING), "Create NVDEC output stream");
    }

    // Without a draw to order the GPU work, bound the queue without CPU spinning.
    void wait() {
        if (!completed)
            check(createEvent(&completed, CU_EVENT_BLOCKING_SYNC | CU_EVENT_DISABLE_TIMING), "Create NVDEC fence");
        check(recordEvent(completed, stream), "Record NVDEC fence");
        check(waitEvent(completed), "Wait for NVDEC fence");
    }

    void register_arrays(CUvideodecoder decoder, const CUVIDDECODECREATEINFO& format) {
        arrays.resize(format.ulNumDecodeSurfaces);
        planes.resize(arrays.size());
        left = static_cast<unsigned>(format.display_area.left);
        top = static_cast<unsigned>(format.display_area.top);
        CUDA_ARRAY3D_DESCRIPTOR desc{};
        desc.Width = format.ulWidth;
        desc.Height = format.ulHeight;
        desc.Format = CU_AD_FORMAT_NV12;
        desc.NumChannels = 3;
        desc.Flags = CUDA_ARRAY3D_VIDEO_ENCODE_DECODE | CUDA_ARRAY3D_SURFACE_LDST;
        for (std::size_t i = 0; i < arrays.size(); ++i) {
            check(createArray(&arrays[i], &desc), "Create NVDEC output surface");
            for (unsigned plane = 0; plane < 2; ++plane)
                check(getPlane(&planes[i][plane], arrays[i], plane), "Get NVDEC output plane");
        }
        CUVIDREGISTERDECODESURFACESINFO surfaces{};
        surfaces.ulNumDecodeSurfaces = static_cast<unsigned>(arrays.size());
        surfaces.pDecodeSurfaces = arrays.data();
        check(registerSurfaces(decoder, &surfaces), "Register NVDEC output surfaces");
    }

    void release_arrays() noexcept {
        for (auto array : arrays) if (array) destroyArray(array);
        arrays.clear();
        planes.clear();
    }

    void close() noexcept {
        release_arrays();
        if (completed) destroyEvent(completed);
        destroyStream(stream);
    }
};
#endif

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
    struct SequenceLayout {
        unsigned width{}, height{};
        std::array<int, 4> crop{};
        bool operator==(const SequenceLayout&) const = default;
    };
    SequenceLayout layout;
    unsigned decodeSurfaces{};
    std::array<ComPtr<ID3D11Texture2D>, 2> surface;
    std::array<CUgraphicsResource, 2> resources{};
    unsigned mappedPlanes{};
    CUstream mappedStream{};
    unsigned long long mappedFrame{};
    std::uint32_t width{}, height{};
#ifdef FW3_NVDEC_OPAQUE_OUTPUT
    std::unique_ptr<OpaqueOutput> opaque;
#endif
    std::exception_ptr failure;
    bool presented{}, prepareOutput{};

    struct CurrentContext {
        State& owner;
        explicit CurrentContext(State& state) : owner(state) { check(owner.push(owner.context), "Activate CUDA context"); }
        ~CurrentContext() { CUcontext previous{}; owner.pop(&previous); }
    };

    ~State() {
        // The bitstream parser is independent of the GPU context, which may already be unavailable.
        if (parser) destroyParser(parser);
        if (!context) return;
        if (push(context) == CUDA_SUCCESS) {
            release_display();
            if (decoder) destroyDecoder(decoder);
#ifdef FW3_NVDEC_OPAQUE_OUTPUT
            if (opaque) opaque->close();
#endif
            for (const auto resource : resources) if (resource) unregister(resource);
            CUcontext previous{};
            pop(&previous);
        }
        release(gpu);
    }

    CUresult unmap_output() noexcept {
        if (!mappedPlanes) return CUDA_SUCCESS;
        const auto status = unmapResources(mappedPlanes, resources.data(), mappedStream);
        if (status == CUDA_SUCCESS) mappedPlanes = 0;
        return status;
    }

    CUresult unmap_frame() noexcept {
        if (!mappedFrame) return CUDA_SUCCESS;
        const auto status = unmapFrame(decoder, mappedFrame);
        if (status == CUDA_SUCCESS) mappedFrame = 0;
        return status;
    }

    void release_display() noexcept {
        unmap_output();
        unmap_frame();
#ifdef FW3_NVDEC_OPAQUE_OUTPUT
        if (opaque) opaque->sync(opaque->stream);
#endif
    }

    bool opaque_output() const noexcept {
#ifdef FW3_NVDEC_OPAQUE_OUTPUT
        return opaque != nullptr;
#else
        return false;
#endif
    }

    static int CUDAAPI sequence(void* context, CUVIDEOFORMAT* format) noexcept {
        auto& state = *static_cast<State*>(context);
        if (state.failure) return 0;
        try {
            const auto& area = format->display_area;
            const auto codec = cudaVideoCodec_H264;
            const auto chroma = cudaVideoChromaFormat_420;
            if (format->codec != codec || format->chroma_format != chroma ||
                format->bit_depth_luma_minus8 != 0 || format->bit_depth_chroma_minus8 != 0 ||
                format->coded_width > state.width + 63 || format->coded_height > state.height + 63 ||
                area.left < 0 || area.top < 0 || area.right <= area.left || area.bottom <= area.top ||
                static_cast<unsigned>(area.right) > format->coded_width ||
                static_cast<unsigned>(area.bottom) > format->coded_height ||
                static_cast<unsigned>(area.right - area.left) != state.width ||
                static_cast<unsigned>(area.bottom - area.top) != state.height)
                throw std::runtime_error("Video stream does not match the negotiated display mode");
            const SequenceLayout next{format->coded_width, format->coded_height,
                                      {area.left, area.top, area.right, area.bottom}};
            if (state.decoder) {
                if (next == state.layout && format->min_num_decode_surfaces <= state.decodeSurfaces)
                    return static_cast<int>(state.decodeSurfaces);
#ifdef FW3_NVDEC_OPAQUE_OUTPUT
                if (state.opaque) check(state.opaque->sync(state.opaque->stream), "Finish NVDEC output before a sequence change");
#endif
                check(state.destroyDecoder(state.decoder), "Replace NVDEC decoder after a sequence change");
                state.decoder = {};
#ifdef FW3_NVDEC_OPAQUE_OUTPUT
                if (state.opaque) state.opaque->release_arrays();
#endif
            }
            CUVIDDECODECREATEINFO init{};
            init.ulWidth = format->coded_width;
            init.ulHeight = format->coded_height;
            init.display_area = {static_cast<short>(area.left), static_cast<short>(area.top),
                                 static_cast<short>(area.right), static_cast<short>(area.bottom)};
            init.ulNumDecodeSurfaces = format->min_num_decode_surfaces;
            init.CodecType = codec;
            init.ChromaFormat = chroma;
            init.OutputFormat = cudaVideoSurfaceFormat_NV12;
            init.ulTargetWidth = state.width;
            init.ulTargetHeight = state.height;
            init.ulNumOutputSurfaces = 1;
            init.DeinterlaceMode = cudaVideoDeinterlaceMode_Weave;
#ifdef FW3_NVDEC_OPAQUE_OUTPUT
            if (state.opaque) {
                if (area.left % 2 || area.top % 2)
                    throw std::runtime_error("Unaligned NV12 display crop");
                init.OutputFormat = cudaVideoSurfaceFormat_NV12_Opaque;
                init.ulTargetWidth = init.ulWidth;
                init.ulTargetHeight = init.ulHeight;
                init.ulNumOutputSurfaces = 0;
            }
#endif
            check(state.createDecoder(&state.decoder, &init), "Create H.264 decoder");
            state.layout = next;
            state.decodeSurfaces = format->min_num_decode_surfaces;
#ifdef FW3_NVDEC_OPAQUE_OUTPUT
            if (state.opaque) state.opaque->register_arrays(state.decoder, init);
#endif
            return static_cast<int>(init.ulNumDecodeSurfaces);
        } catch (...) { state.failure = std::current_exception(); return 0; }
    }

    static int CUDAAPI decode(void* context, CUVIDPICPARAMS* parameters) noexcept {
        auto& state = *static_cast<State*>(context);
        if (state.failure) return 0;
        try {
#ifdef FW3_NVDEC_OPAQUE_OUTPUT
            if (state.opaque) {
                check(state.opaque->decode(state.decoder, parameters, state.opaque->stream), "Decode into NVDEC output surface");
                return 1;
            }
#endif
            check(state.decodePicture(state.decoder, parameters), "Decode remote video picture");
            return 1;
        }
        catch (...) { state.failure = std::current_exception(); return 0; }
    }

    void copy_to_display(std::span<const CUDA_MEMCPY2D> copies, CUstream stream = nullptr) {
        const auto count = static_cast<unsigned>(copies.size());
        check(mapResources(count, resources.data(), stream), "Map D3D11 output planes");
        mappedPlanes = count;
        mappedStream = stream;
        for (unsigned plane = 0; plane < count; ++plane) {
            auto region = copies[plane];
            region.dstMemoryType = CU_MEMORYTYPE_ARRAY;
            check(mappedArray(&region.dstArray, resources[plane], 0, 0), "Get D3D11 output plane");
#ifdef FW3_NVDEC_OPAQUE_OUTPUT
            if (stream) check(opaque->copy(&region, stream), "Copy NVDEC output plane on GPU");
            else
#endif
                check(copy(&region), "Copy decoded plane on GPU");
        }
        check(unmap_output(), "Unmap D3D11 output planes");
    }

    static int CUDAAPI display(void* context, CUVIDPARSERDISPINFO* info) noexcept {
        auto& state = *static_cast<State*>(context);
        if (state.failure) return 0;
        if (!info) return 1;
        try {
#ifdef FW3_NVDEC_OPAQUE_OUTPUT
            if (auto* opaque = state.opaque.get()) {
                const auto& planes = opaque->planes.at(static_cast<std::size_t>(info->picture_index));
                if (state.prepareOutput) {
                    std::array<CUDA_MEMCPY2D, 2> copies{};
                    for (unsigned plane = 0; plane < copies.size(); ++plane) {
                        auto& region = copies[plane];
                        const auto rowStep = plane ? 2u : 1u;
                        region.srcMemoryType = CU_MEMORYTYPE_ARRAY;
                        region.srcArray = planes[plane];
                        region.srcXInBytes = opaque->left;
                        region.srcY = opaque->top / rowStep;
                        region.WidthInBytes = state.width;
                        region.Height = state.height / rowStep;
                    }
                    // cuGraphicsUnmapResources orders both plane copies before subsequent D3D11 draws.
                    state.copy_to_display(copies, opaque->stream);
                } else {
                    opaque->wait();
                }
                state.presented = state.prepareOutput;
                return 1;
            }
#endif
            CUVIDPROCPARAMS process{};
            process.progressive_frame = info->progressive_frame;
            process.top_field_first = info->top_field_first;
            process.unpaired_field = 1;
            unsigned long long decoded{};
            unsigned int pitch{};
            check(state.mapFrame(state.decoder, info->picture_index, &decoded, &pitch, &process), "Map decoded frame");
            state.mappedFrame = decoded;
            // Mapping waits for NVDEC. Keep that wait on this frame even when the
            // renderer does not need the output, so it does not land on a later frame.
            if (!state.prepareOutput) {
                check(state.unmap_frame(), "Unmap decoded frame");
                return 1;
            }
            const auto count = state.surface.size();
            std::array<CUDA_MEMCPY2D, 2> copies{};
            for (unsigned plane = 0; plane < count; ++plane) {
                auto& region = copies[plane];
                region.srcMemoryType = CU_MEMORYTYPE_DEVICE;
                region.srcDevice = decoded + static_cast<std::size_t>(pitch) * state.height * plane;
                region.srcPitch = pitch;
                region.WidthInBytes = state.width;
                region.Height = plane ? state.height / 2 : state.height;
            }
            state.copy_to_display(std::span(copies).first(count));
            check(state.unmap_frame(), "Unmap decoded frame");
            state.presented = true;
            return 1;
        } catch (...) { state.failure = std::current_exception(); return 0; }
    }
};

VideoDecoder::VideoDecoder(ID3D11Device& device, std::uint32_t width, std::uint32_t height)
    : state_(std::make_unique<State>()) {
    if (!width || !height || width % 2 || height % 2 || width > 7680 || height > 4320)
        throw std::invalid_argument("Invalid remote video decoder size");
    auto& state = *state_;
    state.width = width;
    state.height = height;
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
#ifdef FW3_NVDEC_OPAQUE_OUTPUT
    if (const auto getCaps = state.cuvid.optional<tcuvidGetDecoderCaps>("cuvidGetDecoderCaps")) {
        CUVIDDECODECAPS caps{};
        caps.eCodecType = cudaVideoCodec_H264;
        caps.eChromaFormat = cudaVideoChromaFormat_420;
        const auto opaqueFormat = cudaVideoSurfaceFormat_NV12_Opaque;
        if (getCaps(&caps) == CUDA_SUCCESS && caps.bIsSupported &&
            width >= caps.nMinWidth && width <= caps.nMaxWidth && height >= caps.nMinHeight && height <= caps.nMaxHeight &&
            ((width + 15) / 16) * ((height + 15) / 16) <= caps.nMaxMBCount &&
            (caps.nOutputFormatMask & (1u << opaqueFormat))) {
            try { state.opaque = std::make_unique<OpaqueOutput>(state.cuda, state.cuvid); }
            catch (const std::runtime_error&) { /* The driver cannot initialize registered output surfaces. */ }
        }
    }
#endif
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_R8_UNORM;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const auto registerResource = state.cuda.get<tcuGraphicsD3D11RegisterResource>("cuGraphicsD3D11RegisterResource");
    const auto count = state.surface.size();
    for (unsigned i = 0; i < count; ++i) {
        if (i == 1) {
            desc.Width = width / 2;
            desc.Height = height / 2;
            desc.Format = DXGI_FORMAT_R8G8_UNORM;
        }
        if (FAILED(device.CreateTexture2D(&desc, nullptr, &state.surface[i])))
            throw std::runtime_error("Cannot create D3D11 decoder output plane");
        check(registerResource(&state.resources[i], state.surface[i].Get(), 0), "Register D3D11 decoder output plane");
    }
    CUVIDPARSERPARAMS config{};
    config.CodecType = cudaVideoCodec_H264;
    config.ulMaxNumDecodeSurfaces = 1;
    config.pUserData = &state;
    config.pfnSequenceCallback = State::sequence;
    config.pfnDecodePicture = State::decode;
    config.pfnDisplayPicture = State::display;
    check(state.cuvid.get<tcuvidCreateVideoParser>("cuvidCreateVideoParser")(&state.parser, &config),
          "Create remote video parser");
}

VideoDecoder::~VideoDecoder() = default;

bool VideoDecoder::decode(std::span<const std::byte> accessUnit, bool prepareOutput) {
    auto& state = *state_;
    if (state.failure) std::rethrow_exception(state.failure);
    if (accessUnit.empty() || accessUnit.size() > std::numeric_limits<tcu_ulong>::max())
        throw std::invalid_argument("Invalid video access unit length");
    State::CurrentContext current(state);
    CUVIDSOURCEDATAPACKET packet{};
    packet.payload = reinterpret_cast<const unsigned char*>(accessUnit.data());
    packet.payload_size = static_cast<tcu_ulong>(accessUnit.size());
    packet.flags = CUVID_PKT_ENDOFPICTURE;
    state.presented = false;
    state.prepareOutput = prepareOutput;
    const auto result = state.parse(state.parser, &packet);
    if (state.failure || result != CUDA_SUCCESS) {
        state.release_display();
        if (state.failure) std::rethrow_exception(state.failure);
        check(result, "Parse remote video access unit");
    }
    return state.presented;
}

std::array<ID3D11Texture2D*, 2> VideoDecoder::planes() const {
    return {state_->surface[0].Get(), state_->surface[1].Get()};
}

void VideoDecoder::wait_for_output() {
#ifdef FW3_NVDEC_OPAQUE_OUTPUT
    if (state_->opaque) {
        State::CurrentContext current(*state_);
        state_->opaque->wait();
    }
#endif
}

bool VideoDecoder::uses_opaque_output() const noexcept { return state_->opaque_output(); }

} // namespace fw3::transfer::remote
