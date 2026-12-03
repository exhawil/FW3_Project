#pragma once

#include <windows.h>
#include <dcomp.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfmediaengine.h>
#include <wrl/client.h>
#include <optional>
#include <string>
#include <vector>

namespace fw3::media {

using Microsoft::WRL::ComPtr;
inline constexpr UINT media_event = WM_APP + 1;

HRESULT local_file_url(const wchar_t* path, std::wstring& url);

class Platform final {
public:
    Platform() = default;
    ~Platform();
    Platform(const Platform&) = delete;
    Platform& operator=(const Platform&) = delete;
    HRESULT start() noexcept;

private:
    bool started_{};
};

class Playback final {
public:
    struct OpenTiming { LONGLONG shutdownUs{}; bool agile{}; };
    struct AudioTrack { DWORD index; bool selected; std::wstring name; };
    ~Playback();
    HRESULT open(HWND owner, HWND video, const wchar_t* path, double volume, OpenTiming* timing = nullptr,
                 bool useComposition = true, const wchar_t* audioEndpoint = nullptr, Playback* resourceOwner = nullptr,
                 bool allowPreviewDevice = false);
    void close() noexcept;
    void swap_session(Playback& other) noexcept;
    [[nodiscard]] bool matches(WPARAM token) const noexcept { return engine && token == token_; }
    void resize(RECT bounds, SIZE aspect, bool formatChanged) noexcept;
    [[nodiscard]] std::optional<ULONG> frame_count(MF_MEDIA_ENGINE_STATISTIC statistic) const noexcept;
    [[nodiscard]] bool uses_composition_output() const noexcept { return videoVisual_ != nullptr; }
    [[nodiscard]] bool reused_preview_device() const noexcept { return reusedPreviewDevice_; }
    HRESULT set_audio_endpoint(const wchar_t* id) const noexcept;
    HRESULT seek(double seconds, bool approximate) const noexcept;
    [[nodiscard]] bool supports_preview() const noexcept { return renderWindow_ && outputSize_.cx > 0 && outputSize_.cy > 0; }
    bool prepare_preview(IDXGISwapChain1* surface) noexcept;
    bool show_preview(IDXGISwapChain1* surface) noexcept;
    void hide_preview() noexcept;
    bool set_timeline_marker(std::optional<double> seconds) const noexcept;
    bool prime_video(bool isMp4) const noexcept;
    bool step_frame() const noexcept;
    bool supports_rate(double rate) const noexcept;
    bool set_rate(double rate) const noexcept;
    [[nodiscard]] std::vector<AudioTrack> audio_tracks(bool includeNames) const;
    bool select_audio_track(const std::vector<AudioTrack>& tracks, DWORD index) const noexcept;

    ComPtr<IMFMediaEngine> engine;
private:
    [[nodiscard]] bool has_h264_at_most_1080p30() const noexcept;
    bool create_composition(HWND video) noexcept;
    bool create_preview_window() noexcept;
    bool position_preview_window(bool show) noexcept;
    void release_composition() noexcept;
    void shutdown_engine() noexcept;
    Platform platform_;
    ComPtr<IClassFactory> surround_;
    ComPtr<IMFMediaEngineClassFactory> factory_;
    ComPtr<IMFMediaEngineEx> extended_;
    ComPtr<IDCompositionDevice> composition_;
    ComPtr<IDCompositionTarget> videoTarget_;
    ComPtr<IDCompositionVisual> videoRoot_;
    ComPtr<IDCompositionVisual> videoVisual_;
    ComPtr<IDCompositionVisual> previewVisual_;
    ComPtr<IDXGISwapChain1> previewSurface_;
    ComPtr<IDCompositionDevice> previewComposition_;
    ComPtr<IDCompositionTarget> previewTarget_;
    HWND renderWindow_{};
    HWND previewWindow_{};
    RECT renderBounds_{};
    SIZE surfaceSize_{};
    SIZE outputSize_{};
    SIZE previewSize_{};
    WPARAM token_{};
    bool reusedPreviewDevice_{};
};

}

