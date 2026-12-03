#include "playback.hpp"

#include <d3d10.h>
#include <d3d11.h>
#include <mferror.h>
#include <atomic>
#include <new>
#include <utility>

namespace fw3::media {
HRESULT register_surround_decoder(IClassFactory** registration);
namespace {

std::atomic<WPARAM> nextEngineToken{};

struct Property {
    PROPVARIANT value{};
    ~Property() { PropVariantClear(&value); }
};

bool attach_preview_device(IMFAttributes& attributes, ID3D11Device& device) noexcept {
    ComPtr<ID3D10Multithread> protection;
    if (FAILED(device.QueryInterface(IID_PPV_ARGS(&protection)))) return false;
    protection->SetMultithreadProtected(TRUE);
    UINT token{};
    ComPtr<IMFDXGIDeviceManager> manager;
    return SUCCEEDED(MFCreateDXGIDeviceManager(&token, &manager)) &&
           SUCCEEDED(manager->ResetDevice(&device, token)) &&
           SUCCEEDED(attributes.SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, manager.Get()));
}

class Notify final : public IMFMediaEngineNotify {
public:
    Notify(HWND owner, WPARAM token) noexcept : owner_(owner), token_(token) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (id != IID_IUnknown && id != __uuidof(IMFMediaEngineNotify)) return E_NOINTERFACE;
        *result = static_cast<IMFMediaEngineNotify*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto count = --refs_;
        if (!count) delete this;
        return count;
    }
    HRESULT STDMETHODCALLTYPE EventNotify(DWORD event, DWORD_PTR first, DWORD) override {
        if (event == MF_MEDIA_ENGINE_EVENT_NOTIFYSTABLESTATE) {
            SetEvent(reinterpret_cast<HANDLE>(first));
            return S_OK;
        }
        if (event == MF_MEDIA_ENGINE_EVENT_FORMATCHANGE && first != 0) return S_OK;
        switch (event) {
        case MF_MEDIA_ENGINE_EVENT_ERROR:
        case MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA:
        case MF_MEDIA_ENGINE_EVENT_FORMATCHANGE:
        case MF_MEDIA_ENGINE_EVENT_CANPLAYTHROUGH:
        case MF_MEDIA_ENGINE_EVENT_FIRSTFRAMEREADY:
        case MF_MEDIA_ENGINE_EVENT_FRAMESTEPCOMPLETED:
        case MF_MEDIA_ENGINE_EVENT_PLAYING:
        case MF_MEDIA_ENGINE_EVENT_PAUSE:
        case MF_MEDIA_ENGINE_EVENT_ENDED:
        case MF_MEDIA_ENGINE_EVENT_SEEKED:
        case MF_MEDIA_ENGINE_EVENT_TIMELINE_MARKER:
            PostMessageW(owner_, media_event, token_, event);
            break;
        }
        return S_OK;
    }

private:
    std::atomic<ULONG> refs_{1};
    HWND owner_;
    WPARAM token_;
};

}

Playback::~Playback() {
    close();
    if (surround_) MFTUnregisterLocal(surround_.Get());
}

bool Playback::create_composition(HWND video) noexcept {
    if (!videoTarget_ &&
        (FAILED(DCompositionCreateDevice2(nullptr, IID_PPV_ARGS(&composition_))) ||
         FAILED(composition_->CreateTargetForHwnd(video, TRUE, &videoTarget_)))) return false;
    // Keep the window target across file opens. Each engine gets a fresh visual.
    return SUCCEEDED(composition_->CreateVisual(&videoRoot_)) &&
           SUCCEEDED(composition_->CreateVisual(&videoVisual_)) &&
           SUCCEEDED(videoRoot_->AddVisual(videoVisual_.Get(), FALSE, nullptr)) &&
           SUCCEEDED(videoTarget_->SetRoot(videoRoot_.Get()));
}

void Playback::release_composition() noexcept {
    videoRoot_.Reset();
    videoVisual_.Reset();
    videoTarget_.Reset();
    composition_.Reset();
    surfaceSize_ = {};
}

HRESULT Playback::open(HWND owner, HWND video, const wchar_t* path, double volume, OpenTiming* timing,
                       bool useComposition, const wchar_t* audioEndpoint, Playback* resourceOwner,
                       bool allowPreviewDevice) {
    ComPtr<ID3D11Device> previewDevice;
    if (allowPreviewDevice && previewSurface_) previewSurface_->GetDevice(IID_PPV_ARGS(&previewDevice));
    LARGE_INTEGER begin{};
    if (timing) {
        ComPtr<IAgileObject> agile;
        timing->agile = engine && SUCCEEDED(engine.As(&agile));
        QueryPerformanceCounter(&begin);
    }
    shutdown_engine();
    if (timing) {
        LARGE_INTEGER end{}, frequency{};
        QueryPerformanceCounter(&end);
        QueryPerformanceFrequency(&frequency);
        timing->shutdownUs = (end.QuadPart - begin.QuadPart) * 1000000 / frequency.QuadPart;
    }
    auto& resources = resourceOwner ? *resourceOwner : *this;
    std::wstring url;
    HRESULT result = local_file_url(path, url);
    if (SUCCEEDED(result)) result = resources.platform_.start();
    if (SUCCEEDED(result) && !resources.surround_ && url.size() >= 4 &&
        _wcsicmp(url.c_str() + url.size() - 4, L".mkv") == 0)
        register_surround_decoder(resources.surround_.GetAddressOf());
    if (SUCCEEDED(result) && !resources.factory_)
        result = CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(resources.factory_.GetAddressOf()));
    if (FAILED(result)) return result;

    ComPtr<IMFMediaEngineNotify> notify;
    notify.Attach(new (std::nothrow) Notify(owner, token_));
    if (!notify) return E_OUTOFMEMORY;
    ComPtr<IMFAttributes> attributes;
    result = MFCreateAttributes(&attributes, previewDevice ? 3 : 2);
    if (SUCCEEDED(result)) result = attributes->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, notify.Get());
    if (FAILED(result)) return result;
    reusedPreviewDevice_ = previewDevice && attach_preview_device(*attributes.Get(), *previewDevice.Get());
    if (useComposition && create_composition(video)) {
        result = attributes->SetUnknown(MF_MEDIA_ENGINE_PLAYBACK_VISUAL, videoVisual_.Get());
        if (SUCCEEDED(result)) result = resources.factory_->CreateInstance(0, attributes.Get(), &engine);
    }
    if (!engine) {
        attributes->DeleteItem(MF_MEDIA_ENGINE_PLAYBACK_VISUAL);
        release_composition();
        result = attributes->SetUINT64(MF_MEDIA_ENGINE_PLAYBACK_HWND, reinterpret_cast<UINT_PTR>(video));
        if (SUCCEEDED(result)) result = resources.factory_->CreateInstance(0, attributes.Get(), &engine);
    }
    if (FAILED(result)) {
        if (reusedPreviewDevice_)
            return open(owner, video, path, volume, timing, useComposition, audioEndpoint, resourceOwner);
        close();
        return result;
    }
    renderWindow_ = video;

    engine.As(&extended_);
    if (audioEndpoint) {
        const auto routed = set_audio_endpoint(audioEndpoint);
        // Use the normal open if preparation cannot select the requested device.
        if (resourceOwner && FAILED(routed)) {
            close();
            return routed;
        }
    }
    engine->SetVolume(volume);
    engine->SetDefaultPlaybackRate(0.0);
    engine->SetPreload(MF_MEDIA_ENGINE_PRELOAD_AUTOMATIC);
    const BSTR source = SysAllocStringLen(url.data(), static_cast<UINT>(url.size()));
    result = source ? engine->SetSource(source) : E_OUTOFMEMORY;
    SysFreeString(source);
    if (FAILED(result)) {
        if (reusedPreviewDevice_ && result != E_OUTOFMEMORY)
            return open(owner, video, path, volume, timing, useComposition, audioEndpoint, resourceOwner);
        close();
    }
    return result;
}

HRESULT Playback::set_audio_endpoint(const wchar_t* id) const noexcept {
    if (!engine) return MF_E_NOT_INITIALIZED;
    ComPtr<IMFMediaEngineAudioEndpointId> output;
    const auto result = engine.As(&output);
    return SUCCEEDED(result) ? output->SetAudioEndpointId(id) : result;
}

void Playback::close() noexcept {
    shutdown_engine();
    release_composition();
}

void Playback::shutdown_engine() noexcept {
    token_ = ++nextEngineToken;
    reusedPreviewDevice_ = false;
    if (engine) engine->Shutdown();
    extended_.Reset();
    engine.Reset();
    previewVisual_.Reset();
    previewSurface_.Reset();
    previewTarget_.Reset();
    previewComposition_.Reset();
    if (previewWindow_) DestroyWindow(std::exchange(previewWindow_, nullptr));
    renderWindow_ = nullptr;
    renderBounds_ = {};
    videoVisual_.Reset();
    videoRoot_.Reset();
    surfaceSize_ = {};
    outputSize_ = {};
    previewSize_ = {};
}

void Playback::swap_session(Playback& other) noexcept {
    using std::swap;
    swap(engine, other.engine);
    swap(extended_, other.extended_);
    swap(composition_, other.composition_);
    swap(videoTarget_, other.videoTarget_);
    swap(videoRoot_, other.videoRoot_);
    swap(videoVisual_, other.videoVisual_);
    swap(previewVisual_, other.previewVisual_);
    swap(previewSurface_, other.previewSurface_);
    swap(previewComposition_, other.previewComposition_);
    swap(previewTarget_, other.previewTarget_);
    swap(renderWindow_, other.renderWindow_);
    swap(previewWindow_, other.previewWindow_);
    swap(renderBounds_, other.renderBounds_);
    swap(surfaceSize_, other.surfaceSize_);
    swap(outputSize_, other.outputSize_);
    swap(previewSize_, other.previewSize_);
    swap(token_, other.token_);
    swap(reusedPreviewDevice_, other.reusedPreviewDevice_);
}

bool Playback::create_preview_window() noexcept {
    if (previewTarget_) return true;
    const auto parent = GetParent(renderWindow_);
    wchar_t klass[64]{};
    if (!parent || !GetClassNameW(renderWindow_, klass, static_cast<int>(std::size(klass)))) return false;
    if (!previewWindow_) previewWindow_ = CreateWindowExW(0, klass, nullptr, WS_CHILD | WS_CLIPSIBLINGS,
        0, 0, 0, 0, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!previewWindow_) return false;
    ComPtr<IDCompositionDevice> device;
    HRESULT hr = DCompositionCreateDevice2(nullptr, IID_PPV_ARGS(&device));
    if (SUCCEEDED(hr)) hr = device->CreateTargetForHwnd(previewWindow_, TRUE, &previewTarget_);
    if (FAILED(hr)) return false;
    previewComposition_ = std::move(device);
    return true;
}

bool Playback::position_preview_window(bool show) noexcept {
    // The preview and render windows share a parent and use the same client coordinates.
    const auto& area = renderBounds_;
    return SetWindowPos(previewWindow_, HWND_TOP, area.left, area.top, area.right - area.left, area.bottom - area.top,
                        SWP_NOACTIVATE | (show ? SWP_SHOWWINDOW : SWP_NOZORDER)) != FALSE;
}

bool Playback::prepare_preview(IDXGISwapChain1* surface) noexcept {
    if (!supports_preview() || !surface) return false;
    if (previewSurface_.Get() == surface) return true;
    DXGI_SWAP_CHAIN_DESC1 desc{};
    if (FAILED(surface->GetDesc1(&desc)) || !desc.Width || !desc.Height ||
        desc.Width > LONG_MAX || desc.Height > LONG_MAX) return false;
    if (!create_preview_window()) return false;
    if (!previewVisual_ && FAILED(previewComposition_->CreateVisual(&previewVisual_))) return false;
    const D2D_MATRIX_3X2_F scale{
        static_cast<float>(outputSize_.cx) / static_cast<float>(desc.Width), 0,
        0, static_cast<float>(outputSize_.cy) / static_cast<float>(desc.Height), 0, 0};
    if (FAILED(previewVisual_->SetTransform(scale)) || FAILED(previewVisual_->SetContent(surface)) ||
        FAILED(previewTarget_->SetRoot(previewVisual_.Get())) || FAILED(previewComposition_->Commit())) return false;
    previewSize_ = {static_cast<LONG>(desc.Width), static_cast<LONG>(desc.Height)};
    previewSurface_ = surface;
    return true;
}

bool Playback::show_preview(IDXGISwapChain1* surface) noexcept {
    return prepare_preview(surface) && position_preview_window(true);
}

void Playback::hide_preview() noexcept {
    if (previewWindow_) ShowWindow(previewWindow_, SW_HIDE);
}

void Playback::resize(RECT bounds, SIZE aspect, bool formatChanged) noexcept {
    const bool moved = !EqualRect(&bounds, &renderBounds_);
    renderBounds_ = bounds;
    if (moved && previewWindow_ && IsWindowVisible(previewWindow_)) position_preview_window(false);
    const SIZE size{bounds.right - bounds.left, bounds.bottom - bounds.top};
    if (formatChanged) {
        outputSize_ = {};
        surfaceSize_ = {};
    }
    if (!extended_ || size.cx <= 0 || size.cy <= 0 ||
        (outputSize_.cx == size.cx && outputSize_.cy == size.cy)) return;
    const MFARGB black{0, 0, 0, 255};
    if (videoVisual_) {
        if (!surfaceSize_.cx) {
            DWORD width{}, height{};
            if (FAILED(engine->GetNativeVideoSize(&width, &height)) || !width || !height ||
                width > LONG_MAX || height > LONG_MAX) return;
            RECT area{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
            if (aspect.cx > 0 && aspect.cy > 0 &&
                static_cast<LONGLONG>(width) * aspect.cy != static_cast<LONGLONG>(height) * aspect.cx) {
                // Keep the fixed surface at the display aspect ratio for non-square pixels.
                const int fittedWidth = MulDiv(area.bottom, aspect.cx, aspect.cy);
                const int fittedHeight = MulDiv(area.right, aspect.cy, aspect.cx);
                if (fittedWidth > 0 && fittedWidth < area.right) area.right = fittedWidth;
                else if (fittedHeight > 0 && fittedHeight < area.bottom) area.bottom = fittedHeight;
            }
            if (FAILED(extended_->UpdateVideoStream(nullptr, &area, &black))) return;
            surfaceSize_ = {area.right, area.bottom};
        }
        // DWM scales the already presented frame even if the media clock is paused.
        const D2D_MATRIX_3X2_F scale{
            static_cast<float>(size.cx) / static_cast<float>(surfaceSize_.cx), 0,
            0, static_cast<float>(size.cy) / static_cast<float>(surfaceSize_.cy), 0, 0};
        if (SUCCEEDED(videoVisual_->SetTransform(scale)) && SUCCEEDED(composition_->Commit())) outputSize_ = size;
    } else {
        const RECT area{0, 0, size.cx, size.cy};
        if (SUCCEEDED(extended_->UpdateVideoStream(nullptr, &area, &black))) outputSize_ = size;
    }
    if (previewSurface_) {
        const D2D_MATRIX_3X2_F scale{
            static_cast<float>(size.cx) / static_cast<float>(previewSize_.cx), 0,
            0, static_cast<float>(size.cy) / static_cast<float>(previewSize_.cy), 0, 0};
        if (SUCCEEDED(previewVisual_->SetTransform(scale))) previewComposition_->Commit();
    }
}

std::optional<ULONG> Playback::frame_count(MF_MEDIA_ENGINE_STATISTIC statistic) const noexcept {
    if (!extended_) return std::nullopt;
    PROPVARIANT data{};
    const auto result = extended_->GetStatistics(statistic, &data);
    const auto count = SUCCEEDED(result) && data.vt == VT_UI4 ? std::optional{data.ulVal} : std::nullopt;
    PropVariantClear(&data);
    return count;
}

HRESULT Playback::seek(double seconds, bool approximate) const noexcept {
    if (approximate && extended_) {
        const HRESULT result = extended_->SetCurrentTimeEx(seconds, MF_MEDIA_ENGINE_SEEK_MODE_APPROXIMATE);
        if (SUCCEEDED(result)) return result;
    }
    return engine->SetCurrentTime(seconds);
}

bool Playback::set_timeline_marker(std::optional<double> seconds) const noexcept {
    return extended_ && SUCCEEDED(seconds ? extended_->SetTimelineMarkerTimer(*seconds)
                                          : extended_->CancelTimelineMarkerTimer());
}

bool Playback::step_frame() const noexcept {
    return extended_ && SUCCEEDED(extended_->FrameStep(TRUE));
}

bool Playback::has_h264_at_most_1080p30() const noexcept {
    DWORD count{};
    if (FAILED(extended_->GetNumberOfStreams(&count))) return false;
    for (DWORD index = 0; index < count; ++index) {
        Property subtype;
        if (FAILED(extended_->GetStreamAttribute(index, MF_MT_SUBTYPE, &subtype.value)) ||
            subtype.value.vt != VT_CLSID || !subtype.value.puuid || *subtype.value.puuid != MFVideoFormat_H264)
            continue;
        BOOL selected{};
        if (FAILED(extended_->GetStreamSelection(index, &selected)) || !selected) continue;
        Property size, rate;
        if (FAILED(extended_->GetStreamAttribute(index, MF_MT_FRAME_SIZE, &size.value)) || size.value.vt != VT_UI8 ||
            FAILED(extended_->GetStreamAttribute(index, MF_MT_FRAME_RATE, &rate.value)) || rate.value.vt != VT_UI8)
            return false;
        const auto width = static_cast<UINT32>(size.value.uhVal.QuadPart >> 32);
        const auto height = static_cast<UINT32>(size.value.uhVal.QuadPart);
        const auto numerator = rate.value.uhVal.QuadPart >> 32;
        const auto denominator = static_cast<UINT32>(rate.value.uhVal.QuadPart);
        return width > 0 && height > 0 && std::max(width, height) <= 1920 && std::min(width, height) <= 1080 &&
            numerator > 0 && denominator > 0 && numerator <= 30ULL * denominator;
    }
    return false;
}

bool Playback::prime_video(bool isMp4) const noexcept {
    // A forward step can consume the first visible H.264 frame. Keep forward preroll for heavier streams.
    if (isMp4 && extended_ && has_h264_at_most_1080p30() && SUCCEEDED(extended_->FrameStep(FALSE))) return true;
    return step_frame();
}

bool Playback::supports_rate(double rate) const noexcept {
    return engine && (rate == 1.0 || (extended_ && extended_->IsPlaybackRateSupported(rate)));
}

bool Playback::set_rate(double rate) const noexcept {
    if (!supports_rate(rate)) return false;
    const double before = engine->GetDefaultPlaybackRate();
    if (FAILED(engine->SetDefaultPlaybackRate(rate))) return false;
    if (SUCCEEDED(engine->SetPlaybackRate(rate))) return true;
    engine->SetDefaultPlaybackRate(before);
    return false;
}

std::vector<Playback::AudioTrack> Playback::audio_tracks(bool includeNames) const {
    std::vector<AudioTrack> tracks;
    DWORD streams{};
    if (!extended_ || FAILED(extended_->GetNumberOfStreams(&streams))) return tracks;
    for (DWORD index = 0; index < streams; ++index) {
        Property type;
        BOOL selected{};
        if (FAILED(extended_->GetStreamAttribute(index, MF_MT_MAJOR_TYPE, &type.value)) ||
            type.value.vt != VT_CLSID || !type.value.puuid || *type.value.puuid != MFMediaType_Audio ||
            FAILED(extended_->GetStreamSelection(index, &selected))) continue;
        tracks.push_back({index, selected != FALSE, {}});
    }
    if (!includeNames || tracks.size() < 2) return tracks;
    for (auto& track : tracks) {
        for (const GUID* key : {&MF_SD_STREAM_NAME, &MF_SD_LANGUAGE}) {
            Property value;
            if (FAILED(extended_->GetStreamAttribute(track.index, *key, &value.value))) continue;
            const auto text = value.value.vt == VT_LPWSTR ? value.value.pwszVal :
                              value.value.vt == VT_BSTR ? value.value.bstrVal : nullptr;
            if (!text || !*text) continue;
            if (!track.name.empty()) track.name += L" · ";
            track.name += text;
        }
    }
    return tracks;
}

bool Playback::select_audio_track(const std::vector<AudioTrack>& tracks, DWORD index) const noexcept {
    if (!extended_) return false;
    bool changed = false;
    bool success = true;
    for (const auto& track : tracks) {
        const bool selected = track.index == index;
        if (selected == track.selected) continue;
        changed = true;
        if (FAILED(extended_->SetStreamSelection(track.index, selected))) {
            success = false;
            break;
        }
    }
    if (!changed) return false;
    if (success && SUCCEEDED(extended_->ApplyStreamSelections())) return true;
    for (const auto& track : tracks)
        if ((track.index == index) != track.selected)
            extended_->SetStreamSelection(track.index, track.selected);
    extended_->ApplyStreamSelections();
    return false;
}

}


