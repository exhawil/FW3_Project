#include "remote_nvidia_video.hpp"

#include <d3d11_4.h>
#include <dxgi.h>
#include <wrl/client.h>
#include <bit>

#if defined(FW3_NVIDIA_FRUC) || defined(FW3_NVIDIA_VSR)
#include "../FW3 UI_Core/Fw3Data.hpp"
#include "transfer.hpp"
#endif
#ifdef FW3_NVIDIA_FRUC
#include <NvOFFRUC.h>
#endif
#ifdef FW3_NVIDIA_VSR
#include <nvsdk_ngx_helpers_vsr.h>
#include <mutex>
#endif

namespace fw3::transfer::remote {
namespace {
using Microsoft::WRL::ComPtr;

#if defined(FW3_NVIDIA_FRUC) || defined(FW3_NVIDIA_VSR)
using File = std::unique_ptr<void, decltype(&CloseHandle)>;

File verified_file(const std::filesystem::path& path, std::uint64_t bytes, std::string_view expected) {
    const auto raw = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (raw == INVALID_HANDLE_VALUE) return {nullptr, CloseHandle};
    File file(raw, CloseHandle);
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(file.get(), &length) || length.QuadPart != static_cast<LONGLONG>(bytes))
        return {nullptr, CloseHandle};
    try {
        const auto digest = file_sha256_handle(file.get(), bytes, {});
        constexpr char hex[] = "0123456789abcdef";
        for (size_t i = 0; i < digest.size(); ++i) {
            const auto byte = static_cast<unsigned char>(digest[i]);
            if (expected[i * 2] != hex[byte >> 4] || expected[i * 2 + 1] != hex[byte & 15])
                return {nullptr, CloseHandle};
        }
    } catch (const Error&) { return {nullptr, CloseHandle}; }
    return file;
}

ComPtr<IDXGIAdapter> nvidia_adapter(ID3D11Device& device) {
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC description{};
    if (FAILED(device.QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter)) ||
        FAILED(adapter->GetDesc(&description)) || description.VendorId != 0x10de) return {};
    return adapter;
}
#endif

#ifdef FW3_NVIDIA_FRUC
using Module = std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)>;

template<class Function>
Function symbol(HMODULE module, const char* name) {
    // GetProcAddress is the Windows ABI for dynamically resolving a typed vendor export.
    const auto address = GetProcAddress(module, name);
    static_assert(sizeof(Function) == sizeof(address));
    return std::bit_cast<Function>(address);
}

bool supports_offruc(ID3D11Device& device) {
    const auto adapter = nvidia_adapter(device);
    if (!adapter) return false;
    const Module cuda(LoadLibraryExW(L"nvcuda.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), FreeLibrary);
    if (!cuda) return false;
    const auto init = symbol<int(WINAPI*)(unsigned)>(cuda.get(), "cuInit");
    const auto deviceForAdapter = symbol<int(WINAPI*)(int*, IDXGIAdapter*)>(cuda.get(), "cuD3D11GetDevice");
    const auto getAttribute = symbol<int(WINAPI*)(int*, int, int)>(cuda.get(), "cuDeviceGetAttribute");
    constexpr int computeCapabilityMajor = 75;
    int ordinal{}, major{};
    // Optical Flow SDK 5.0 covers Turing, Ampere and Ada. Blackwell uses a different SDK.
    return init && deviceForAdapter && getAttribute && init(0) == 0 &&
        deviceForAdapter(&ordinal, adapter.Get()) == 0 &&
        getAttribute(&major, computeCapabilityMajor, ordinal) == 0 && (major == 7 || major == 8);
}
#endif

#ifdef FW3_NVIDIA_VSR
std::mutex ngxLock;
#endif
}

struct NvidiaInterpolation::State {
#ifdef FW3_NVIDIA_FRUC
    Module cuda{nullptr, FreeLibrary}, module{nullptr, FreeLibrary};
    PtrToFuncNvOFFRUCProcess process{};
    PtrToFuncNvOFFRUCUnregisterResource unregister{};
    PtrToFuncNvOFFRUCDestroy destroy{};
    ComPtr<ID3D11DeviceContext4> context;
    ComPtr<ID3D11Fence> fence;
    std::array<ComPtr<ID3D11Texture2D>, 3> textures;
    NvOFFRUCHandle handle{};
    bool registered{};
    std::uint64_t sync{}, frames{};

    ~State() {
        if (registered) {
            NvOFFRUC_UNREGISTER_RESOURCE_PARAM parameters{};
            parameters.uiCount = static_cast<std::uint32_t>(textures.size());
            for (size_t i = 0; i < textures.size(); ++i) parameters.pArrResource[i] = textures[i].Get();
            unregister(handle, &parameters);
        }
        if (handle) destroy(handle);
    }
#endif
};

NvidiaInterpolation::NvidiaInterpolation(std::unique_ptr<State> state) : state_(std::move(state)) {}
NvidiaInterpolation::~NvidiaInterpolation() = default;

std::unique_ptr<NvidiaInterpolation> NvidiaInterpolation::open(ID3D11Device& device, DisplaySize size) {
#ifdef FW3_NVIDIA_FRUC
    // At 4K the SDK can consume the frame's entire playout budget on the RTX 3070 Ti.
    if (static_cast<std::uint64_t>(size.width) * size.height > 1920ull * 1080) return {};
    ComPtr<ID3D11Device5> device5;
    ComPtr<ID3D11DeviceContext> context;
    device.GetImmediateContext(&context);
    auto state = std::make_unique<State>();
    if (!supports_offruc(device) || FAILED(device.QueryInterface(IID_PPV_ARGS(&device5))) ||
        FAILED(context.As(&state->context)) ||
        FAILED(device5->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&state->fence)))) return {};
    const auto root = data::directory(L"FW3 Transfer");
    if (root.empty()) return {};
    const auto folder = root / L"Nvidia Tools" / L"Optical Flow 5.0.7";
    const auto cuda = folder / L"cudart64_110.dll";
    const auto library = folder / L"NvOFFRUC.dll";
    const auto validCuda = verified_file(cuda, 466488,
        "edc35e7d0fa3f257bbedfa7888911080c5696acdd40b6187b6dd0173f20759ad");
    const auto validLibrary = verified_file(library, 783416,
        "5a0b6701d30709e25e7e5b92ca46b18aab1459160cecd4f629872369d85c8b0a");
    if (!validCuda || !validLibrary) return {};
    constexpr DWORD search = LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32;
    state->cuda.reset(LoadLibraryExW(cuda.c_str(), nullptr, search));
    if (!state->cuda) return {};
    state->module.reset(LoadLibraryExW(library.c_str(), nullptr, search));
    if (!state->module) return {};
    const auto create = symbol<PtrToFuncNvOFFRUCCreate>(state->module.get(), CreateProcName);
    const auto registerResources = symbol<PtrToFuncNvOFFRUCRegisterResource>(state->module.get(), RegisterResourceProcName);
    state->unregister = symbol<PtrToFuncNvOFFRUCUnregisterResource>(state->module.get(), UnregisterResourceProcName);
    state->destroy = symbol<PtrToFuncNvOFFRUCDestroy>(state->module.get(), DestroyProcName);
    state->process = symbol<PtrToFuncNvOFFRUCProcess>(state->module.get(), ProcessProcName);
    if (!create || !registerResources || !state->process || !state->unregister || !state->destroy) return {};
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = size.width;
    desc.Height = size.height;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    NvOFFRUC_REGISTER_RESOURCE_PARAM resources{};
    resources.uiCount = static_cast<std::uint32_t>(state->textures.size());
    resources.pD3D11FenceObj = state->fence.Get();
    for (size_t i = 0; i < state->textures.size(); ++i) {
        if (FAILED(device.CreateTexture2D(&desc, nullptr, &state->textures[i]))) return {};
        resources.pArrResource[i] = state->textures[i].Get();
    }
    NvOFFRUC_CREATE_PARAM parameters{};
    parameters.uiWidth = size.width;
    parameters.uiHeight = size.height;
    parameters.pDevice = device5.Get();
    parameters.eResourceType = DirectX11Resource;
    parameters.eSurfaceFormat = ARGBSurface;
    if (create(&parameters, &state->handle) != NvOFFRUC_SUCCESS ||
        registerResources(state->handle, &resources) != NvOFFRUC_SUCCESS) return {};
    state->registered = true;
    return std::unique_ptr<NvidiaInterpolation>(new NvidiaInterpolation(std::move(state)));
#else
    (void)device;
    (void)size;
    return {};
#endif
}

NvidiaInterpolation::Result NvidiaInterpolation::submit(ID3D11Texture2D& source, bool interpolate) {
#ifdef FW3_NVIDIA_FRUC
    auto& s = *state_;
    auto* input = s.textures[s.frames % 2].Get();
    s.context->CopyResource(input, &source);
    if (FAILED(s.context->Signal(s.fence.Get(), ++s.sync))) return Result::failed;
    s.context->Flush();
    NvOFFRUC_PROCESS_IN_PARAMS in{};
    in.stFrameDataInput.pFrame = input;
    in.stFrameDataInput.nTimeStamp = static_cast<double>(++s.frames);
    in.uSyncWait.FenceWaitValue.uiFenceValueToWaitOn = s.sync;
    in.bSkipWarp = !interpolate;
    bool repeated{};
    NvOFFRUC_PROCESS_OUT_PARAMS out{};
    out.stFrameDataOutput.pFrame = s.textures.back().Get();
    out.stFrameDataOutput.nTimeStamp = in.stFrameDataInput.nTimeStamp - 0.5;
    out.stFrameDataOutput.bHasFrameRepetitionOccurred = &repeated;
    out.uSyncSignal.FenceSignalValue.uiFenceValueToSignalOn = ++s.sync;
    if (s.process(s.handle, &in, &out) == NvOFFRUC_SUCCESS &&
        SUCCEEDED(s.context->Wait(s.fence.Get(), s.sync))) return repeated ? Result::repeated : Result::accepted;
#else
    (void)source;
    (void)interpolate;
#endif
    return Result::failed;
}

ID3D11Texture2D& NvidiaInterpolation::output() const {
#ifdef FW3_NVIDIA_FRUC
    return *state_->textures.back().Get();
#else
    std::terminate();
#endif
}

struct NvidiaEnhancement::State {
#ifdef FW3_NVIDIA_VSR
    File library{nullptr, CloseHandle};
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    NVSDK_NGX_Parameter* parameters{};
    NVSDK_NGX_Handle* feature{};

    ~State() {
        if (!device) return;
        std::lock_guard lock(ngxLock);
        if (feature) NVSDK_NGX_D3D11_ReleaseFeature(feature);
        if (parameters) NVSDK_NGX_D3D11_DestroyParameters(parameters);
        NVSDK_NGX_D3D11_Shutdown1(device.Get());
    }
#endif
};

NvidiaEnhancement::NvidiaEnhancement(std::unique_ptr<State> state) : state_(std::move(state)) {}
NvidiaEnhancement::~NvidiaEnhancement() = default;

std::unique_ptr<NvidiaEnhancement> NvidiaEnhancement::open(ID3D11Device& device) {
#ifdef FW3_NVIDIA_VSR
    if (!nvidia_adapter(device)) return {};
    const auto root = data::directory(L"FW3 Transfer");
    if (root.empty()) return {};
    const auto folder = root / L"Nvidia Tools" / L"RTX Video 1.1";
    auto state = std::make_unique<State>();
    state->library = verified_file(folder / L"nvngx_vsr.dll", 19140144,
        "c3d88eea5ff7a548edefa66414cf6e77464d0947277c904f324dd23abf58a1ed");
    if (!state->library) return {};
    std::lock_guard lock(ngxLock);
    const wchar_t* location = folder.c_str();
    NVSDK_NGX_FeatureCommonInfo info{};
    info.PathListInfo = {&location, 1};
    if (NVSDK_NGX_FAILED(NVSDK_NGX_D3D11_Init_with_ProjectID("adba4e98-c8c6-4f74-adb4-b4a0749e1b12",
            NVSDK_NGX_ENGINE_TYPE_CUSTOM, "FW3 Transfer", folder.c_str(), &device, &info))) return {};
    state->device = &device;
    device.GetImmediateContext(&state->context);
    int available{};
    if (NVSDK_NGX_FAILED(NVSDK_NGX_D3D11_GetCapabilityParameters(&state->parameters)) ||
        NVSDK_NGX_FAILED(state->parameters->Get(NVSDK_NGX_Parameter_VSR_Available, &available)) || !available ||
        NVSDK_NGX_FAILED(NGX_D3D11_CREATE_VSR_EXT(state->context.Get(), &state->feature, state->parameters, nullptr)))
        return {};
    return std::unique_ptr<NvidiaEnhancement>(new NvidiaEnhancement(std::move(state)));
#else
    (void)device;
    return {};
#endif
}

bool NvidiaEnhancement::process(ID3D11Texture2D& source, ID3D11Texture2D& output, DisplaySize sourceSize, DisplaySize outputSize) {
#ifdef FW3_NVIDIA_VSR
    NVSDK_NGX_D3D11_VSR_Eval_Params parameters{};
    parameters.pInput = &source;
    parameters.pOutput = &output;
    parameters.InputSubrectSize = {sourceSize.width, sourceSize.height};
    parameters.OutputSubrectSize = {outputSize.width, outputSize.height};
    parameters.QualityLevel = NVSDK_NGX_VSR_Quality_Low;
    return NVSDK_NGX_SUCCEED(NGX_D3D11_EVALUATE_VSR_EXT(state_->context.Get(), state_->feature, state_->parameters, &parameters));
#else
    (void)source;
    (void)output;
    (void)sourceSize;
    (void)outputSize;
    return false;
#endif
}

}
