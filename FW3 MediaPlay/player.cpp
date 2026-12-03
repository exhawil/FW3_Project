#include "Fw3MediaToolbar.hpp"
#include "audio_output.hpp"
#include "embedded_subtitles.hpp"
#include "frame_capture.hpp"
#include "play_options.hpp"
#include "playlist_dialog.hpp"
#include "playlist_file.hpp"
#include "playback.hpp"
#include "playback_statistics.h"
#include "seek_preview.hpp"
#include "seek_dialog.hpp"
#include "subtitles.hpp"
#include "subtitle_text.hpp"

#include <mferror.h>
#include <shlobj.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cwchar>
#include <deque>
#include <filesystem>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace {
namespace ui = fw3::ui;
namespace media = fw3::media;

constexpr wchar_t title[] = L"FW3 MediaPlay";
constexpr wchar_t videoClass[] = L"FW3.MediaPlay.Video";
constexpr wchar_t renderClass[] = L"FW3.MediaPlay.Render";
constexpr UINT_PTR progressTimer = 1;
constexpr UINT_PTR subtitleTimer = 2;
constexpr UINT_PTR sidecarTimer = 3;
constexpr UINT_PTR scrubTimer = 4;
constexpr UINT_PTR startTimer = 5;
constexpr UINT_PTR frameStepTimer = 6;
constexpr UINT_PTR seekKeyTimer = 7;
constexpr UINT_PTR previewTimer = 8;
constexpr UINT_PTR previewWarmTimer = 9;
constexpr UINT_PTR fullscreenToolbarTimer = 10;
constexpr UINT_PTR frameCaptureTimer = 11;
constexpr UINT_PTR playlistPrefetchTimer = 12;
constexpr UINT playlistRetireDelay = 50;
constexpr UINT playlistPrefetchReleaseDelay = 400;
constexpr double playlistPrefetchKeepSeconds = 2.0;
constexpr UINT_PTR statisticsRefreshTimer = 1;
constexpr UINT statisticsRefreshInterval = 500;
constexpr ULONGLONG seekPreviewInterval = 155;
constexpr UINT seekKeyTimeout = 180;
constexpr UINT qa_statistic = WM_APP + 3;
constexpr UINT qa_seek = WM_APP + 4;
constexpr UINT playlist_saved = WM_APP + 15;
constexpr ULONG_PTR qa_open_file = 0x465733;
constexpr int seekSteps = 10000;
constexpr int volumeStep = 5;
enum Command { openFile = 100, playPause, fullscreen, settings, seekBar, volumeBar, themeLight, themeDark,
               openSubtitle, subtitleOff, subtitleExternal, subtitleEarlier, subtitleLater, subtitleReset,
               playbackStatistics, markLoopStart, markLoopEnd, clearLoop, nextFrame, playbackRateBase,
               resumePosition = 200, toggleMute, previousChapter, nextChapter, showFullscreenToolbar, toggleAlwaysOnTop,
               jumpToTime, toggleSubtitleVisibility, addBookmark, audioOutputSettings, subtitleMenu, revealMediaFile,
               previousFile, nextFile, choosePlaylistItem, enqueueFiles, togglePlaylistRepeat, saveFrame, openFrameFolder,
               savePlaylist, showShortcuts, chooseChapter, openFromVideo, seekForward, seekBack,
               audioTrackBase = 1000, embeddedTrackBase = 2000,
               chapterBase = 3000, bookmarkBase = 5000, removeBookmarkBase = 6000 };
enum class FullscreenToolbar { hidden, pointer, keyboard };
enum class FileSelection { media, subtitle, enqueue };
enum class VideoContainer { mp4, mkv, webm, other };

VideoContainer video_container(const wchar_t* path) noexcept {
    const auto ext = std::wcsrchr(path, L'.');
    if (!ext) return VideoContainer::other;
    if (_wcsicmp(ext, L".mp4") == 0 || _wcsicmp(ext, L".m4v") == 0) return VideoContainer::mp4;
    if (_wcsicmp(ext, L".mkv") == 0) return VideoContainer::mkv;
    if (_wcsicmp(ext, L".webm") == 0) return VideoContainer::webm;
    return VideoContainer::other;
}
enum class OpenStage : size_t {
    metadata, format, canPlay, firstFrame, frameStep, playing, clockRequest, outputProbeStart, outputProbeEnd,
    positionSaveStart, positionSaveEnd, count
};
constexpr UINT qa_open_stage_base = 20;
struct VolumePreference {
    DWORD active = 100;
    DWORD lastAudible = 100;
    bool operator==(const VolumePreference&) const = default;
};
constexpr int externalTrack = -2;
constexpr int noTrack = -1;
constexpr int subtitleStepMs = 100;
constexpr size_t maxBookmarks = 12;
struct BookmarkList {
    std::uint64_t count{};
    std::array<std::int64_t, maxBookmarks> times{};
};

class BookmarkLock {
public:
    BookmarkLock() noexcept : mutex_(CreateMutexW(nullptr, FALSE, L"Local\\FW3.MediaPlay.Bookmarks")) {
        if (!mutex_) return;
        const DWORD result = WaitForSingleObject(mutex_, 500);
        acquired_ = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    ~BookmarkLock() {
        if (acquired_) ReleaseMutex(mutex_);
        if (mutex_) CloseHandle(mutex_);
    }
    BookmarkLock(const BookmarkLock&) = delete;
    BookmarkLock& operator=(const BookmarkLock&) = delete;
    explicit operator bool() const noexcept { return acquired_; }
private:
    HANDLE mutex_{};
    bool acquired_{};
};
constexpr double playbackRates[] = {0.5, 0.75, 1.0, 1.25, 1.5, 2.0};
constexpr UINT playbackRateCount = static_cast<UINT>(std::size(playbackRates));

const wchar_t* playback_error_message(HRESULT detail, USHORT category, const std::wstring& path) {
    if (category == MF_MEDIA_ENGINE_ERR_NETWORK || category == MF_MEDIA_ENGINE_ERR_SRC_NOT_SUPPORTED) {
        // Some handlers report an unsupported source when the file itself could not be opened.
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) detail = HRESULT_FROM_WIN32(GetLastError());
        else if (attributes & FILE_ATTRIBUTE_DIRECTORY) return L"폴더가 선택되었습니다. 재생할 파일을 선택하세요.";
    }
    switch (detail) {
    case HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND):
    case HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND):
        return L"파일을 찾을 수 없습니다.";
    case E_ACCESSDENIED:
    case HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION):
        return L"파일에 접근할 수 없습니다. 권한이나 다른 앱의 사용 여부를 확인하세요.";
    case MF_E_INVALID_FILE_FORMAT:
        return L"파일이 손상되었거나 형식이 올바르지 않습니다.";
    case MF_E_TOPO_CODEC_NOT_FOUND:
        return L"이 파일을 재생하는 데 필요한 코덱이 없습니다.";
    case MF_E_UNSUPPORTED_BYTESTREAM_TYPE:
    case MF_E_UNSUPPORTED_FORMAT:
        return L"이 파일 형식은 지원되지 않습니다.";
    }
    switch (category) {
    case MF_MEDIA_ENGINE_ERR_DECODE:
        return L"영상 또는 음성을 해독할 수 없습니다.";
    case MF_MEDIA_ENGINE_ERR_ENCRYPTED:
        return L"보호된 미디어를 재생할 수 없습니다.";
    case MF_MEDIA_ENGINE_ERR_SRC_NOT_SUPPORTED:
        return L"파일이 손상되었거나 형식 또는 코덱이 지원되지 않습니다.";
    case MF_MEDIA_ENGINE_ERR_NETWORK:
        return L"파일을 읽을 수 없습니다. 저장 위치를 확인하세요.";
    default:
        return L"파일을 재생할 수 없습니다.";
    }
}

std::wstring position_key(const wchar_t* path) {
    const HANDLE file = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    FILE_ID_INFO id{};
    FILE_BASIC_INFO stamp{};
    const bool identified = GetFileType(file) == FILE_TYPE_DISK &&
        GetFileInformationByHandleEx(file, FileIdInfo, &id, sizeof(id)) &&
        GetFileInformationByHandleEx(file, FileBasicInfo, &stamp, sizeof(stamp));
    CloseHandle(file);
    if (!identified) return {};

    wchar_t key[80]{};
    const int prefix = swprintf_s(key, L"Position-%016llx-%016llx-",
                                  id.VolumeSerialNumber, static_cast<unsigned long long>(stamp.LastWriteTime.QuadPart));
    if (prefix < 0) return {};
    constexpr wchar_t hex[] = L"0123456789abcdef";
    for (size_t index = 0; index < sizeof(id.FileId.Identifier); ++index) {
        const auto byte = id.FileId.Identifier[index];
        key[prefix + index * 2] = hex[byte >> 4];
        key[prefix + index * 2 + 1] = hex[byte & 15];
    }
    return key;
}

double read_saved_position(const wchar_t* key) noexcept {
    double seconds{};
    if (ui::read_setting_data(title, key, &seconds, sizeof(seconds)) && std::isfinite(seconds) && seconds >= 1)
        return seconds;
    return 0;
}

class PositionWrites final {
public:
    ~PositionWrites() {
        if (!work_) return;
        flush();
        CloseThreadpoolWork(work_);
    }

    std::optional<double> pending(std::wstring_view key) {
        if (!work_) return {};
        const std::scoped_lock lock(mutex_);
        const auto found = std::find_if(writes_.rbegin(), writes_.rend(),
            [&](const Write& write) { return write.key == key; });
        return found == writes_.rend() ? std::nullopt : std::optional{found->seconds};
    }

    bool enqueue(const std::wstring& key, double seconds, bool checkStored) {
        if (!work_) work_ = CreateThreadpoolWork(write_positions, this, nullptr);
        if (!work_) return false;
        try {
            const std::scoped_lock lock(mutex_);
            const bool idle = writes_.empty();
            writes_.push_back({key, seconds, checkStored});
            if (idle) SubmitThreadpoolWork(work_);
            return true;
        } catch (const std::bad_alloc&) {
            return false;
        }
    }

    void flush() const noexcept {
        if (work_) WaitForThreadpoolWorkCallbacks(work_, FALSE);
    }

private:
    struct Write { std::wstring key; double seconds; bool checkStored; };

    static void CALLBACK write_positions(PTP_CALLBACK_INSTANCE, void* state, PTP_WORK) noexcept {
        auto& self = *static_cast<PositionWrites*>(state);
        const bool background = SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN) != FALSE;
        {
            std::unique_lock lock(self.mutex_);
            while (!self.writes_.empty()) {
                // Keep the in-flight value available to an immediate reopen until the atomic write finishes.
                const auto& write = self.writes_.front();
                lock.unlock();
                if (!write.checkStored || read_saved_position(write.key.c_str()) != write.seconds)
                    ui::write_setting_data(title, write.key.c_str(), &write.seconds, sizeof(write.seconds));
                lock.lock();
                self.writes_.pop_front();
            }
        }
        if (background) SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    }

    std::mutex mutex_;
    std::deque<Write> writes_;
    PTP_WORK work_{};
};

class Player final {
public:
    Player(HINSTANCE instance, bool backgroundTest, bool visibleTest, bool saveResumePosition)
        : instance_(instance), backgroundTest_(backgroundTest), visibleTest_(visibleTest),
          saveResumePosition_(saveResumePosition) {}
    bool create(int show);
    void open(const wchar_t* path, const wchar_t* subtitle = nullptr, const wchar_t* endpoint = nullptr);
    void open_selection(std::vector<std::wstring> paths, bool enqueue = false, HWND owner = nullptr);
    void update_open_prompt();
    bool handle_input(const MSG& message);
    bool translate_statistics_dialog(MSG& message);

private:
    static LRESULT CALLBACK window_proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK video_proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK render_proc(HWND, UINT, WPARAM, LPARAM);
    static INT_PTR CALLBACK statistics_proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT dispatch(UINT, WPARAM, LPARAM);
    bool create_controls();
    void apply_theme();
    void layout();
    void layout_open_prompt(RECT area);
    void fit_video(bool formatChanged = false);
    void update_video_format(bool formatChanged = false);
    void paint(HDC dc);
    void paint_video(HDC dc, RECT area);
    void browse(FileSelection selection = FileSelection::media, HWND owner = nullptr);
    void reveal_media_file();
    void load_subtitle(const wchar_t* path);
    void apply_external_subtitle(WPARAM generation);
    void open_drop(HDROP drop);
    void open_item(const wchar_t* path, const wchar_t* subtitle, const wchar_t* requestedEndpoint = nullptr,
                   bool allowPreviewDevice = true);
    bool retry_preview_device_open();
    bool open_playlist_item(size_t index, const wchar_t* requestedEndpoint = nullptr);
    void arm_playlist_prefetch();
    void update_playlist_prefetch();
    void cancel_playlist_prefetch();
    [[nodiscard]] bool use_composition(const wchar_t* path, VideoContainer container) const;
    [[nodiscard]] size_t next_playlist_index() const noexcept;
    bool move_playlist(int direction);
    void append_playlist_menu(HMENU menu, bool inlineCommands = false) const;
    void playlist_menu();
    void show_playlist();
    void open_playlist_file(const wchar_t* path, bool append, const media::PlayOptions& options = {});
    void set_playlist(std::vector<media::PlaylistEntry> entries, bool append, const wchar_t* requestedEndpoint = nullptr);
    void save_playlist();
    void refresh_subtitle(bool force = false);
    void set_subtitle_interval(UINT delay);
    void reset_file_metadata();
    void update_file_metadata(WPARAM generation);
    bool subtitle_command(UINT command);
    void append_subtitle_menu(HMENU menu, bool inlineSync = false);
    void update_subtitle_button();
    void show_subtitle_menu();
    void video_menu(LPARAM location);
    void timeline_menu(HWND anchor, LPARAM location);
    UINT track_media_menu(HMENU menu, UINT flags, int x, int y, HWND trigger = nullptr);
    void volume_menu(HWND anchor);
    void append_volume_menu(HMENU menu);
    void append_navigation_menu(HMENU menu);
    void append_playback_menu(HMENU menu);
    void preferences();
    void show_shortcuts();
    void choose_audio_output(HWND anchor = nullptr);
    void show_playback_statistics();
    void refresh_playback_statistics(bool toggleMeasurement = false);
    void append_loop_menu(HMENU menu);
    void append_loop_commands(HMENU menu);
    void append_frame_menu(HMENU menu);
    void transport_menu();
    void append_rate_menu(HMENU menu);
    void append_rate_commands(HMENU menu, bool available);
    void append_audio_tracks(HMENU menu);
    bool apply_pending_audio_track();
    void append_chapter_menu(HMENU menu);
    void show_chapters();
    void append_bookmark_menu(HMENU menu);
    bool bookmark_command(UINT command);
    BookmarkList read_bookmarks() const;
    void load_bookmarks();
    void update_chapter_marks();
    std::span<const media::Chapter> available_chapters() const;
    size_t previous_chapter_index(std::span<const media::Chapter> chapters, size_t next) const;
    size_t next_chapter_index(std::span<const media::Chapter> chapters) const;
    void append_resume_menu(HMENU menu);
    void resume_position();
    void save_position();
    double saved_position();
    bool audio_command(UINT command);
    bool chapter_command(UINT command);
    bool rate_command(UINT command);
    void step_frame();
    bool can_step_frame() const;
    bool loop_command(UINT command);
    void reset_loop();
    void arm_loop();
    void toggle_play();
    void restore_volume();
    void save_volume();
    void change_volume(int percent);
    bool handle_volume_wheel(const MSG& message);
    void toggle_mute();
    void toggle_fullscreen();
    bool always_on_top() const;
    void set_always_on_top(bool enabled);
    void append_always_on_top_menu(HMENU menu) const;
    bool show_fullscreen_toolbar(FullscreenToolbar mode);
    void focus_fullscreen_toolbar();
    void hide_fullscreen_toolbar(bool restoreFocus = true);
    void set_playing(bool playing);
    void update_progress_timer();
    void schedule_fullscreen_toolbar_check();
    void schedule_preview_warmup();
    void progress();
    void scrub(unsigned action);
    void queue_scrub(double target);
    void finish_drag_seek();
    void resume_drag_playback();
    bool can_jump_to_time() const;
    void jump_to_time();
    void seek(double to, bool approximate = false, bool continuePreview = false);
    void seek_relative(double delta, WPARAM key, bool repeated, bool exact);
    void finish_key_seek(bool resumePreview = true);
    bool stop_key_seek(bool keepPreview = false);
    void update_seek_preview(WPARAM generation);
    void hide_seek_preview();
    bool seek_preview_can_handoff();
    void seek_completed();
    void on_media(DWORD event);
    void record_open_stage(OpenStage stage) noexcept;
    void start_clock();
    void fail(HRESULT detail = S_OK);
    void set_video_message(const wchar_t* message);
    void caption(const wchar_t* state);
    void save_frame();

    HINSTANCE instance_;
    const bool backgroundTest_;
    const bool visibleTest_;
    const bool saveResumePosition_;
    bool qaSeekPending_{};
    LARGE_INTEGER qaSeekedAt_{};
    media::Playback::OpenTiming qaOpenTiming_{};
    LARGE_INTEGER qaOpenStarted_{};
    std::array<LARGE_INTEGER, static_cast<size_t>(OpenStage::count)> qaOpenStages_{};
    ULONG qaAspectReads_{};
    ULONG qaFullscreenToolbarChecks_{};
    ULONG qaDeferredAudioTracks_{};
    std::wstring name_;
    std::vector<media::PlaylistEntry> playlist_;
    size_t playlistIndex_{};
    size_t playlistRevision_{};
    size_t mediaRevision_{};
    std::optional<bool> playlistRepeat_;
    HWND playlistDialog_{};
    media::PlaylistLoader playlistLoader_;
    bool playlistSaving_{};
    std::jthread playlistSave_;
    std::wstring sourcePath_, sourceSubtitle_, positionKey_;
    std::wstring bookmarkKey_;
    std::optional<BookmarkList> bookmarks_;
    std::optional<double> savedPosition_;
    PositionWrites positionWrites_;
    ui::Context ui_;
    ui::MediaToolbar bar_;
    media::Playback playback_;
    media::Playback prefetchedPlayback_;
    std::wstring prefetchedPath_;
    std::wstring prefetchedEndpoint_;
    WIN32_FILE_ATTRIBUTE_DATA prefetchedFile_{};
    HWND prefetchedRender_{};
    enum class PrefetchState { opening, stepping, ready, retiring };
    PrefetchState prefetchState_{};
    bool qaPrefetchedOpen_{};
    media::FrameCapture frameCapture_;
    media::SeekPreview seekPreview_;
    WPARAM previewGeneration_{};
    bool previewAllowed_{}, previewVisible_{}, previewContinuing_{}, previewWarmRequested_{}, previewWarm_{};
    ULONGLONG previewRelease_{};
    bool verifyPreviewHandoff_{};
    struct PreviewHandoff {
        std::optional<ULONG> before;
        std::optional<ULONG> firstAfterSeek;
        ULONGLONG frameSequenceReadyAt{};
    };
    std::optional<PreviewHandoff> previewHandoff_;
    ULONG qaPreviews_{};
    LARGE_INTEGER qaPreviewHiddenAt_{};
    LONGLONG qaPreviewSubmittedAt_{};
    media::Subtitles subtitles_;
    media::SubtitleLoader subtitleLoader_;
    media::SubtitleLoader externalSubtitleLoader_{media::external_subtitle_ready_message};
    std::vector<media::EmbeddedTrack> embeddedTracks_;
    std::vector<media::SubtitleFont> embeddedFonts_;
    std::vector<media::Chapter> chapters_;
    std::wstring pendingSidecar_;
    std::wstring pendingMetadataPath_;
    std::wstring externalSubtitle_;
    int activeSubtitle_ = noTrack;
    long long subtitleDelayMs_{};
    bool explicitSidecar_{};
    bool autoEmbedded_{};
    bool embeddedLoading_{}, externalLoading_{}, subtitleHidden_{};
    HWND window_{}, video_{}, render_{}, openPrompt_{};
    HWND fullscreenPointerWindow_{};
    bool fullscreenToolbarCheckPending_{};
    ui::Theme theme_ = ui::Theme::dark;
    ui::DialogAppearance statisticsAppearance_{ui::Theme::dark};
    HWND statisticsWindow_{};
    std::wstring statisticsText_;
    struct FrameSample {
        ULONGLONG time;
        std::optional<ULONG> rendered, dropped;
    };
    struct FrameMeasurement {
        FrameSample first;
        std::optional<FrameSample> last;
    };
    std::optional<FrameMeasurement> statisticsMeasurement_;
    WINDOWPLACEMENT placement_{sizeof(WINDOWPLACEMENT)};
    RECT renderBounds_{};
    SIZE videoAspect_{};
    LONG_PTR windowStyle_{};
    double duration_{};
    double playbackRate_ = 1.0;
    struct KeySeek {
        double target{};
        ULONGLONG lastInput{};
        ULONGLONG lastPreview{};
        double submitted = -1;
        WPARAM key{};
        bool frozen{};
        bool single{};
        bool preview{};
    };
    std::optional<KeySeek> keySeek_;
    struct DragSeek {
        double target{};
        std::optional<double> submitted;
        std::optional<double> shown;
        bool gpu{}, frozen{};
    };
    std::optional<DragSeek> dragSeek_;
    bool dragResumePending_{};
    std::optional<double> activeSeek_;
    std::optional<double> scrubTarget_;
    bool activeSeekApproximate_{};
    std::optional<double> loopStart_, loopEnd_;
    VolumePreference volume_;
    VolumePreference savedVolume_;
    int volumeWheelRemainder_{};
    std::optional<media::AudioOutput> audioOutput_;
    std::optional<UINT> pendingAudioTrack_;
    FullscreenToolbar fullscreenToolbar_{FullscreenToolbar::hidden};
    bool fullScreen_{}, minimized_{}, playing_{}, ready_{};
    bool hasVideo_{};
    bool startPending_{}, firstFrameReady_{}, stepping_{};
    bool frameStepPending_{};
    std::optional<POINT> videoPress_;
    std::optional<bool> videoClickWasPaused_;
    UINT subtitleInterval_{};
    std::optional<ULONG> prerollDropped_;
    const wchar_t* videoMessage_ = L"파일을 여기에 끌어 놓으세요";
};

bool Player::create(int show) {
    const HICON icon = LoadIconW(instance_, MAKEINTRESOURCEW(1));
    WNDCLASSW main{};
    main.lpfnWndProc = window_proc;
    main.hInstance = instance_;
    main.hIcon = icon;
    main.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    main.lpszClassName = title;
    WNDCLASSW video = main;
    video.style = CS_DBLCLKS;
    video.lpfnWndProc = video_proc;
    video.hIcon = nullptr;
    video.lpszClassName = videoClass;
    WNDCLASSW render = video;
    render.lpfnWndProc = render_proc;
    render.lpszClassName = renderClass;
    render.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    if (!RegisterClassW(&main) || !RegisterClassW(&video) || !RegisterClassW(&render)) return false;
    const UINT dpi = GetDpiForSystem();
    const bool dotTest = backgroundTest_ && !visibleTest_;
    const bool restoreTopmost = !backgroundTest_ && ui::read_setting(title, L"AlwaysOnTop", 0) != 0;
    const DWORD exStyle = dotTest ? WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW : restoreTopmost ? WS_EX_TOPMOST : 0;
    const DWORD style = (dotTest ? WS_POPUP : WS_OVERLAPPEDWINDOW) | WS_CLIPCHILDREN;
    window_ = CreateWindowExW(exStyle, title, title, style,
        CW_USEDEFAULT, CW_USEDEFAULT, ui::scale(920, dpi), ui::scale(590, dpi),
        nullptr, nullptr, instance_, this);
    if (!window_) return false;
    restore_volume();
    if (dotTest) {
        RECT client{}, windowRect{};
        POINT origin{};
        GetClientRect(window_, &client);
        GetWindowRect(window_, &windowRect);
        ClientToScreen(window_, &origin);
        const LONG dotX = origin.x - windowRect.left + client.right / 2;
        const LONG dotY = origin.y - windowRect.top + client.bottom * 2 / 5;
        const HRGN dot = CreateRectRgn(dotX, dotY, dotX + 1, dotY + 1);
        if (!dot || !SetWindowRgn(window_, dot, FALSE)) {
            if (dot) DeleteObject(dot);
            DestroyWindow(window_);
            return false;
        }
        const int x = GetSystemMetrics(SM_CXSCREEN) - 2 - dotX;
        const int y = 1 - dotY;
        SetWindowPos(window_, HWND_TOPMOST, x, y, 0, 0, SWP_NOACTIVATE | SWP_NOSIZE | SWP_SHOWWINDOW);
    } else if (visibleTest_) {
        ShowWindow(window_, SW_SHOWMAXIMIZED);
    } else {
        ShowWindow(window_, ui::restore_window_placement(window_, title, show));
    }
    return true;
}

bool Player::create_controls() {
    if (!ui::read_setting(title, L"DarkTheme", 1))
        theme_ = ui::Theme::light;
    video_ = CreateWindowExW(0, videoClass, videoMessage_, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
        0, 0, 0, 0, window_, nullptr, instance_, this);
    if (!video_) return false;
    render_ = CreateWindowExW(0, renderClass, nullptr, WS_CHILD,
        0, 0, 0, 0, video_, nullptr, instance_, nullptr);
    if (!render_ || !bar_.create(window_, instance_, ui_,
        {openFile, playPause, fullscreen, settings, seekBar, volumeBar, subtitleMenu, jumpToTime,
         choosePlaylistItem, seekForward, seekBack},
        seekSteps)) return false;
    DragAcceptFiles(window_, TRUE);
    apply_theme();
    return true;
}

void Player::apply_theme() {
    if (!ui_.update_resources(GetDpiForWindow(window_), theme_)) return;
    ui_.apply_window_theme(window_);
    bar_.update_theme();
    if (openPrompt_) InvalidateRect(openPrompt_, nullptr, FALSE);
    if (statisticsWindow_) {
        statisticsAppearance_.theme = theme_;
        statisticsAppearance_.apply(statisticsWindow_, GetDpiForWindow(statisticsWindow_));
    }
    ui_.release_previous_fonts();
    InvalidateRect(window_, nullptr, FALSE);
    InvalidateRect(video_, nullptr, FALSE);
}

void Player::layout() {
    if (!video_) return;
    RECT area{};
    GetClientRect(window_, &area);
    if (IsIconic(window_) || IsRectEmpty(&area)) return;
    const LONG toolbarTop = !fullScreen_ || fullscreenToolbar_ != FullscreenToolbar::hidden ? bar_.layout(area) : area.bottom;
    const LONG videoBottom = fullScreen_ ? area.bottom : toolbarTop;
    ui::place(video_, {0, 0, area.right, videoBottom});
    if (openPrompt_ && videoMessage_) layout_open_prompt({0, 0, area.right, videoBottom});
    fit_video();
    if (!hasVideo_ && subtitles_.loaded()) refresh_subtitle(true);
    InvalidateRect(window_, nullptr, FALSE);
}

void Player::fit_video(bool formatChanged) {
    if (!render_) return;
    RECT area{};
    GetClientRect(video_, &area);
    if (videoAspect_.cx && videoAspect_.cy) {
        const int fittedWidth = MulDiv(area.bottom, videoAspect_.cx, videoAspect_.cy);
        const int fittedHeight = MulDiv(area.right, videoAspect_.cy, videoAspect_.cx);
        if (fittedWidth < area.right) {
            area.left = (area.right - fittedWidth) / 2;
            area.right = area.left + fittedWidth;
        } else {
            area.top = (area.bottom - fittedHeight) / 2;
            area.bottom = area.top + fittedHeight;
        }
    }
    const bool visible = (GetWindowLongPtrW(render_, GWL_STYLE) & WS_VISIBLE) != 0;
    const bool moved = hasVideo_ && !EqualRect(&area, &renderBounds_);
    if (moved && SetWindowPos(render_, nullptr, area.left, area.top, area.right - area.left,
                              area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE))
        renderBounds_ = area;
    if (visible != hasVideo_) ShowWindow(render_, hasVideo_ ? SW_SHOWNA : SW_HIDE);
    if (hasVideo_) playback_.resize(renderBounds_, videoAspect_, formatChanged);
    if (moved || visible != hasVideo_ || videoMessage_) InvalidateRect(video_, nullptr, FALSE);
    if (moved || formatChanged) refresh_subtitle(true);
}

void Player::layout_open_prompt(RECT area) {
    const bool show = videoMessage_ && !fullScreen_ && !IsRectEmpty(&area);
    if (show) {
        const LONG width = std::min<LONG>(ui_.px(132), area.right - area.left);
        const LONG x = (area.left + area.right - width) / 2;
        const LONG y = (area.top + area.bottom) / 2 + ui_.px(ui::space::sm);
        ui::place(openPrompt_, {x, y, x + width, y + ui_.px(ui::space::control)});
    }
    if (show == ((GetWindowLongPtrW(openPrompt_, GWL_STYLE) & WS_VISIBLE) != 0)) return;
    if (!show && GetFocus() == openPrompt_) SetFocus(window_);
    ShowWindow(openPrompt_, show ? SW_SHOWNA : SW_HIDE);
}

void Player::update_open_prompt() {
    if (!openPrompt_) {
        if (!videoMessage_) return;
        const HWND button = CreateWindowExW(0, WC_BUTTONW, L"파일 열기",
            WS_CHILD | WS_TABSTOP | WS_CLIPSIBLINGS | BS_PUSHBUTTON,
            0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(openFromVideo)), instance_, nullptr);
        if (!button) return;
        if (!ui::style_button(button, ui::Button::primary)) {
            DestroyWindow(button);
            return;
        }
        openPrompt_ = button;
    }
    RECT area{};
    GetClientRect(video_, &area);
    layout_open_prompt(area);
}

void Player::update_video_format(bool formatChanged) {
    if (formatChanged) hide_seek_preview();
    const auto& engine = playback_.engine;
    hasVideo_ = engine && engine->HasVideo();
    EnableWindow(bar_.controls().subtitles, ready_ && engine);
    videoAspect_ = {};
    if (hasVideo_) {
        DWORD width{}, height{};
        if (backgroundTest_) ++qaAspectReads_;
        if (SUCCEEDED(engine->GetVideoAspectRatio(&width, &height)) &&
            width <= static_cast<DWORD>(LONG_MAX) && height <= static_cast<DWORD>(LONG_MAX))
            videoAspect_ = {static_cast<LONG>(width), static_cast<LONG>(height)};
    }
    fit_video(formatChanged);
}

void Player::paint(HDC dc) {
    if (!fullScreen_) bar_.paint(dc);
}

void Player::paint_video(HDC dc, RECT area) {
    if (!videoMessage_) {
        FillRect(dc, &area, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        return;
    }
    ui::fill(dc, area, ui_.colors().canvas);
    InflateRect(&area, -ui_.px(ui::space::lg), 0);
    constexpr UINT format = DT_CENTER | DT_WORDBREAK | DT_NOPREFIX;
    RECT measured = area;
    const auto previous = SelectObject(dc, ui_.font());
    DrawTextW(dc, videoMessage_, -1, &measured, format | DT_CALCRECT);
    SelectObject(dc, previous);
    const LONG center = (area.top + area.bottom) / 2;
    const LONG textHeight = measured.bottom - measured.top;
    area.top = std::max(area.top, center - (fullScreen_ ? textHeight / 2 : textHeight));
    ui_.text(dc, area, videoMessage_, ui::Type::body, ui_.colors().muted, format);
}

void Player::caption(const wchar_t* state) {
    if (name_.empty()) return;
    std::wstring caption = name_ + L" — " + title;
    if (state) caption += std::wstring(L" · ") + state;
    SetWindowTextW(window_, caption.c_str());
}

void Player::save_frame() {
    if (!ready_ || !hasVideo_ || minimized_ || activeSeek_ || keySeek_ || previewVisible_) return;
    BOOL protectedVideo{};
    media::ComPtr<IMFMediaEngineEx> extended;
    if (SUCCEEDED(playback_.engine.As(&extended)) && SUCCEEDED(extended->IsProtected(&protectedVideo)) && protectedVideo) {
        MessageBoxW(window_, L"보호된 영상은 화면을 저장할 수 없습니다.", title, MB_OK | MB_ICONINFORMATION);
        return;
    }
    hide_fullscreen_toolbar();
    if (!frameCapture_.start(window_, render_))
        MessageBoxW(window_, L"현재 화면을 저장할 수 없습니다.", title, MB_OK | MB_ICONWARNING);
}

void Player::open(const wchar_t* path, const wchar_t* subtitle, const wchar_t* requestedEndpoint) {
    if (!path || !*path) return;
    if (media::is_playlist_file(path)) {
        open_playlist_file(path, false, {subtitle, requestedEndpoint});
        return;
    }
    playlistLoader_.cancel();
    media::close_playlist_for_update(playlistDialog_);
    playlist_.clear();
    playlistIndex_ = 0;
    ++playlistRevision_;
    open_item(path, subtitle, requestedEndpoint);
}

void Player::open_item(const wchar_t* path, const wchar_t* subtitle, const wchar_t* requestedEndpoint,
                       bool allowPreviewDevice) {
    if (!path || !*path) return;
    KillTimer(window_, playlistPrefetchTimer);
    WIN32_FILE_ATTRIBUTE_DATA file{};
    const bool usePrefetch = prefetchState_ == PrefetchState::ready && prefetchedPath_ == path &&
        !requestedEndpoint && playback_.engine && !playlist_.empty() &&
        (audioOutput_ ? prefetchedEndpoint_ == audioOutput_->id && audioOutput_->available()
                      : prefetchedEndpoint_.empty()) &&
        GetFileAttributesExW(path, GetFileExInfoStandard, &file) &&
        CompareFileTime(&file.ftLastWriteTime, &prefetchedFile_.ftLastWriteTime) == 0 &&
        file.nFileSizeHigh == prefetchedFile_.nFileSizeHigh && file.nFileSizeLow == prefetchedFile_.nFileSizeLow;
    qaPrefetchedOpen_ = usePrefetch;
    if (!usePrefetch) cancel_playlist_prefetch();
    frameCapture_.cancel();
    KillTimer(window_, frameCaptureTimer);
    if (backgroundTest_) {
        QueryPerformanceCounter(&qaOpenStarted_);
        qaOpenStages_ = {};
    }
    if (requestedEndpoint) {
        if (std::wstring_view(requestedEndpoint) == L"default") audioOutput_.reset();
        else audioOutput_ = media::find_audio_output(requestedEndpoint);
    }
    record_open_stage(OpenStage::positionSaveStart);
    save_position();
    record_open_stage(OpenStage::positionSaveEnd);
    sourcePath_ = path;
    sourceSubtitle_ = subtitle ? subtitle : L"";
    positionKey_.clear();
    bookmarkKey_.clear();
    bookmarks_.reset();
    savedPosition_.reset();
    qaSeekPending_ = false;
    qaSeekedAt_ = {};
    playbackRate_ = 1.0;
    frameStepPending_ = false;
    pendingAudioTrack_.reset();
    KillTimer(window_, frameStepTimer);
    KillTimer(window_, startTimer);
    startPending_ = true;
    firstFrameReady_ = stepping_ = false;
    prerollDropped_.reset();
    reset_loop();
    ready_ = false;
    dragSeek_.reset();
    dragResumePending_ = false;
    hasVideo_ = false;
    EnableWindow(bar_.controls().subtitles, FALSE);
    videoAspect_ = {};
    activeSeek_.reset();
    stop_key_seek();
    seekPreview_.set_file(path);
    KillTimer(window_, previewWarmTimer);
    previewWarmRequested_ = previewWarm_ = false;
    qaPreviewSubmittedAt_ = 0;
    previewAllowed_ = true;
    qaPreviews_ = 0;
    qaPreviewHiddenAt_ = {};
    scrubTarget_.reset();
    KillTimer(window_, scrubTimer);
    duration_ = 0;
    set_playing(false);
    reset_file_metadata();
    explicitSidecar_ = subtitle != nullptr;
    pendingSidecar_ = explicitSidecar_ ? subtitle : path;
    if (media::SubtitleLoader::metadata_for(path) != media::SubtitleLoader::Metadata::none)
        pendingMetadataPath_ = path;
    autoEmbedded_ = true;
    bar_.set_seek_enabled(false);
    SendMessageW(bar_.controls().timeline, TBM_SETPOS, TRUE, 0);
    bar_.set_times(0, 0);
    name_ = path;
    const auto slash = name_.find_last_of(L"\\/");
    if (slash != std::wstring::npos) name_.erase(0, slash + 1);
    caption(L"여는 중");
    set_video_message(nullptr);
    InvalidateRect(video_, nullptr, FALSE);
    ShowWindow(render_, SW_HIDE);
    const auto container = video_container(path);
    verifyPreviewHandoff_ = container == VideoContainer::mp4;
    record_open_stage(OpenStage::outputProbeStart);
    const bool useComposition = !usePrefetch && use_composition(path, container);
    record_open_stage(OpenStage::outputProbeEnd);
    if (usePrefetch) {
        playback_.swap_session(prefetchedPlayback_);
        std::swap(render_, prefetchedRender_);
        renderBounds_ = {};
        qaOpenTiming_ = {};
        LARGE_INTEGER retiring{};
        if (backgroundTest_) QueryPerformanceCounter(&retiring);
        const auto& previous = prefetchedPlayback_.engine;
        const bool quiet = previous->IsEnded() ||
            (SUCCEEDED(previous->SetMuted(TRUE)) && (previous->IsPaused() || SUCCEEDED(previous->SetPlaybackRate(0))));
        if (quiet && SetTimer(window_, playlistPrefetchTimer, playlistRetireDelay, nullptr)) {
            prefetchState_ = PrefetchState::retiring;
        } else {
            cancel_playlist_prefetch();
            if (backgroundTest_) {
                LARGE_INTEGER retired{}, frequency{};
                QueryPerformanceCounter(&retired);
                QueryPerformanceFrequency(&frequency);
                qaOpenTiming_.shutdownUs = (retired.QuadPart - retiring.QuadPart) * 1000000 / frequency.QuadPart;
            }
        }
        playback_.engine->SetVolume(volume_.active / 100.0);
        on_media(MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA);
        on_media(MF_MEDIA_ENGINE_EVENT_FIRSTFRAMEREADY);
        start_clock();
        return;
    }
    const auto endpoint = audioOutput_ && audioOutput_->available() ? audioOutput_->id.c_str() : nullptr;
    const auto result = playback_.open(window_, render_, path, volume_.active / 100.0,
        backgroundTest_ ? &qaOpenTiming_ : nullptr, useComposition, endpoint, nullptr,
        allowPreviewDevice && container == VideoContainer::mp4);
    if (FAILED(result)) fail(result);
}

bool Player::retry_preview_device_open() {
    if (firstFrameReady_ || !playback_.reused_preview_device()) return false;
    const auto path = sourcePath_;
    const auto subtitle = sourceSubtitle_;
    open_item(path.c_str(), subtitle.empty() ? nullptr : subtitle.c_str(), nullptr, false);
    return true;
}

void Player::browse(FileSelection selection, HWND owner) {
    media::ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(dialog.GetAddressOf())))) return;
    constexpr COMDLG_FILTERSPEC filters[] = {
        {L"미디어, 자막 및 재생 목록",
         L"*.mp4;*.m4v;*.mov;*.mkv;*.webm;*.avi;*.wmv;*.ts;*.m2ts;*.mpg;*.mpeg;*.vob;*.3gp;*.ogv;"
         L"*.mp3;*.mp2;*.m4a;*.aac;*.wav;*.flac;*.wma;*.ogg;*.oga;*.opus;"
         L"*.ass;*.ssa;*.smi;*.sami;*.srt;*.vtt;*.m3u8"},
        {L"재생 목록", L"*.m3u8"},
        {L"모든 파일", L"*.*"}
    };
    constexpr COMDLG_FILTERSPEC subtitleFilters[] = {
        {L"자막 파일", L"*.ass;*.ssa;*.smi;*.sami;*.srt;*.vtt"},
        {L"모든 파일", L"*.*"}
    };
    const bool subtitle = selection == FileSelection::subtitle;
    constexpr DWORD appendChoice = 100;
    media::ComPtr<IFileDialogCustomize> customization;
    if (selection == FileSelection::media && SUCCEEDED(dialog.As(&customization)) &&
        FAILED(customization->AddCheckButton(appendChoice, L"재생 목록에 추가", FALSE)))
        customization.Reset();
    dialog->SetFileTypes(subtitle ? ARRAYSIZE(subtitleFilters) : ARRAYSIZE(filters), subtitle ? subtitleFilters : filters);
    dialog->SetTitle(subtitle ? L"자막 열기" :
                     selection == FileSelection::enqueue ? L"재생 목록에 추가" : L"미디어 열기");
    if (selection == FileSelection::enqueue) dialog->SetOkButtonLabel(L"추가");
    FILEOPENDIALOGOPTIONS options{};
    dialog->GetOptions(&options);
    options |= FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_NOCHANGEDIR;
    if (!subtitle) options |= FOS_ALLOWMULTISELECT;
    dialog->SetOptions(options);
    if (!sourcePath_.empty()) {
        std::error_code error;
        const auto path = std::filesystem::absolute(sourcePath_, error);
        media::ComPtr<IShellItem> folder;
        if (!error && SUCCEEDED(SHCreateItemFromParsingName(path.parent_path().c_str(), nullptr, IID_PPV_ARGS(&folder))))
            dialog->SetFolder(folder.Get());
    }
    if (FAILED(dialog->Show(owner ? owner : window_)) || (owner && !IsWindowVisible(owner))) return;
    if (!subtitle) {
        media::ComPtr<IShellItemArray> results;
        DWORD count{};
        if (FAILED(dialog->GetResults(&results)) || FAILED(results->GetCount(&count))) return;
        std::vector<std::wstring> paths;
        paths.reserve(count);
        for (DWORD index = 0; index < count; ++index) {
            media::ComPtr<IShellItem> item;
            PWSTR path{};
            if (SUCCEEDED(results->GetItemAt(index, &item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                paths.emplace_back(path);
                CoTaskMemFree(path);
            }
        }
        BOOL append{};
        if (customization) customization->GetCheckButtonState(appendChoice, &append);
        open_selection(std::move(paths), selection == FileSelection::enqueue || append, owner);
        return;
    }
    media::ComPtr<IShellItem> result;
    PWSTR path{};
    if (SUCCEEDED(dialog->GetResult(&result)) && SUCCEEDED(result->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        load_subtitle(path);
        CoTaskMemFree(path);
    }
}

void Player::reveal_media_file() {
    if (sourcePath_.empty()) return;
    std::error_code error;
    const auto path = std::filesystem::absolute(sourcePath_, error);
    PIDLIST_ABSOLUTE item{};
    if (!error && SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &item, 0, nullptr))) {
        const auto result = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
        CoTaskMemFree(item);
        if (SUCCEEDED(result)) return;
    }
    MessageBoxW(window_, L"파일 위치를 열 수 없습니다. 파일이 이동되었거나 삭제되었는지 확인하세요.",
                title, MB_OK | MB_ICONWARNING);
}

void Player::open_drop(HDROP drop) {
    std::vector<std::wstring> paths;
    {
        struct DropFiles {
            HDROP handle;
            ~DropFiles() { DragFinish(handle); }
        } files{drop};
        const UINT count = DragQueryFileW(files.handle, 0xffffffff, nullptr, 0);
        paths.reserve(count);
        for (UINT index = 0; index < count; ++index) {
            const UINT length = DragQueryFileW(files.handle, index, nullptr, 0);
            if (!length || length == MAXUINT) continue;
            std::wstring path(length + 1, L'\0');
            const UINT copied = DragQueryFileW(files.handle, index, path.data(), length + 1);
            if (!copied) continue;
            path.resize(copied);
            paths.push_back(std::move(path));
        }
    }
    open_selection(std::move(paths));
}

void Player::open_selection(std::vector<std::wstring> paths, bool enqueue, HWND owner) {
    const bool append = enqueue && (!sourcePath_.empty() || !playlist_.empty());
    if (paths.size() == 1 && media::is_playlist_file(paths.front())) {
        open_playlist_file(paths.front().c_str(), append);
        return;
    }
    if (!append && paths.size() == 1 && !media::is_subtitle_path(paths.front())) {
        open(paths.front().c_str());
        return;
    }
    std::vector<media::PlaylistEntry> mediaFiles;
    std::vector<std::wstring> subtitlePaths;
    for (auto& path : paths) {
        if (media::is_playlist_file(path)) {
            MessageBoxW(owner ? owner : window_, L"재생 목록 파일을 하나만 선택하세요.", title, MB_OK | MB_ICONINFORMATION);
            return;
        }
        if (media::is_subtitle_path(path)) subtitlePaths.push_back(std::move(path));
        else mediaFiles.push_back({std::move(path), {}});
    }
    if (mediaFiles.empty()) {
        if (subtitlePaths.empty()) return;
        if (enqueue) {
            MessageBoxW(owner ? owner : window_, L"재생 목록에 추가할 동영상 또는 오디오 파일을 선택하세요.",
                        title, MB_OK | MB_ICONINFORMATION);
        } else if (ready_ && playback_.engine) {
            load_subtitle(subtitlePaths.front().c_str());
        } else if (startPending_ && playback_.engine) {
            pendingSidecar_ = std::move(subtitlePaths.front());
            explicitSidecar_ = true;
        } else {
            set_video_message(L"영상이나 음악 파일을 먼저 열거나 자막과 함께 끌어 놓으세요.");
        }
        return;
    }
    if (mediaFiles.size() == 1) {
        auto& item = mediaFiles.front();
        if (subtitlePaths.size() == 1) item.subtitle = std::move(subtitlePaths.front());
        else if (!subtitlePaths.empty()) {
            const auto stem = std::filesystem::path(item.path).stem().wstring();
            for (auto& candidate : subtitlePaths) {
                const auto name = std::filesystem::path(candidate).stem().wstring();
                if (CompareStringOrdinal(stem.c_str(), -1, name.c_str(), -1, TRUE) == CSTR_EQUAL) {
                    item.subtitle = std::move(candidate);
                    break;
                }
            }
        }
        if (!append) {
            open(item.path.c_str(), item.subtitle.empty() ? nullptr : item.subtitle.c_str());
            return;
        }
    } else if (!subtitlePaths.empty()) {
        const auto below = [](const std::wstring& left, const std::wstring& right) {
            return CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_LESS_THAN;
        };
        std::map<std::wstring, std::wstring, decltype(below)> subtitles(below);
        const auto withoutExtension = [](const std::wstring& path) {
            return std::filesystem::path(path).replace_extension().native();
        };
        for (auto& subtitle : subtitlePaths) subtitles.try_emplace(withoutExtension(subtitle), std::move(subtitle));
        for (auto& item : mediaFiles) {
            const auto match = subtitles.find(withoutExtension(item.path));
            if (match != subtitles.end()) item.subtitle = match->second;
        }
    }
    set_playlist(std::move(mediaFiles), append);
}

void Player::open_playlist_file(const wchar_t* path, bool append, const media::PlayOptions& options) {
    try {
        playlistLoader_.start(window_, path, options.subtitle, options.audioOutput, append);
    } catch (...) {
        MessageBoxW(window_, L"로컬 재생 목록을 읽을 수 없습니다.", title, MB_OK | MB_ICONWARNING);
    }
}

void Player::set_playlist(std::vector<media::PlaylistEntry> entries, bool append, const wchar_t* requestedEndpoint) {
    playlistLoader_.cancel();
    if (!append) media::close_playlist_for_update(playlistDialog_);
    cancel_playlist_prefetch();
    if (append) {
        media::prepare_playlist_append(playlistDialog_);
        if (playlist_.empty()) {
            playlist_.reserve(entries.size() + 1);
            playlist_.push_back({sourcePath_, externalSubtitle_.empty() ? sourceSubtitle_ : externalSubtitle_});
        }
        playlist_.insert(playlist_.end(), std::make_move_iterator(entries.begin()),
                         std::make_move_iterator(entries.end()));
    } else {
        playlist_ = std::move(entries);
    }
    if (!playlistRepeat_.has_value()) playlistRepeat_ = ui::read_setting(title, L"PlaylistRepeat", 0) != 0;
    ++playlistRevision_;
    if (append) {
        media::notify_playlist_append(playlistDialog_, playlist_.size());
        arm_playlist_prefetch();
    } else open_playlist_item(0, requestedEndpoint);
}

void Player::save_playlist() {
    if (playlist_.empty() || playlistSaving_) return;
    media::ComPtr<IFileSaveDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return;
    constexpr COMDLG_FILTERSPEC format{L"재생 목록 (*.m3u8)", L"*.m3u8"};
    dialog->SetFileTypes(1, &format);
    dialog->SetDefaultExtension(L"m3u8");
    dialog->SetTitle(L"재생 목록 저장");
    dialog->SetFileName(L"재생 목록");
    FILEOPENDIALOGOPTIONS options{};
    if (SUCCEEDED(dialog->GetOptions(&options)))
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_STRICTFILETYPES |
                           FOS_OVERWRITEPROMPT | FOS_NOCHANGEDIR);
    if (FAILED(dialog->Show(window_))) return;
    media::ComPtr<IShellItem> result;
    PWSTR path{};
    if (FAILED(dialog->GetResult(&result)) || FAILED(result->GetDisplayName(SIGDN_FILESYSPATH, &path))) return;
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> ownedPath(path, CoTaskMemFree);
    try {
        playlistSave_ = std::jthread([window = window_, destination = std::wstring(path), entries = playlist_] {
            PostMessageW(window, playlist_saved, media::write_playlist(destination.c_str(), entries), 0);
        });
        playlistSaving_ = true;
    } catch (...) {
        MessageBoxW(window_, L"재생 목록을 저장할 수 없습니다.", title, MB_OK | MB_ICONWARNING);
    }
}

bool Player::move_playlist(int direction) {
    if (playlist_.empty() || (direction < 0 ? playlistIndex_ == 0 : playlistIndex_ + 1 == playlist_.size())) return false;
    return open_playlist_item(direction < 0 ? playlistIndex_ - 1 : playlistIndex_ + 1);
}

bool Player::open_playlist_item(size_t index, const wchar_t* requestedEndpoint) {
    if (index >= playlist_.size()) return false;
    playlistIndex_ = index;
    if (playlistDialog_) PostMessageW(playlistDialog_, media::playlist_current_changed, 0, 0);
    const auto item = playlist_[index];
    open_item(item.path.c_str(), item.subtitle.empty() ? nullptr : item.subtitle.c_str(), requestedEndpoint);
    return true;
}

size_t Player::next_playlist_index() const noexcept {
    if (!playlist_.empty() && playlistIndex_ + 1 < playlist_.size()) return playlistIndex_ + 1;
    if (playlist_.size() > 1 && playlistRepeat_.value_or(false)) return 0;
    return playlist_.size();
}

void Player::arm_playlist_prefetch() {
    if (prefetchState_ == PrefetchState::retiring) return;
    if (!prefetchedRender_ && next_playlist_index() == playlist_.size()) return;
    if (activeSeek_ || keySeek_ || dragSeek_ || scrubTarget_) return;
    if (!playing_ || minimized_ || !ready_ || startPending_) {
        if (prefetchedRender_) SetTimer(window_, playlistPrefetchTimer, playlistPrefetchReleaseDelay, nullptr);
        else KillTimer(window_, playlistPrefetchTimer);
        return;
    }
    if (loopStart_) return;
    const double seconds = (duration_ - playback_.engine->GetCurrentTime()) / playbackRate_;
    if (prefetchedRender_) {
        if (!std::isfinite(seconds) || seconds > playlistPrefetchKeepSeconds)
            SetTimer(window_, playlistPrefetchTimer, playlistPrefetchReleaseDelay, nullptr);
        else KillTimer(window_, playlistPrefetchTimer);
    } else if (std::isfinite(seconds) && seconds >= 0.35) {
        SetTimer(window_, playlistPrefetchTimer,
                 static_cast<UINT>(std::clamp((seconds - 0.85) * 1000, 15.0, 3600000.0)), nullptr);
    }
}

void Player::update_playlist_prefetch() {
    if (prefetchState_ == PrefetchState::retiring) {
        cancel_playlist_prefetch();
        arm_playlist_prefetch();
        return;
    }
    if (keySeek_ || activeSeek_ || dragSeek_ || scrubTarget_) return;
    if (!playing_ || minimized_ || !ready_ || startPending_ || playback_.engine->IsPaused()) {
        cancel_playlist_prefetch();
        return;
    }
    if (playback_.engine->IsSeeking()) return;
    const double seconds = (duration_ - playback_.engine->GetCurrentTime()) / playbackRate_;
    if (prefetchedRender_) {
        if (!std::isfinite(seconds) || seconds > playlistPrefetchKeepSeconds) {
            cancel_playlist_prefetch();
            arm_playlist_prefetch();
        }
        return;
    }
    const auto next = next_playlist_index();
    if (loopStart_ || next == playlist_.size()) return;
    if (seconds > 1.0) { arm_playlist_prefetch(); return; }
    if (!std::isfinite(seconds) || seconds < 0.25) return;
    if (audioOutput_ && !audioOutput_->available()) return;
    const auto& path = playlist_[next].path;
    const auto container = video_container(path.c_str());
    if (path.size() < 7 || path[1] != L':' || path[2] != L'\\' || container == VideoContainer::other) return;
    const wchar_t drive[]{path[0], L':', L'\\', L'\0'};
    if (GetDriveTypeW(drive) != DRIVE_FIXED ||
        !GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &prefetchedFile_) ||
        (prefetchedFile_.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_OFFLINE |
                                             FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS))) return;
    RECT area{};
    GetClientRect(video_, &area);
    prefetchedRender_ = CreateWindowExW(0, renderClass, nullptr, WS_CHILD,
        0, 0, area.right, area.bottom, video_, nullptr, instance_, nullptr);
    if (!prefetchedRender_) return;
    const bool composition = use_composition(path.c_str(), container);
    const auto endpoint = audioOutput_ ? audioOutput_->id.c_str() : nullptr;
    if (FAILED(prefetchedPlayback_.open(window_, prefetchedRender_, path.c_str(), 0, nullptr,
                                        composition, endpoint, &playback_))) {
        cancel_playlist_prefetch();
        return;
    }
    prefetchedPath_ = path;
    if (endpoint) prefetchedEndpoint_ = endpoint;
}

bool Player::use_composition(const wchar_t* path, VideoContainer container) const {
    return container != VideoContainer::mp4 &&
        (!backgroundTest_ || !GetEnvironmentVariableW(L"FW3_MEDIA_QA_WINDOW_OUTPUT", nullptr, 0)) &&
        (container != VideoContainer::webm || !media::webm_requires_window_output(path));
}

void Player::cancel_playlist_prefetch() {
    KillTimer(window_, playlistPrefetchTimer);
    if (!prefetchedRender_) return;
    const bool measureRetirement = backgroundTest_ && prefetchState_ == PrefetchState::retiring;
    LARGE_INTEGER begin{};
    if (measureRetirement) QueryPerformanceCounter(&begin);
    prefetchedPlayback_.close();
    DestroyWindow(std::exchange(prefetchedRender_, nullptr));
    prefetchedPath_.clear();
    prefetchedEndpoint_.clear();
    prefetchState_ = PrefetchState::opening;
    if (measureRetirement) {
        LARGE_INTEGER end{}, frequency{};
        QueryPerformanceCounter(&end);
        QueryPerformanceFrequency(&frequency);
        qaOpenTiming_.shutdownUs = (end.QuadPart - begin.QuadPart) * 1000000 / frequency.QuadPart;
    }
}

void Player::append_playlist_menu(HMENU menu, bool inlineCommands) const {
    if (playlist_.empty()) {
        AppendMenuW(menu, MF_STRING, enqueueFiles, L"재생 목록에 추가…\tCtrl+Shift+O");
        return;
    }
    const HMENU navigation = inlineCommands ? menu : CreatePopupMenu();
    if (!navigation) return;
    AppendMenuW(navigation, MF_STRING | (playlistIndex_ ? 0 : MF_GRAYED), previousFile, L"이전 파일\tCtrl+Page Up");
    AppendMenuW(navigation, MF_STRING | (playlistIndex_ + 1 < playlist_.size() ? 0 : MF_GRAYED),
                nextFile, L"다음 파일\tCtrl+Page Down");
    AppendMenuW(navigation, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(navigation, MF_STRING, choosePlaylistItem, L"파일 선택…\tF6");
    AppendMenuW(navigation, MF_STRING, enqueueFiles, L"파일 추가…\tCtrl+Shift+O");
    AppendMenuW(navigation, MF_STRING | (playlistSaving_ ? MF_GRAYED : 0), savePlaylist, L"재생 목록 저장…");
    AppendMenuW(navigation, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(navigation, MF_STRING | (playlistRepeat_.value_or(false) ? MF_CHECKED : 0),
                togglePlaylistRepeat, L"재생 목록 반복");
    if (inlineCommands) return;
    const auto label = L"재생 목록 (" + std::to_wstring(playlistIndex_ + 1) + L"/" + std::to_wstring(playlist_.size()) + L")";
    if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(navigation), label.c_str())) DestroyMenu(navigation);
}

void Player::playlist_menu() {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    append_playlist_menu(menu, true);
    const HWND button = bar_.controls().playlist;
    RECT area{};
    GetWindowRect(button, &area);
    const UINT command = track_media_menu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, area.left, area.top, button);
    if (command) SendMessageW(window_, WM_COMMAND, command, 0);
}

void Player::show_playlist() {
    if (playlistDialog_) return;
    if (playlist_.empty()) {
        browse(FileSelection::enqueue);
        return;
    }
    const auto selected = media::choose_playlist_item(window_, instance_, theme_, playlist_.size(), playlistIndex_, playlistDialog_,
        [this](size_t index) -> std::wstring_view {
            if (index >= playlist_.size()) return {};
            return playlist_[index].path;
        },
        [this](size_t index, std::optional<size_t> swapWith) {
            if (index >= playlist_.size()) return false;
            if (swapWith) {
                if (*swapWith >= playlist_.size()) return false;
                std::swap(playlist_[index], playlist_[*swapWith]);
                if (index == playlistIndex_) playlistIndex_ = *swapWith;
                else if (*swapWith == playlistIndex_) playlistIndex_ = index;
            } else {
                if (index == playlistIndex_) return false;
                playlist_.erase(playlist_.begin() + index);
                if (index < playlistIndex_) --playlistIndex_;
            }
            ++playlistRevision_;
            cancel_playlist_prefetch();
            arm_playlist_prefetch();
            return true;
        },
        [this](HWND owner) { browse(FileSelection::enqueue, owner); });
    if (selected && (*selected != playlistIndex_ || !playback_.engine) && open_playlist_item(*selected))
        playlistLoader_.cancel();
}

void Player::load_subtitle(const wchar_t* path) {
    pendingSidecar_.clear();
    try {
        externalSubtitleLoader_.start(window_, path, media::SubtitleLoader::Metadata::none,
                                      media::SubtitleLoader::SidecarMode::explicitFile);
        externalLoading_ = true;
    } catch (...) {
        externalLoading_ = false;
        MessageBoxW(window_, L"자막 파일을 읽을 수 없습니다.", title, MB_OK | MB_ICONWARNING);
    }
}

void Player::apply_external_subtitle(WPARAM generation) {
    auto update = externalSubtitleLoader_.take(generation);
    if (!update) return;
    externalLoading_ = false;
    if (update->sidecar && subtitles_.use_prepared(*update->sidecar->track)) {
        autoEmbedded_ = false;
        subtitleHidden_ = false;
        externalSubtitle_ = std::move(update->sidecar->path);
        activeSubtitle_ = externalTrack;
        update_subtitle_button();
        refresh_subtitle(true);
    } else {
        MessageBoxW(window_, L"자막 파일을 읽을 수 없습니다.", title, MB_OK | MB_ICONWARNING);
    }
}

void Player::refresh_subtitle(bool force) {
    if (minimized_) {
        subtitles_.hide();
        set_subtitle_interval(0);
        return;
    }
    if (subtitleHidden_ || !subtitles_.loaded() || !playback_.engine) {
        set_subtitle_interval(0);
        return;
    }
    const double time = activeSeek_ || previewVisible_ ? std::numeric_limits<double>::quiet_NaN() :
        playback_.engine->GetCurrentTime() - static_cast<double>(subtitleDelayMs_) / 1000.0;
    const auto delay = subtitles_.display(video_, hasVideo_ ? render_ : video_, time, playbackRate_, force);
    set_subtitle_interval(playing_ ? delay : 0);
}

void Player::set_subtitle_interval(UINT delay) {
    if (delay == subtitleInterval_) return;
    if (delay && SetTimer(window_, subtitleTimer, delay, nullptr)) {
        subtitleInterval_ = delay;
    } else {
        KillTimer(window_, subtitleTimer);
        subtitleInterval_ = 0;
    }
}

void Player::reset_file_metadata() {
    videoClickWasPaused_.reset();
    videoPress_.reset();
    if (video_ && GetCapture() == video_) ReleaseCapture();
    ++mediaRevision_;
    statisticsMeasurement_.reset();
    KillTimer(window_, sidecarTimer);
    set_subtitle_interval(0);
    subtitleLoader_.cancel();
    externalSubtitleLoader_.cancel();
    subtitles_.reset();
    embeddedTracks_.clear();
    embeddedFonts_.clear();
    chapters_.clear();
    bar_.set_chapter_marks({});
    pendingMetadataPath_.clear();
    pendingSidecar_.clear();
    externalSubtitle_.clear();
    activeSubtitle_ = noTrack;
    subtitleDelayMs_ = 0;
    autoEmbedded_ = embeddedLoading_ = externalLoading_ = subtitleHidden_ = false;
    update_subtitle_button();
}

void Player::update_subtitle_button() {
    bar_.set_subtitle_status(subtitles_.loaded(), !subtitleHidden_, subtitleDelayMs_);
}

bool Player::subtitle_command(UINT command) {
    if (externalLoading_ && (command == subtitleOff || command == subtitleExternal ||
        (command >= embeddedTrackBase && command - embeddedTrackBase < embeddedTracks_.size()))) {
        externalSubtitleLoader_.cancel();
        externalLoading_ = false;
    }
    if (command >= embeddedTrackBase && command - embeddedTrackBase < embeddedTracks_.size()) {
        const auto index = static_cast<int>(command - embeddedTrackBase);
        if (index == activeSubtitle_ || subtitles_.load_embedded(embeddedTracks_[static_cast<size_t>(index)], embeddedFonts_)) {
            activeSubtitle_ = index;
            subtitleHidden_ = false;
        }
    } else {
        switch (command) {
        case openSubtitle:
            if (playback_.engine) browse(FileSelection::subtitle);
            return true;
        case toggleSubtitleVisibility:
            if (subtitles_.loaded()) {
                subtitleHidden_ = !subtitleHidden_;
                if (subtitleHidden_) subtitles_.hide();
                update_subtitle_button();
                refresh_subtitle(true);
            }
            return true;
        case subtitleOff:
            subtitles_.clear();
            subtitleHidden_ = false;
            pendingSidecar_.clear();
            activeSubtitle_ = noTrack;
            break;
        case subtitleExternal:
            if (activeSubtitle_ == externalTrack) {
                subtitleHidden_ = false;
                update_subtitle_button();
                refresh_subtitle(true);
            } else if (!externalSubtitle_.empty()) load_subtitle(externalSubtitle_.c_str());
            return true;
        case subtitleEarlier:
        case subtitleLater:
        case subtitleReset:
            if (subtitles_.loaded()) {
                if (command == subtitleReset) subtitleDelayMs_ = 0;
                else subtitleDelayMs_ += command == subtitleLater ? subtitleStepMs : -subtitleStepMs;
                update_subtitle_button();
                refresh_subtitle(true);
            }
            return true;
        default:
            return false;
        }
    }
    autoEmbedded_ = false;
    update_subtitle_button();
    refresh_subtitle(true);
    return true;
}

void Player::update_file_metadata(WPARAM generation) {
    auto update = subtitleLoader_.take(generation);
    if (!update) return;
    if (update->done) embeddedLoading_ = false;
    if (!update->chapters.empty()) {
        chapters_ = std::move(update->chapters);
        update_chapter_marks();
    }
    if (autoEmbedded_ && !subtitles_.loaded() && update->sidecar &&
        subtitles_.use_prepared(*update->sidecar->track)) {
        externalSubtitle_ = std::move(update->sidecar->path);
        autoEmbedded_ = false;
        activeSubtitle_ = externalTrack;
        update_subtitle_button();
        refresh_subtitle(true);
    }
    if (!update->tracks.empty()) {
        embeddedTracks_ = std::move(update->tracks);
        embeddedFonts_ = std::move(update->fonts);
        if (autoEmbedded_ && activeSubtitle_ == noTrack) {
            const auto preferred = std::find_if(embeddedTracks_.begin(), embeddedTracks_.end(),
                [](const auto& track) { return track.preferred; });
            const auto index = preferred == embeddedTracks_.end() ? 0 : preferred - embeddedTracks_.begin();
            if (subtitles_.load_embedded(embeddedTracks_[static_cast<size_t>(index)], embeddedFonts_))
                activeSubtitle_ = static_cast<int>(index);
            autoEmbedded_ = false;
            update_subtitle_button();
            refresh_subtitle(true);
        }
    }
    bool repaint = false;
    for (auto& packet : update->packets) {
        if (packet.track >= embeddedTracks_.size()) continue;
        if (activeSubtitle_ >= 0 && packet.track == static_cast<size_t>(activeSubtitle_)) {
            subtitles_.append(packet.cue);
            repaint = true;
        }
        embeddedTracks_[packet.track].cues.push_back(std::move(packet.cue));
    }
    if (repaint) refresh_subtitle();
}

void Player::append_subtitle_menu(HMENU menu, bool inlineSync) {
    AppendMenuW(menu, MF_STRING | (playback_.engine ? 0 : MF_GRAYED), openSubtitle, L"자막 열기\tCtrl+L");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const auto firstTrack = static_cast<UINT>(GetMenuItemCount(menu));
    AppendMenuW(menu, MF_STRING, subtitleOff, L"자막 트랙 끄기");
    if (!externalSubtitle_.empty()) {
        const auto lastSlash = externalSubtitle_.find_last_of(L"\\/");
        auto leaf = externalSubtitle_.substr(lastSlash == std::wstring::npos ? 0 : lastSlash + 1);
        std::replace(leaf.begin(), leaf.end(), L'&', L'＆');
        const auto label = L"외부 자막 — " + leaf;
        AppendMenuW(menu, MF_STRING, subtitleExternal, label.c_str());
    }
    for (size_t i = 0; i < embeddedTracks_.size(); ++i)
        AppendMenuW(menu, MF_STRING, embeddedTrackBase + i, embeddedTracks_[i].name.c_str());
    const auto lastTrack = static_cast<UINT>(GetMenuItemCount(menu) - 1);
    const auto selectedTrack = static_cast<UINT>(activeSubtitle_ < 0 ? (activeSubtitle_ == noTrack ? 0 : 1) :
        (externalSubtitle_.empty() ? 1 : 2) + activeSubtitle_);
    CheckMenuRadioItem(menu, firstTrack, lastTrack, firstTrack + selectedTrack, MF_BYPOSITION);
    if (embeddedLoading_ && embeddedTracks_.empty())
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"내장 자막 확인 중");
    if (externalLoading_)
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"외부 자막 읽는 중");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const bool loaded = subtitles_.loaded();
    const UINT visibility = !loaded ? MF_GRAYED : subtitleHidden_ ? MF_UNCHECKED : MF_CHECKED;
    AppendMenuW(menu, MF_STRING | visibility,
                toggleSubtitleVisibility, L"자막 표시\tV");
    const auto appendSync = [](HMENU sync, const wchar_t* resetLabel) {
        AppendMenuW(sync, MF_STRING, subtitleEarlier, L"100ms 앞당기기\tCtrl+←");
        AppendMenuW(sync, MF_STRING, subtitleLater, L"100ms 늦추기\tCtrl+→");
        AppendMenuW(sync, MF_STRING, subtitleReset, resetLabel);
    };
    if (inlineSync) {
        if (!loaded) return;
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        wchar_t resetLabel[64]{};
        swprintf_s(resetLabel, L"싱크 초기화 (%+.1f초)\tCtrl+0", static_cast<double>(subtitleDelayMs_) / 1000.0);
        appendSync(menu, resetLabel);
    } else if (const HMENU sync = CreatePopupMenu()) {
        wchar_t label[48]{};
        swprintf_s(label, L"자막 싱크 (%+.1f초)", static_cast<double>(subtitleDelayMs_) / 1000.0);
        appendSync(sync, L"초기화\tCtrl+0");
        if (!AppendMenuW(menu, MF_POPUP | (loaded ? 0 : MF_GRAYED),
                         reinterpret_cast<UINT_PTR>(sync), label)) DestroyMenu(sync);
    }
}

void Player::show_subtitle_menu() {
    if (!ready_ || !playback_.engine) return;
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    append_subtitle_menu(menu, true);
    const HWND button = bar_.controls().subtitles;
    RECT area{};
    GetWindowRect(button, &area);
    const UINT command = track_media_menu(menu, TPM_LEFTALIGN | TPM_BOTTOMALIGN, area.left, area.top, button);
    if (command) SendMessageW(window_, WM_COMMAND, command, 0);
}

void Player::append_navigation_menu(HMENU menu) {
    append_resume_menu(menu);
    AppendMenuW(menu, MF_STRING | (can_jump_to_time() ? 0 : MF_GRAYED), jumpToTime, L"시각으로 이동…\tCtrl+G");
    append_chapter_menu(menu);
    append_bookmark_menu(menu);
}

UINT Player::track_media_menu(HMENU menu, UINT flags, int x, int y, HWND trigger) {
    const auto mediaRevision = mediaRevision_;
    const auto playlistRevision = playlistRevision_;
    const UINT command = ui::track_popup_menu(ui_, menu, flags, x, y, window_, {}, trigger);
    DestroyMenu(menu);
    // The menu pumps messages, including playback events that can advance the playlist.
    return mediaRevision == mediaRevision_ && playlistRevision == playlistRevision_ ? command : 0;
}

void Player::append_playback_menu(HMENU menu) {
    const auto add_group = [&](const wchar_t* label, auto populate) {
        const HMENU group = CreatePopupMenu();
        if (!group) return;
        populate(group);
        if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(group), label)) DestroyMenu(group);
    };
    append_rate_menu(menu);
    if (ready_ && playback_.engine) {
        add_group(L"자막", [&](HMENU group) { append_subtitle_menu(group); });
    }
    add_group(L"음성", [&](HMENU group) { append_volume_menu(group); });
    add_group(L"이동 및 구간 반복", [&](HMENU group) {
        append_navigation_menu(group);
        append_loop_menu(group);
    });
    if (hasVideo_) {
        add_group(L"프레임 및 캡처", [&](HMENU group) {
            append_frame_menu(group);
            AppendMenuW(group, MF_STRING, saveFrame, L"현재 화면 저장\tCtrl+Shift+S");
            AppendMenuW(group, MF_STRING, openFrameFolder, L"캡처 폴더 열기");
        });
    }
    AppendMenuW(menu, MF_STRING, playbackStatistics, L"재생 통계\tF4");
}

void Player::video_menu(LPARAM location) {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, openFile, L"열기…\tCtrl+O");
    if (playback_.engine) {
        AppendMenuW(menu, MF_STRING | (ready_ && !startPending_ && !frameStepPending_ ? 0 : MF_GRAYED),
                    playPause, playing_ ? L"일시 정지\tSpace" : L"재생\tSpace");
    }
    AppendMenuW(menu, MF_STRING, fullscreen, fullScreen_ ? L"전체 화면 종료\tF" : L"전체 화면\tF");
    if (playback_.engine) {
        if (!sourcePath_.empty()) AppendMenuW(menu, MF_STRING, revealMediaFile, L"파일 위치 열기");
        if (fullScreen_)
            AppendMenuW(menu, MF_STRING, showFullscreenToolbar, L"재생 막대로 이동\tTab");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        append_playback_menu(menu);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    append_playlist_menu(menu);
    append_always_on_top_menu(menu);
    POINT screen{GET_X_LPARAM(location), GET_Y_LPARAM(location)};
    if (location == -1) {
        RECT area{};
        GetWindowRect(video_, &area);
        screen = {(area.left + area.right) / 2, (area.top + area.bottom) / 2};
    }
    const UINT command = track_media_menu(menu, TPM_RIGHTBUTTON, screen.x, screen.y);
    if (command) SendMessageW(window_, WM_COMMAND, command, 0);
}

void Player::timeline_menu(HWND anchor, LPARAM location) {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    append_navigation_menu(menu);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    append_loop_commands(menu);
    RECT area{};
    GetWindowRect(anchor, &area);
    const bool clock = anchor == bar_.controls().time;
    const int x = clock ? area.right : location == -1 ? (area.left + area.right) / 2 : GET_X_LPARAM(location);
    const UINT flags = TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | (clock ? TPM_RIGHTALIGN : TPM_LEFTALIGN);
    const UINT command = track_media_menu(menu, flags, x, area.top, anchor);
    if (command) SendMessageW(window_, WM_COMMAND, command, 0);
}

void Player::preferences() {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    if (!playback_.engine) AppendMenuW(menu, MF_STRING, audioOutputSettings, L"오디오 출력 장치…");
    append_always_on_top_menu(menu);
    if (const HMENU themes = CreatePopupMenu()) {
        AppendMenuW(themes, MF_STRING, themeLight, L"밝은 테마");
        AppendMenuW(themes, MF_STRING, themeDark, L"어두운 테마");
        CheckMenuRadioItem(themes, themeLight, themeDark, theme_ == ui::Theme::dark ? themeDark : themeLight, MF_BYCOMMAND);
        if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(themes), L"테마")) DestroyMenu(themes);
    }
    append_playlist_menu(menu);
    if (playback_.engine) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        append_playback_menu(menu);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, showShortcuts, L"키보드 단축키\tF1");
    const HWND button = bar_.controls().settings;
    RECT area{};
    GetWindowRect(button, &area);
    const UINT command = track_media_menu(menu, TPM_RIGHTALIGN | TPM_BOTTOMALIGN, area.right, area.top, button);
    if (command) SendMessageW(window_, WM_COMMAND, command, 0);
}

INT_PTR CALLBACK shortcuts_dialog(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_INITDIALOG) {
        auto& appearance = *reinterpret_cast<ui::DialogAppearance*>(lp);
        SetWindowLongPtrW(window, DWLP_USER, lp);
        appearance.apply(window, GetDpiForWindow(window));
        (void)ui::style_button(GetDlgItem(window, IDCANCEL), ui::Button::secondary);
        return TRUE;
    }
    if (message == WM_DRAWITEM) {
        const auto appearance = reinterpret_cast<const ui::DialogAppearance*>(GetWindowLongPtrW(window, DWLP_USER));
        if (appearance) return ui::draw_button(appearance->core, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    }
    if (message == WM_COMMAND && LOWORD(wp) == IDCANCEL) {
        EndDialog(window, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

void Player::show_shortcuts() {
    ui::DialogAppearance appearance(theme_);
    DialogBoxParamW(instance_, L"MEDIA_SHORTCUTS", window_, shortcuts_dialog, reinterpret_cast<LPARAM>(&appearance));
}

void Player::append_volume_menu(HMENU menu) {
    AppendMenuW(menu, MF_STRING, toggleMute, volume_.active ? L"음소거\tM" : L"음소거 해제\tM");
    AppendMenuW(menu, MF_STRING, audioOutputSettings, L"오디오 출력 장치…");
    append_audio_tracks(menu);
}

void Player::volume_menu(HWND anchor) {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    append_volume_menu(menu);
    RECT area{};
    GetWindowRect(anchor, &area);
    const UINT command = track_media_menu(menu, TPM_RIGHTBUTTON | TPM_RIGHTALIGN | TPM_BOTTOMALIGN,
                                          area.right, area.top, anchor);
    if (command == audioOutputSettings) choose_audio_output(anchor);
    else if (command == toggleMute) toggle_mute();
    else if (command) audio_command(command);
}

void Player::choose_audio_output(HWND anchor) {
    std::vector<media::AudioOutput> outputs;
    if (FAILED(media::list_audio_outputs(outputs))) {
        MessageBoxW(window_, L"오디오 장치 목록을 열 수 없습니다.", title, MB_OK | MB_ICONWARNING);
        return;
    }
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, 1, L"Windows 기본 장치");
    UINT selected = 1;
    for (size_t index = 0; index < outputs.size(); ++index) {
        const auto item = static_cast<UINT>(index + 2);
        auto label = outputs[index].name.empty() ? L"오디오 장치 " + std::to_wstring(index + 1) : outputs[index].name;
        std::replace(label.begin(), label.end(), L'&', L'＆');
        AppendMenuW(menu, MF_STRING, item, label.c_str());
        if (audioOutput_ && outputs[index].id == audioOutput_->id) selected = item;
    }
    CheckMenuRadioItem(menu, 1, static_cast<UINT>(outputs.size() + 1), selected, MF_BYCOMMAND);
    if (!anchor) anchor = bar_.controls().settings;
    RECT area{};
    GetWindowRect(anchor, &area);
    const auto command = ui::track_popup_menu(ui_, menu, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_BOTTOMALIGN,
                                               area.right, area.top, window_, {}, anchor);
    DestroyMenu(menu);
    if (!command || command > outputs.size() + 1) return;
    if ((command == 1 && !audioOutput_) || (command != 1 && command == selected)) return;
    if (playback_.engine) {
        // Switching the live stream back requires the current default device's ID.
        const auto defaultId = command == 1 ? media::default_audio_endpoint() : std::wstring{};
        const auto& endpoint = command == 1 ? defaultId : outputs[command - 2].id;
        if (endpoint.empty() || FAILED(playback_.set_audio_endpoint(endpoint.c_str()))) {
            MessageBoxW(window_, L"선택한 오디오 장치로 전환할 수 없습니다.", title, MB_OK | MB_ICONWARNING);
            return;
        }
    }
    if (command == 1) audioOutput_.reset();
    else audioOutput_ = std::move(outputs[command - 2]);
    cancel_playlist_prefetch();
    arm_playlist_prefetch();
}


bool Player::can_step_frame() const {
    const auto& engine = playback_.engine;
    return engine && ready_ && !startPending_ && !frameStepPending_ && !activeSeek_ && !scrubTarget_ && !keySeek_ &&
           engine->IsPaused() && engine->HasVideo();
}

void Player::append_frame_menu(HMENU menu) {
    AppendMenuW(menu, MF_STRING | (can_step_frame() ? 0 : MF_GRAYED), nextFrame, L"다음 프레임\t.");
}

void Player::append_rate_menu(HMENU menu) {
    const HMENU rates = CreatePopupMenu();
    if (!rates) return;
    const bool available = ready_ && !startPending_ && !frameStepPending_;
    append_rate_commands(rates, available);
    if (!AppendMenuW(menu, MF_POPUP | (available ? 0 : MF_GRAYED), reinterpret_cast<UINT_PTR>(rates), L"재생 속도"))
        DestroyMenu(rates);
}

void Player::append_rate_commands(HMENU menu, bool available) {
    UINT selected = playbackRateBase;
    for (UINT index = 0; index < playbackRateCount; ++index) {
        const double rate = playbackRates[index];
        wchar_t label[16]{};
        swprintf_s(label, L"%.3g×", rate);
        const UINT command = playbackRateBase + index;
        const UINT state = available && playback_.supports_rate(rate) ? 0 : MF_GRAYED;
        AppendMenuW(menu, MF_STRING | state, command, label);
        if (rate == playbackRate_) selected = command;
    }
    CheckMenuRadioItem(menu, playbackRateBase, playbackRateBase + playbackRateCount - 1, selected, MF_BYCOMMAND);
}

void Player::transport_menu() {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    append_rate_commands(menu, ready_ && !startPending_ && !frameStepPending_);
    if (hasVideo_) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        append_frame_menu(menu);
    }
    const HWND button = bar_.controls().play;
    RECT area{};
    GetWindowRect(button, &area);
    const UINT command = track_media_menu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_CENTERALIGN,
                                          area.left + (area.right - area.left) / 2, area.top, button);
    if (command) SendMessageW(window_, WM_COMMAND, command, 0);
}

bool Player::rate_command(UINT command) {
    if (command < playbackRateBase || command - playbackRateBase >= playbackRateCount) return false;
    const double rate = playbackRates[command - playbackRateBase];
    if (ready_ && !startPending_ && !frameStepPending_ && rate != playbackRate_ && playback_.set_rate(rate)) {
        playbackRate_ = rate;
        refresh_subtitle();
        arm_loop();
        arm_playlist_prefetch();
    }
    return true;
}

void Player::append_audio_tracks(HMENU menu) {
    if (!playback_.engine || !ready_ || startPending_ || !playback_.engine->HasAudio()) return;
    const auto tracks = playback_.audio_tracks(true);
    if (tracks.size() < 2) return;
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const auto count = std::min(static_cast<size_t>(embeddedTrackBase - audioTrackBase), tracks.size());
    for (size_t index = 0; index < count; ++index) {
        const auto& track = tracks[index];
        auto label = L"트랙 " + std::to_wstring(index + 1);
        if (!track.name.empty()) label += L" · " + track.name;
        std::replace(label.begin(), label.end(), L'&', L'＆');
        AppendMenuW(menu, MF_STRING | (track.selected ? MF_CHECKED : 0), audioTrackBase + index, label.c_str());
    }
}

bool Player::audio_command(UINT command) {
    if (command < audioTrackBase || command >= embeddedTrackBase) return false;
    if (!ready_ || startPending_) return true;
    pendingAudioTrack_ = command - audioTrackBase;
    if (backgroundTest_ && (activeSeek_ || frameStepPending_)) ++qaDeferredAudioTracks_;
    if (apply_pending_audio_track()) {
        progress();
        refresh_subtitle();
        arm_loop();
    }
    return true;
}

bool Player::apply_pending_audio_track() {
    if (!pendingAudioTrack_ || activeSeek_ || frameStepPending_) return false;
    const auto index = *std::exchange(pendingAudioTrack_, std::nullopt);
    const auto tracks = playback_.audio_tracks(false);
    return index < tracks.size() && playback_.select_audio_track(tracks, tracks[index].index);
}

double Player::saved_position() {
    if (!saveResumePosition_ || sourcePath_.empty()) return 0;
    if (positionKey_.empty()) positionKey_ = position_key(sourcePath_.c_str());
    if (positionKey_.empty()) return 0;
    if (const auto pending = positionWrites_.pending(positionKey_)) return *pending;
    if (!savedPosition_) savedPosition_ = read_saved_position(positionKey_.c_str());
    return *savedPosition_;
}

void Player::save_position() {
    const auto& engine = playback_.engine;
    if (!saveResumePosition_ || !engine || !ready_ || startPending_ || engine->IsSeeking() || sourcePath_.empty()) return;
    const bool ended = engine->IsEnded();
    const double seconds = ended ? 0 : engine->GetCurrentTime();
    if (!ended && (!std::isfinite(seconds) || seconds < 1 || seconds >= duration_)) return;
    if (positionKey_.empty()) positionKey_ = position_key(sourcePath_.c_str());
    if (positionKey_.empty()) return;
    const auto pending = positionWrites_.pending(positionKey_);
    const auto previous = pending ? pending : savedPosition_;
    if (previous == seconds) return;
    if (positionWrites_.enqueue(positionKey_, seconds, !previous)) savedPosition_.reset();
    else {
        positionWrites_.flush();
        if ((!previous && read_saved_position(positionKey_.c_str()) == seconds) ||
            ui::write_setting_data(title, positionKey_.c_str(), &seconds, sizeof(seconds)))
            savedPosition_ = seconds;
    }
}

void Player::append_resume_menu(HMENU menu) {
    if (!ready_ || startPending_) return;
    const double seconds = saved_position();
    if (seconds < 1 || seconds >= duration_) return;
    wchar_t time[24]{};
    ui::format_media_time(time, seconds);
    const auto label = std::wstring(L"이어서 보기 · ") + time + L"	Ctrl+R";
    AppendMenuW(menu, MF_STRING, resumePosition, label.c_str());
}

void Player::resume_position() {
    if (!ready_ || startPending_ || frameStepPending_) return;
    const double seconds = saved_position();
    if (seconds < 1 || seconds >= duration_) return;
    seek(seconds);
    if (playback_.engine->IsPaused()) {
        const auto result = playback_.engine->Play();
        if (FAILED(result)) fail(result);
    }
}

std::span<const media::Chapter> Player::available_chapters() const {
    const auto limit = std::lower_bound(chapters_.begin(), chapters_.end(), duration_ * 1000,
        [](const media::Chapter& chapter, double end) { return static_cast<double>(chapter.startMs) < end; });
    return {chapters_.begin(), limit};
}

size_t Player::next_chapter_index(std::span<const media::Chapter> chapters) const {
    const double position = keySeek_ ? keySeek_->target :
                            scrubTarget_ ? *scrubTarget_ :
                            activeSeek_ ? *activeSeek_ : playback_.engine->GetCurrentTime();
    const auto next = std::upper_bound(chapters.begin(), chapters.end(), position * 1000 + 0.5,
        [](double cursor, const media::Chapter& chapter) { return cursor < static_cast<double>(chapter.startMs); });
    return static_cast<size_t>(next - chapters.begin());
}

size_t Player::previous_chapter_index(std::span<const media::Chapter> chapters, size_t next) const {
    if (next < 2) return chapters.size();
    const auto first = std::lower_bound(chapters.begin(), chapters.begin() + next, chapters[next - 1].startMs,
        [](const media::Chapter& chapter, long long start) { return chapter.startMs < start; });
    return first == chapters.begin() ? chapters.size() : static_cast<size_t>(first - chapters.begin() - 1);
}

std::wstring chapter_label(const media::Chapter& chapter, size_t index) {
    wchar_t time[24]{};
    ui::format_media_time(time, static_cast<double>(chapter.startMs) / 1000);
    const auto name = chapter.title.empty() ? L"챕터 " + std::to_wstring(index + 1) : chapter.title;
    return std::wstring(time) + L" · " + name;
}

void Player::update_chapter_marks() {
    std::vector<ui::MediaToolbar::ChapterMark> marks;
    const auto chapters = available_chapters();
    marks.reserve(chapters.size());
    for (size_t index = 0; index < chapters.size(); ++index) {
        const auto& chapter = chapters[index];
        const auto seconds = static_cast<double>(chapter.startMs) / 1000;
        const auto step = static_cast<int>(std::lround(seconds * seekSteps / duration_));
        marks.push_back({step, chapterBase + static_cast<UINT>(index), chapter_label(chapter, index)});
    }
    bar_.set_chapter_marks(std::move(marks));
}

void Player::append_chapter_menu(HMENU menu) {
    if (!ready_ || startPending_) return;
    const auto chapters = available_chapters();
    if (chapters.empty()) return;
    const HMENU entries = CreatePopupMenu();
    if (!entries) return;
    const auto next = next_chapter_index(chapters);
    AppendMenuW(entries, MF_STRING | (previous_chapter_index(chapters, next) < chapters.size() ? 0 : MF_GRAYED), previousChapter, L"이전 챕터	Page Up");
    AppendMenuW(entries, MF_STRING | (next < chapters.size() ? 0 : MF_GRAYED), nextChapter, L"다음 챕터	Page Down");
    AppendMenuW(entries, MF_SEPARATOR, 0, nullptr);
    if (chapters.size() > 24) {
        AppendMenuW(entries, MF_STRING, chooseChapter, L"전체 챕터 선택…");
    } else {
        for (size_t index = 0; index < chapters.size(); ++index) {
            const auto label = chapter_label(chapters[index], index);
            AppendMenuW(entries, MF_STRING | (index + 1 == next ? MF_CHECKED : 0), chapterBase + index, label.c_str());
        }
    }
    if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(entries), L"챕터")) DestroyMenu(entries);
}

constexpr int chapterList = 501;

struct ChapterDialog {
    ui::DialogAppearance appearance;
    std::span<const media::Chapter> chapters;
    size_t selected;
};

INT_PTR CALLBACK chapter_dialog(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_INITDIALOG) {
        auto& dialog = *reinterpret_cast<ChapterDialog*>(lp);
        SetWindowLongPtrW(window, DWLP_USER, lp);
        dialog.appearance.apply(window, GetDpiForWindow(window));
        (void)ui::style_button(GetDlgItem(window, IDOK), ui::Button::primary);
        (void)ui::style_button(GetDlgItem(window, IDCANCEL), ui::Button::secondary);
        const HWND list = GetDlgItem(window, chapterList);
        (void)ui::style_list(dialog.appearance.core, list);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        RECT bounds{};
        GetClientRect(list, &bounds);
        LVCOLUMNW column{};
        column.mask = LVCF_WIDTH;
        column.cx = std::max(1L, bounds.right - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(window)));
        if (ListView_InsertColumn(list, 0, &column) < 0) {
            EndDialog(window, 0);
            return TRUE;
        }
        try {
            for (size_t index = 0; index < dialog.chapters.size(); ++index) {
                auto label = chapter_label(dialog.chapters[index], index);
                LVITEMW item{};
                item.mask = LVIF_TEXT;
                item.iItem = static_cast<int>(index);
                item.pszText = label.data();
                if (ListView_InsertItem(list, &item) < 0) {
                    EndDialog(window, 0);
                    return TRUE;
                }
            }
        } catch (...) {
            EndDialog(window, 0);
            return TRUE;
        }
        const auto selected = static_cast<int>(dialog.selected);
        ListView_SetItemState(list, selected, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, selected, FALSE);
        SetFocus(list);
        return FALSE;
    }
    const auto dialog = reinterpret_cast<ChapterDialog*>(GetWindowLongPtrW(window, DWLP_USER));
    if (!dialog) return FALSE;
    if (message == WM_DRAWITEM)
        return ui::draw_button(dialog->appearance.core, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    if (message == WM_NOTIFY) {
        const auto& notice = *reinterpret_cast<const NMHDR*>(lp);
        if (notice.idFrom == chapterList && notice.code == NM_DBLCLK) {
            const auto row = reinterpret_cast<const NMITEMACTIVATE*>(lp)->iItem;
            if (row >= 0) EndDialog(window, row + 1);
            return TRUE;
        }
    }
    if (message != WM_COMMAND) return FALSE;
    if (LOWORD(wp) == IDCANCEL) {
        EndDialog(window, 0);
        return TRUE;
    }
    if (LOWORD(wp) == IDOK) {
        const int row = ListView_GetNextItem(GetDlgItem(window, chapterList), -1, LVNI_SELECTED);
        if (row >= 0) EndDialog(window, row + 1);
        return TRUE;
    }
    return FALSE;
}

void Player::show_chapters() {
    if (!can_jump_to_time()) return;
    const auto chapters = available_chapters();
    if (chapters.empty()) return;
    const INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES};
    if (!InitCommonControlsEx(&controls)) return;
    const auto engine = playback_.engine;
    const auto next = next_chapter_index(chapters);
    // A playlist can open the next file while its owner is in the modal loop.
    const std::vector<media::Chapter> snapshot(chapters.begin(), chapters.end());
    ChapterDialog dialog{ui::DialogAppearance(theme_), snapshot, next ? next - 1 : 0};
    const auto row = DialogBoxParamW(instance_, L"MEDIA_CHAPTERS", window_, chapter_dialog,
                                    reinterpret_cast<LPARAM>(&dialog));
    if (row > 0 && static_cast<size_t>(row) <= snapshot.size() && playback_.engine.Get() == engine.Get())
        seek(static_cast<double>(snapshot[static_cast<size_t>(row - 1)].startMs) / 1000);
}

bool Player::chapter_command(UINT command) {
    const bool relative = command == previousChapter || command == nextChapter;
    if (!relative && command < chapterBase) return false;
    if (!ready_ || startPending_ || frameStepPending_) return relative;
    const auto chapters = available_chapters();
    if (chapters.empty()) return relative;
    size_t index{};
    if (relative) {
        const auto next = next_chapter_index(chapters);
        index = command == previousChapter ? previous_chapter_index(chapters, next) : next;
    } else {
        index = command - chapterBase;
    }
    if (index >= chapters.size()) return relative;
    seek(static_cast<double>(chapters[index].startMs) / 1000);
    return true;
}

BookmarkList Player::read_bookmarks() const {
    BookmarkList list;
    if (!ui::read_setting_data(title, bookmarkKey_.c_str(), &list, sizeof(list)) || list.count > maxBookmarks)
        return {};
    const auto end = list.times.begin() + list.count;
    if (!std::is_sorted(list.times.begin(), end) || (list.count && list.times.front() < 0)) return {};
    return list;
}

void Player::load_bookmarks() {
    if (bookmarks_) return;
    if (positionKey_.empty()) positionKey_ = position_key(sourcePath_.c_str());
    if (positionKey_.empty()) return;
    bookmarkKey_ = L"Bookmarks" + positionKey_.substr(std::wstring_view(L"Position").size());
    bookmarks_ = read_bookmarks();
}

void Player::append_bookmark_menu(HMENU menu) {
    if (backgroundTest_ || !can_jump_to_time() || sourcePath_.empty()) return;
    load_bookmarks();
    if (!bookmarks_) return;
    const HMENU entries = CreatePopupMenu();
    if (!entries) return;
    AppendMenuW(entries, MF_STRING | (bookmarks_->count < maxBookmarks ? 0 : MF_GRAYED), addBookmark,
                L"현재 위치 추가\tCtrl+B");
    if (bookmarks_->count) {
        AppendMenuW(entries, MF_SEPARATOR, 0, nullptr);
        const HMENU remove = CreatePopupMenu();
        for (size_t index = 0; index < bookmarks_->count; ++index) {
            const auto milliseconds = bookmarks_->times[index];
            wchar_t time[24]{}, label[32]{};
            ui::format_media_time(time, static_cast<double>(milliseconds) / 1000);
            swprintf_s(label, L"%ls.%03lld", time, milliseconds % 1000);
            AppendMenuW(entries, MF_STRING, bookmarkBase + index, label);
            if (remove) AppendMenuW(remove, MF_STRING, removeBookmarkBase + index, label);
        }
        if (remove && !AppendMenuW(entries, MF_POPUP, reinterpret_cast<UINT_PTR>(remove), L"북마크 제거"))
            DestroyMenu(remove);
    }
    if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(entries), L"장면 북마크")) DestroyMenu(entries);
}

bool Player::bookmark_command(UINT command) {
    const bool add = command == addBookmark;
    const bool remove = command >= removeBookmarkBase && command - removeBookmarkBase < maxBookmarks;
    if (!add && !remove && (command < bookmarkBase || command - bookmarkBase >= maxBookmarks)) return false;
    if (backgroundTest_ || !can_jump_to_time() || sourcePath_.empty()) return true;
    load_bookmarks();
    if (!bookmarks_) return true;

    std::int64_t time{};
    if (add) {
        const double current = playback_.engine->GetCurrentTime();
        if (!std::isfinite(current) || current < 0 || current >= duration_ || current > 999999999) return true;
        time = std::llround(current * 1000);
    } else {
        const auto index = command - (remove ? removeBookmarkBase : bookmarkBase);
        if (index >= bookmarks_->count) return true;
        time = bookmarks_->times[index];
        if (!remove) {
            seek(static_cast<double>(time) / 1000);
            return true;
        }
    }

    const BookmarkLock lock;
    if (!lock) {
        MessageBeep(MB_ICONWARNING);
        return true;
    }
    auto list = read_bookmarks();
    const auto end = list.times.begin() + list.count;
    const auto found = std::lower_bound(list.times.begin(), end, time);
    const bool exists = found != end && *found == time;
    const bool changed = add ? !exists && list.count < maxBookmarks : exists;
    if (changed) {
        if (add) {
            std::move_backward(found, end, end + 1);
            *found = time;
            ++list.count;
        } else {
            std::move(found + 1, end, found);
            list.times[--list.count] = 0;
        }
        if (!ui::write_setting_data(title, bookmarkKey_.c_str(), &list, sizeof(list))) {
            MessageBeep(MB_ICONWARNING);
            return true;
        }
    }
    bookmarks_ = list;
    return true;
}

void Player::step_frame() {
    if (!can_step_frame() || !SetTimer(window_, frameStepTimer, 1500, nullptr)) return;
    frameStepPending_ = playback_.step_frame();
    if (!frameStepPending_) KillTimer(window_, frameStepTimer);
}

void Player::show_playback_statistics() {
    if (statisticsWindow_) {
        SetActiveWindow(statisticsWindow_);
        return;
    }
    if (!playback_.engine) return;
    const HWND dialog = CreateDialogParamW(instance_, MAKEINTRESOURCEW(IDD_PLAYBACK_STATISTICS), window_,
                                           statistics_proc, reinterpret_cast<LPARAM>(this));
    if (!dialog) return;
    RECT owner{}, box{};
    MONITORINFO monitor{sizeof(monitor)};
    if (GetWindowRect(window_, &owner) && GetWindowRect(dialog, &box) &&
        GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &monitor)) {
        const LONG width = box.right - box.left, height = box.bottom - box.top;
        const auto& area = monitor.rcWork;
        const LONG x = std::clamp<LONG>(owner.right - width - ui_.px(16), area.left,
                                       std::max(area.left, area.right - width));
        const LONG y = std::clamp<LONG>(owner.top + ui_.px(50), area.top, std::max(area.top, area.bottom - height));
        SetWindowPos(dialog, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    ShowWindow(dialog, SW_SHOW);
}

bool Player::translate_statistics_dialog(MSG& message) {
    return statisticsWindow_ && GetAncestor(message.hwnd, GA_ROOT) == statisticsWindow_ &&
           IsDialogMessageW(statisticsWindow_, &message);
}

void Player::refresh_playback_statistics(bool toggleMeasurement) {
    const auto& engine = playback_.engine;
    bool canMeasure = false;
    auto text = name_ + L"\r\n\r\n";
    if (!engine) text += L"재생 중인 파일이 없습니다.";
    else if (!ready_ || startPending_) text += L"재생을 준비하고 있습니다.";
    else {
        wchar_t elapsed[24]{}, total[24]{}, rate[24]{};
        const auto seconds = engine->GetCurrentTime();
        ui::format_media_time(elapsed, std::isfinite(seconds) ? seconds : 0);
        ui::format_media_time(total, duration_);
        swprintf_s(rate, L"%g배속", playbackRate_);
        text += std::wstring(L"재생 시각  ") + elapsed + L" / " + total + L"   ·   " + rate +
                L"   ·   볼륨 " + std::to_wstring(volume_.active) + L"%";
        if (!engine->HasAudio()) text += L"\r\n오디오 트랙 없음";
        else if (audioOutput_ && !audioOutput_->name.empty()) text += L"\r\n오디오 장치 설정  " + audioOutput_->name;
        else text += L"\r\n오디오 장치 설정  Windows 기본 장치";
        if (hasVideo_) {
            DWORD width{}, height{};
            if (SUCCEEDED(engine->GetNativeVideoSize(&width, &height)) && width && height)
                text += L"\r\n영상 크기  " + std::to_wstring(width) + L" × " + std::to_wstring(height);
            text += playback_.uses_composition_output() ? L"\r\n영상 출력  DirectComposition" : L"\r\n영상 출력  Windows 창";
            const auto label = [](std::optional<ULONG> count) {
                return count ? std::to_wstring(*count) : std::wstring(L"확인할 수 없음");
            };
            const FrameSample sample{GetTickCount64(),
                playback_.frame_count(MF_MEDIA_ENGINE_STATISTIC_FRAMES_RENDERED),
                playback_.frame_count(MF_MEDIA_ENGINE_STATISTIC_FRAMES_DROPPED)};
            canMeasure = sample.rendered.has_value() || sample.dropped.has_value();
            text += L"\r\n표시된 프레임  " + label(sample.rendered) +
                    L"\r\n누락된 프레임  " + label(sample.dropped) +
                    L"\r\n시작 준비 누락  " + label(prerollDropped_);
            if (toggleMeasurement) {
                if (statisticsMeasurement_ && !statisticsMeasurement_->last) statisticsMeasurement_->last = sample;
                else if (canMeasure) statisticsMeasurement_ = FrameMeasurement{sample, std::nullopt};
            }
            if (statisticsMeasurement_) {
                const auto& measurement = *statisticsMeasurement_;
                const auto& end = measurement.last ? *measurement.last : sample;
                const auto difference = [](std::optional<ULONG> first, std::optional<ULONG> last) -> std::optional<ULONG> {
                    if (!first || !last || *last < *first) return {};
                    return *last - *first;
                };
                wchar_t interval[24]{};
                ui::format_media_time(interval, static_cast<double>(end.time - measurement.first.time) / 1000.0);
                text += std::wstring(L"\r\n\r\n구간 측정 ") + (measurement.last ? L"완료" : L"중") +
                        L"  ·  경과 " + interval +
                        L"\r\n표시 " + label(difference(measurement.first.rendered, end.rendered)) +
                        L"  ·  누락 " + label(difference(measurement.first.dropped, end.dropped));
            }
        } else {
            text += L"\r\n영상 트랙 없음";
        }
    }
    const bool measuring = statisticsMeasurement_ && !statisticsMeasurement_->last;
    const HWND measure = GetDlgItem(statisticsWindow_, IDC_PLAYBACK_STATISTICS_MEASURE);
    const wchar_t* buttonText = measuring ? L"측정 끝내기" : L"구간 측정 시작";
    wchar_t previousButtonText[24]{};
    GetWindowTextW(measure, previousButtonText, ARRAYSIZE(previousButtonText));
    if (std::wstring_view(previousButtonText) != buttonText) SetWindowTextW(measure, buttonText);
    EnableWindow(measure, canMeasure || measuring);
    if (text == statisticsText_) return;
    statisticsText_ = std::move(text);
    SetDlgItemTextW(statisticsWindow_, IDC_PLAYBACK_STATISTICS_TEXT, statisticsText_.c_str());
}

INT_PTR CALLBACK Player::statistics_proc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_INITDIALOG) {
        auto& player = *reinterpret_cast<Player*>(lp);
        SetWindowLongPtrW(window, DWLP_USER, lp);
        player.statisticsWindow_ = window;
        player.statisticsAppearance_.theme = player.theme_;
        player.statisticsAppearance_.apply(window, GetDpiForWindow(window));
        const auto close = GetDlgItem(window, IDCANCEL);
        (void)ui::style_button(close, ui::Button::primary);
        (void)ui::style_button(GetDlgItem(window, IDC_PLAYBACK_STATISTICS_COPY), ui::Button::secondary);
        (void)ui::style_button(GetDlgItem(window, IDC_PLAYBACK_STATISTICS_MEASURE), ui::Button::secondary);
        SendMessageW(window, DM_SETDEFID, IDCANCEL, 0);
        SetFocus(close);
        player.refresh_playback_statistics();
        if (!player.minimized_) SetTimer(window, statisticsRefreshTimer, statisticsRefreshInterval, nullptr);
        return FALSE;
    }
    const auto player = reinterpret_cast<Player*>(GetWindowLongPtrW(window, DWLP_USER));
    if (!player) return FALSE;
    switch (message) {
    case WM_DRAWITEM:
        return ui::draw_button(player->statisticsAppearance_.core, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_PLAYBACK_STATISTICS_MEASURE) {
            player->refresh_playback_statistics(true);
            return TRUE;
        }
        if (LOWORD(wp) == IDC_PLAYBACK_STATISTICS_COPY) {
            if (!ui::copy_text(window, player->statisticsText_)) MessageBeep(MB_ICONWARNING);
            return TRUE;
        }
        if (LOWORD(wp) != IDCANCEL) break;
        [[fallthrough]];
    case WM_CLOSE:
        DestroyWindow(window);
        return TRUE;
    case WM_TIMER:
        if (wp != statisticsRefreshTimer) break;
        if (!player->minimized_ && IsWindowVisible(window)) player->refresh_playback_statistics();
        return TRUE;
    case WM_NCDESTROY:
        KillTimer(window, statisticsRefreshTimer);
        player->statisticsWindow_ = nullptr;
        player->statisticsText_.clear();
        player->statisticsMeasurement_.reset();
        break;
    }
    return FALSE;
}

void Player::append_loop_menu(HMENU menu) {
    const HMENU repeat = CreatePopupMenu();
    if (!repeat) return;
    append_loop_commands(repeat);
    if (!AppendMenuW(menu, MF_POPUP | (ready_ && duration_ > 0 ? 0 : MF_GRAYED),
                     reinterpret_cast<UINT_PTR>(repeat), L"A–B 구간 반복")) DestroyMenu(repeat);
}

void Player::append_loop_commands(HMENU menu) {
    const auto add = [&](UINT command, const wchar_t* text, const wchar_t* key, std::optional<double> position, bool enabled) {
        std::wstring label(text);
        if (position) {
            wchar_t value[24];
            ui::format_media_time(value, *position);
            label += L" (" + std::wstring(value) + L")";
        }
        label += L"\t" + std::wstring(key);
        AppendMenuW(menu, MF_STRING | (enabled ? 0 : MF_GRAYED), command, label.c_str());
    };
    add(markLoopStart, L"시작점 A 지정", L"[", loopStart_, ready_ && duration_ > 0);
    add(markLoopEnd, L"끝점 B 지정", L"]", loopEnd_, loopStart_.has_value());
    add(clearLoop, L"구간 반복 해제", L"\\", std::nullopt, loopStart_.has_value());
}

bool Player::loop_command(UINT command) {
    if (command == clearLoop) {
        reset_loop();
        arm_playlist_prefetch();
        return true;
    }
    if (command != markLoopStart && command != markLoopEnd) return false;
    if (!ready_ || duration_ <= 0 || activeSeek_ || dragSeek_ || scrubTarget_) return true;
    const double position = playback_.engine->GetCurrentTime();
    if (!std::isfinite(position)) return true;
    if (command == markLoopStart) {
        reset_loop();
        cancel_playlist_prefetch();
        loopStart_ = position;
        bar_.set_loop_marks(loopStart_, loopEnd_, duration_);
    } else if (loopStart_ && position > *loopStart_) {
        loopEnd_ = position;
        bar_.set_loop_marks(loopStart_, loopEnd_, duration_);
        seek(*loopStart_);
    }
    return true;
}

void Player::reset_loop() {
    if (loopEnd_) playback_.set_timeline_marker(std::nullopt);
    loopStart_.reset();
    loopEnd_.reset();
    bar_.set_loop_marks({}, {}, duration_);
}

void Player::arm_loop() {
    if (!playing_ || !loopEnd_ || activeSeek_ || scrubTarget_ || keySeek_ || dragSeek_) return;
    if (playback_.engine->GetCurrentTime() >= *loopEnd_) seek(*loopStart_);
    else if (!playback_.set_timeline_marker(loopEnd_)) reset_loop();
}

void Player::restore_volume() {
    if (backgroundTest_) {
        change_volume(1);
        return;
    }
    VolumePreference stored;
    if (!ui::read_setting_data(title, L"Volume", &stored, sizeof(stored)) ||
        stored.active > 100 || stored.lastAudible == 0 || stored.lastAudible > 100 ||
        (stored.active != 0 && stored.active != stored.lastAudible)) return;
    savedVolume_ = stored;
    volume_.lastAudible = stored.lastAudible;
    change_volume(static_cast<int>(stored.active));
}

void Player::save_volume() {
    if (!backgroundTest_ && volume_ != savedVolume_ &&
        ui::write_setting_data(title, L"Volume", &volume_, sizeof(volume_)))
        savedVolume_ = volume_;
}

void Player::change_volume(int percent) {
    percent = std::clamp(percent, 0, 100);
    const auto level = static_cast<DWORD>(percent);
    if (volume_.active == level) return;
    volume_.active = level;
    if (level) volume_.lastAudible = level;
    const auto slider = bar_.controls().volume;
    if (SendMessageW(slider, TBM_GETPOS, 0, 0) != percent)
        SendMessageW(slider, TBM_SETPOS, TRUE, percent);
    bar_.set_volume(percent);
    if (playback_.engine) playback_.engine->SetVolume(level / 100.0);
}

void Player::toggle_mute() {
    change_volume(volume_.active > 0 ? 0 : static_cast<int>(volume_.lastAudible));
}

void Player::toggle_play() {
    videoClickWasPaused_.reset();
    finish_drag_seek();
    const auto& engine = playback_.engine;
    if (!engine || startPending_ || frameStepPending_) return;
    finish_key_seek();
    if (engine->IsEnded()) {
        seek(0);
    } else if (engine->IsPaused()) {
        if (const auto result = engine->Play(); FAILED(result)) fail(result);
    } else {
        engine->Pause();
    }
}

bool Player::always_on_top() const {
    return (GetWindowLongPtrW(window_, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
}

void Player::set_always_on_top(bool enabled) {
    if (SetWindowPos(window_, enabled ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER) && !backgroundTest_)
        ui::write_setting(title, L"AlwaysOnTop", enabled ? 1 : 0);
}

void Player::append_always_on_top_menu(HMENU menu) const {
    AppendMenuW(menu, MF_STRING | (always_on_top() ? MF_CHECKED : MF_UNCHECKED),
                toggleAlwaysOnTop, L"항상 위에 표시");
}

void Player::toggle_fullscreen() {
    videoClickWasPaused_.reset();
    finish_drag_seek();
    if (!fullScreen_) {
        MONITORINFO monitor{sizeof(MONITORINFO), {}, {}, 0};
        if (!GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        GetWindowPlacement(window_, &placement_);
        windowStyle_ = GetWindowLongPtrW(window_, GWL_STYLE);
        fullScreen_ = true;
        SetFocus(window_);
        bar_.show(false);
        SetWindowLongPtrW(window_, GWL_STYLE, windowStyle_ & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW));
        const RECT& rect = monitor.rcMonitor;
        SetWindowPos(window_, always_on_top() ? HWND_TOPMOST : HWND_TOP,
                     rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    } else {
        hide_fullscreen_toolbar();
        fullScreen_ = false;
        SetWindowLongPtrW(window_, GWL_STYLE, windowStyle_);
        SetWindowPlacement(window_, &placement_);
        SetWindowPos(window_, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        bar_.show(true);
    }
    bar_.set_fullscreen(fullScreen_);
    layout();
    set_playing(playing_);
    progress();
}

bool Player::show_fullscreen_toolbar(FullscreenToolbar mode) {
    if (!fullScreen_) return false;
    if (fullscreenToolbar_ == mode) return true;
    const bool wasHidden = fullscreenToolbar_ == FullscreenToolbar::hidden;
    if (wasHidden) {
        RECT area{};
        GetClientRect(window_, &area);
        (void)bar_.layout(area);
        if (!bar_.show_overlay(video_, true)) return false;
    }
    fullscreenToolbar_ = mode;
    if (mode == FullscreenToolbar::pointer) schedule_fullscreen_toolbar_check();
    else {
        KillTimer(window_, fullscreenToolbarTimer);
        fullscreenToolbarCheckPending_ = false;
        fullscreenPointerWindow_ = nullptr;
    }
    if (wasHidden) {
        progress();
        update_progress_timer();
    }
    return true;
}

void Player::focus_fullscreen_toolbar() {
    if (!show_fullscreen_toolbar(FullscreenToolbar::keyboard)) return;
    const auto& controls = bar_.controls();
    const HWND target = GetKeyState(VK_SHIFT) < 0 ? controls.settings : controls.open;
    SendMessageW(window_, WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS), 0);
    SetFocus(target);
}

void Player::hide_fullscreen_toolbar(bool restoreFocus) {
    if (std::exchange(fullscreenToolbar_, FullscreenToolbar::hidden) == FullscreenToolbar::hidden) return;
    KillTimer(window_, fullscreenToolbarTimer);
    fullscreenToolbarCheckPending_ = false;
    fullscreenPointerWindow_ = nullptr;
    const auto focus = GetFocus();
    if (restoreFocus && (bar_.is_button(focus) || focus == bar_.controls().timeline ||
                         focus == bar_.controls().volume)) SetFocus(window_);
    (void)bar_.show_overlay(video_, false);
    update_progress_timer();
}

void Player::schedule_fullscreen_toolbar_check() {
    if (fullscreenToolbar_ == FullscreenToolbar::pointer && !fullscreenToolbarCheckPending_)
        fullscreenToolbarCheckPending_ = SetTimer(window_, fullscreenToolbarTimer, 200, nullptr) != 0;
}

void Player::update_progress_timer() {
    if (playing_ && !minimized_ && (!fullScreen_ || fullscreenToolbar_ != FullscreenToolbar::hidden))
        SetTimer(window_, progressTimer, 200, nullptr);
    else KillTimer(window_, progressTimer);
}

void Player::schedule_preview_warmup() {
    if (!minimized_ && playing_ && !previewWarmRequested_ && previewAllowed_ && playback_.supports_preview())
        SetTimer(window_, previewWarmTimer, 850, nullptr);
}

void Player::set_playing(bool playing) {
    const bool started = !std::exchange(playing_, playing) && playing;
    update_progress_timer();
    if (!playing) set_subtitle_interval(0);
    else if (started) refresh_subtitle();
    bar_.set_playing(playing);
}

void Player::progress() {
    if (minimized_ || (fullScreen_ && fullscreenToolbar_ == FullscreenToolbar::hidden) ||
        !ready_ || !playback_.engine) return;
    const auto slider = SendMessageW(bar_.controls().timeline, TBM_GETPOS, 0, 0);
    const auto target = keySeek_ ? std::optional{keySeek_->target} : scrubTarget_ ? scrubTarget_ : activeSeek_;
    const double position = dragSeek_ ? dragSeek_->target : target ? *target : playback_.engine->GetCurrentTime();
    if (!std::isfinite(position)) return;
    if (!dragSeek_ && duration_ > 0) {
        const auto step = static_cast<int>(std::clamp(position / duration_, 0.0, 1.0) * seekSteps);
        if (step != slider) SendMessageW(bar_.controls().timeline, TBM_SETPOS, TRUE, step);
    }
    bar_.set_times(position, duration_);
}

bool Player::can_jump_to_time() const {
    return ready_ && !startPending_ && !frameStepPending_ && duration_ > 0 && playback_.engine;
}

void Player::jump_to_time() {
    if (!can_jump_to_time()) return;
    finish_key_seek();
    const auto engine = playback_.engine;
    const HWND clock = bar_.controls().time;
    const bool restoreClockFocus = GetFocus() == clock;
    const auto toolbarMode = fullscreenToolbar_;
    if (const auto target = media::choose_seek_time(window_, instance_, theme_, engine->GetCurrentTime(), duration_);
        target && playback_.engine.Get() == engine.Get()) seek(*target);
    if (restoreClockFocus && GetForegroundWindow() == window_ && IsWindowEnabled(clock)) {
        if (fullScreen_ && toolbarMode != FullscreenToolbar::hidden) show_fullscreen_toolbar(toolbarMode);
        if (IsWindowVisible(clock)) SetFocus(clock);
    }
}

void Player::seek(double to, bool approximate, bool continuePreview) {
    if (startPending_ || frameStepPending_ || !ready_ || duration_ <= 0 || !std::isfinite(to)) return;
    if (!approximate && !continuePreview && std::exchange(previewContinuing_, false)) seekPreview_.cancel();
    const bool restoreRate = !approximate && stop_key_seek(true);
    if (scrubTarget_) {
        scrubTarget_.reset();
        KillTimer(window_, scrubTimer);
    }
    const double target = std::clamp(to, 0.0, duration_);
    if (loopEnd_ && (target < *loopStart_ || target >= *loopEnd_)) reset_loop();
    const auto& engine = playback_.engine;
    const bool fromEnd = !approximate && engine->IsEnded() && target < duration_;
    if (fromEnd) engine->Pause();
    if (!approximate && previewVisible_) {
        previewHandoff_.reset();
        if (verifyPreviewHandoff_ && continuePreview)
            previewHandoff_ = PreviewHandoff{playback_.frame_count(MF_MEDIA_ENGINE_STATISTIC_FRAMES_RENDERED), {}, 0};
    }
    const bool wasSeeking = activeSeek_ && engine->IsSeeking();
    if (wasSeeking ? (*activeSeek_ != target || activeSeekApproximate_ != approximate)
                   : std::abs(engine->GetCurrentTime() - target) >= 0.001) {
        if (SUCCEEDED(playback_.seek(target, approximate))) {
            activeSeek_ = target;
            activeSeekApproximate_ = approximate;
            // Reapply the HWND destination while the engine is preparing the new frame.
            if (verifyPreviewHandoff_ && playing_ && hasVideo_ && !approximate && !previewVisible_)
                playback_.resize(renderBounds_, videoAspect_, true);
        } else if (!wasSeeking) activeSeek_.reset();
    } else if (!wasSeeking) {
        activeSeek_.reset();
    }
    if (restoreRate) engine->SetPlaybackRate(playbackRate_);
    if (fromEnd && activeSeek_) {
        fit_video(true);
        if (const auto result = engine->Play(); FAILED(result)) {
            fail(result);
            return;
        }
    }
    if (!approximate && previewVisible_) {
        previewRelease_ = GetTickCount64();
        if (!SetTimer(window_, previewTimer, 16, nullptr)) hide_seek_preview();
    }
    if (!wasSeeking) refresh_subtitle();
    progress();
    if (apply_pending_audio_track()) arm_loop();
}

void Player::seek_relative(double delta, WPARAM key, bool repeated, bool exact) {
    if (!ready_ || startPending_ || frameStepPending_ || dragSeek_ || duration_ <= 0) return;
    const auto pending = scrubTarget_ ? scrubTarget_ : activeSeek_;
    const double position = keySeek_ ? keySeek_->target :
                            pending ? *pending : playback_.engine->GetCurrentTime();
    const double target = std::clamp(position + delta, 0.0, duration_);
    const bool fastTap = !repeated && playing_ && previewWarm_ &&
                         target > 0 && target < duration_ - 0.2;
    if (exact || !hasVideo_ || (!repeated && !fastTap)) {
        seek(target);
        return;
    }
    const auto now = GetTickCount64();
    if (!keySeek_) {
        keySeek_ = KeySeek{};
        keySeek_->preview = previewAllowed_ && playback_.supports_preview();
        keySeek_->frozen = !fastTap && playing_ && SUCCEEDED(playback_.engine->SetPlaybackRate(0));
        if (keySeek_->preview) {
            ++previewGeneration_;
            previewContinuing_ = false;
            KillTimer(window_, previewTimer);
        }
    }
    keySeek_->target = target;
    keySeek_->single = fastTap;
    keySeek_->key = key;
    keySeek_->lastInput = now;
    if (!SetTimer(window_, seekKeyTimer, fastTap ? 120 : seekKeyTimeout, nullptr)) {
        finish_key_seek();
        return;
    }
    // SEEKED can arrive before the video surface is visible. Give each preview time to appear.
    if (keySeek_->preview) {
        const double preview = std::min(keySeek_->target, std::max(0.0, duration_ - 0.050));
        if (preview != keySeek_->submitted) {
            keySeek_->submitted = preview;
            const double rate = playing_ && keySeek_->target > 0 && keySeek_->target < duration_ - 0.2
                ? playbackRate_ : 0.0;
            if (!seekPreview_.request(window_, previewGeneration_, preview, rate)) {
                keySeek_->preview = false;
                seekPreview_.cancel();
                hide_seek_preview();
                seek(keySeek_->target, true);
            }
        }
        progress();
        return;
    }
    if (now - keySeek_->lastPreview >= seekPreviewInterval &&
        (!activeSeek_ || !playback_.engine->IsSeeking())) {
        keySeek_->lastPreview = now;
        seek(keySeek_->target, true);
        return;
    }
    progress();
}

void Player::finish_key_seek(bool resumePreview) {
    if (!keySeek_) return;
    const auto target = keySeek_->target;
    const auto current = resumePreview && playing_ && keySeek_->preview && previewVisible_ && target < duration_ - 0.2
        ? seekPreview_.resume(previewGeneration_, target, verifyPreviewHandoff_) : std::nullopt;
    previewContinuing_ = current && *current >= 0 && *current < duration_ &&
                         (!loopEnd_ || (*current >= *loopStart_ && *current < *loopEnd_));
    seek(previewContinuing_ ? *current : target, false, previewContinuing_);
}

bool Player::stop_key_seek(bool keepPreview) {
    if (!keepPreview) hide_seek_preview();
    if (!keySeek_) return false;
    if (keySeek_->preview && !previewContinuing_) seekPreview_.cancel();
    const bool frozen = keySeek_->frozen;
    keySeek_.reset();
    KillTimer(window_, seekKeyTimer);
    return frozen;
}

void Player::update_seek_preview(WPARAM generation) {
    if (generation != previewGeneration_) return;
    auto result = seekPreview_.take(generation);
    if (!result) return;
    if (dragSeek_ && dragSeek_->gpu) {
        if (result->output && (previewVisible_ || playback_.show_preview(result->output.Get()))) {
            dragSeek_->shown = result->requested;
            previewWarm_ = true;
            if (!std::exchange(previewVisible_, true)) refresh_subtitle(true);
            if (backgroundTest_) ++qaPreviews_;
        } else {
            dragSeek_->gpu = false;
            seekPreview_.cancel();
            hide_seek_preview();
            queue_scrub(dragSeek_->target);
        }
        return;
    }
    if (result->warmup) {
        previewWarm_ = !keySeek_ && result->output && playback_.prepare_preview(result->output.Get());
        if (!result->output) previewAllowed_ = false;
        return;
    }
    if (!keySeek_ || !keySeek_->preview || (keySeek_->single && keySeek_->target != result->requested)) return;
    if (result->output && (previewVisible_ || playback_.show_preview(result->output.Get()))) {
        if (backgroundTest_) {
            ++qaPreviews_;
            qaPreviewSubmittedAt_ = result->submittedAt;
        }
        previewWarm_ |= playback_.supports_preview();
        const bool first = !std::exchange(previewVisible_, true);
        if (keySeek_->single) finish_key_seek();
        else if (first) refresh_subtitle(true);
    } else {
        if (keySeek_->single) {
            previewWarm_ = false;
            seek(keySeek_->target);
            return;
        }
        seekPreview_.cancel();
        keySeek_->preview = false;
        hide_seek_preview();
        seek(keySeek_->target, true);
    }
}

void Player::hide_seek_preview() {
    KillTimer(window_, previewTimer);
    previewContinuing_ = false;
    previewHandoff_.reset();
    if (std::exchange(previewVisible_, false)) {
        if (!keySeek_) seekPreview_.cancel();
        playback_.hide_preview();
        if (backgroundTest_) QueryPerformanceCounter(&qaPreviewHiddenAt_);
    }
}

bool Player::seek_preview_can_handoff() {
    if (!playback_.engine || playback_.engine->IsSeeking()) return false;
    const auto count = playback_.frame_count(MF_MEDIA_ENGINE_STATISTIC_FRAMES_RENDERED);
    if (!count || !*count) return false;
    if (!previewHandoff_) return !previewContinuing_;
    auto& handoff = *previewHandoff_;
    if (!handoff.firstAfterSeek) {
        if (count == handoff.before) return false;
        handoff.firstAfterSeek = count;
        return false;
    }
    if (*count < *handoff.firstAfterSeek) {
        handoff.firstAfterSeek = count;
        handoff.frameSequenceReadyAt = 0;
        return false;
    }
    if (*count - *handoff.firstAfterSeek < 3) return false;
    const auto now = GetTickCount64();
    if (!handoff.frameSequenceReadyAt) handoff.frameSequenceReadyAt = now;
    // Leave the preview moving while the compositor publishes the new frame sequence.
    return now - handoff.frameSequenceReadyAt >= 32 && now - previewRelease_ >= 160;
}

void Player::seek_completed() {
    if (playback_.engine->IsSeeking()) return;
    if (std::exchange(qaSeekPending_, false)) QueryPerformanceCounter(&qaSeekedAt_);
    activeSeek_.reset();
    if (dragResumePending_) {
        resume_drag_playback();
        if (!playback_.engine) return;
    }
    if (previewVisible_ && !keySeek_ && !dragSeek_ && playing_ && seek_preview_can_handoff()) hide_seek_preview();
    apply_pending_audio_track();
    progress();
    refresh_subtitle();
    arm_loop();
    arm_playlist_prefetch();
}

void Player::scrub(unsigned action) {
    if (!can_jump_to_time()) return;
    if (action == TB_ENDTRACK && !dragSeek_) return;
    const auto step = static_cast<double>(SendMessageW(bar_.controls().timeline, TBM_GETPOS, 0, 0));
    const auto target = duration_ * step / seekSteps;
    if (action == TB_THUMBTRACK) {
        if (!dragSeek_) {
            const bool keyFrozen = stop_key_seek();
            scrubTarget_.reset();
            KillTimer(window_, scrubTimer);
            KillTimer(window_, previewWarmTimer);
            ++previewGeneration_;
            dragSeek_.emplace();
            dragSeek_->gpu = hasVideo_ && previewAllowed_ && playback_.supports_preview();
            const bool alreadyFrozen = std::exchange(dragResumePending_, false);
            // Some video-only streams do not restart their clock after a zero-rate seek.
            dragSeek_->frozen = hasVideo_ && (keyFrozen || alreadyFrozen || playing_) &&
                SUCCEEDED(playback_.engine->Pause());
            if (keyFrozen && !dragSeek_->frozen) playback_.engine->SetPlaybackRate(playbackRate_);
        }
        auto& drag = *dragSeek_;
        drag.target = target;
        if (drag.gpu) {
            const auto preview = std::min(target, std::max(0.0, duration_ - 0.050));
            if (drag.submitted != preview) {
                drag.submitted = preview;
                drag.gpu = seekPreview_.request(window_, previewGeneration_, preview, 0);
                if (!drag.gpu) {
                    seekPreview_.cancel();
                    hide_seek_preview();
                }
            }
        }
        if (!drag.gpu && hasVideo_) queue_scrub(target);
        progress();
    } else if (dragSeek_) {
        dragSeek_->target = target;
        finish_drag_seek();
    } else queue_scrub(target);
}

void Player::queue_scrub(double target) {
    // Retain only the latest position while the native decoder is seeking.
    const bool pending = scrubTarget_.has_value();
    scrubTarget_ = target;
    if (pending || SetTimer(window_, scrubTimer, dragSeek_ ? 32 : USER_TIMER_MINIMUM, nullptr)) {
        progress();
    } else seek(target);
}

void Player::finish_drag_seek() {
    const auto drag = std::exchange(dragSeek_, std::nullopt);
    if (!drag || !playback_.engine) return;
    KillTimer(window_, scrubTimer);
    scrubTarget_.reset();
    seekPreview_.cancel();
    const bool keepPreview = previewVisible_ && drag->shown == drag->target;
    if (!keepPreview) hide_seek_preview();
    const auto engine = playback_.engine;
    seek(drag->target, false, keepPreview);
    if (drag->frozen && playback_.engine.Get() == engine.Get()) {
        dragResumePending_ = activeSeek_.has_value();
        if (!dragResumePending_) resume_drag_playback();
    }
    arm_loop();
    arm_playlist_prefetch();
}

void Player::resume_drag_playback() {
    dragResumePending_ = false;
    const auto& engine = playback_.engine;
    engine->SetPlaybackRate(playbackRate_);
    if (!engine->IsEnded()) {
        if (const auto result = engine->Play(); FAILED(result)) fail(result);
    }
}

void Player::record_open_stage(OpenStage stage) noexcept {
    if (!backgroundTest_ || !qaOpenStarted_.QuadPart) return;
    auto& time = qaOpenStages_[static_cast<size_t>(stage)];
    if (!time.QuadPart) QueryPerformanceCounter(&time);
}

void Player::on_media(DWORD event) {
    const auto& engine = playback_.engine;
    switch (event) {
    case MF_MEDIA_ENGINE_EVENT_ERROR:
        if (!retry_preview_device_open()) fail();
        break;
    case MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA:
        record_open_stage(OpenStage::metadata);
        duration_ = engine->GetDuration();
        if (!std::isfinite(duration_) || duration_ < 0) duration_ = 0;
        ready_ = true;
        bar_.set_seek_enabled(duration_ > 0);
        update_chapter_marks();
        progress();
        update_video_format();
        break;
    case MF_MEDIA_ENGINE_EVENT_FORMATCHANGE:
        record_open_stage(OpenStage::format);
        update_video_format(true);
        break;
    case MF_MEDIA_ENGINE_EVENT_CANPLAYTHROUGH:
        record_open_stage(OpenStage::canPlay);
        if (!startPending_ || stepping_) break;
        if (!engine->HasVideo() || firstFrameReady_) {
            start_clock();
            break;
        }
        stepping_ = SetTimer(window_, startTimer, 350, nullptr) &&
            playback_.prime_video(video_container(sourcePath_.c_str()) == VideoContainer::mp4);
        if (!stepping_) start_clock();
        break;
    case MF_MEDIA_ENGINE_EVENT_FIRSTFRAMEREADY:
        record_open_stage(OpenStage::firstFrame);
        firstFrameReady_ = true;
        if (!hasVideo_) update_video_format();
        break;
    case MF_MEDIA_ENGINE_EVENT_FRAMESTEPCOMPLETED:
        if (stepping_) {
            record_open_stage(OpenStage::frameStep);
            start_clock();
        } else if (std::exchange(frameStepPending_, false)) {
            KillTimer(window_, frameStepTimer);
            apply_pending_audio_track();
            progress();
            refresh_subtitle();
        }
        break;
    case MF_MEDIA_ENGINE_EVENT_PLAYING:
        if (startPending_) break;
        record_open_stage(OpenStage::playing);
        if (hasVideo_ && (!videoAspect_.cx || !videoAspect_.cy)) update_video_format();
        caption(nullptr);
        set_playing(true);
        arm_playlist_prefetch();
        schedule_preview_warmup();
        arm_loop();
        if (!pendingMetadataPath_.empty() || !pendingSidecar_.empty())
            SetTimer(window_, sidecarTimer, 20, nullptr);
        break;
    case MF_MEDIA_ENGINE_EVENT_ENDED:
        if (!loopEnd_ && (move_playlist(1) || (playlistRepeat_.value_or(false) && open_playlist_item(0)))) break;
        save_position();
        [[fallthrough]];
    case MF_MEDIA_ENGINE_EVENT_PAUSE:
        if (previewContinuing_) hide_seek_preview();
        set_playing(false);
        arm_playlist_prefetch();
        progress();
        refresh_subtitle();
        break;
    case MF_MEDIA_ENGINE_EVENT_SEEKED:
        seek_completed();
        break;
    case MF_MEDIA_ENGINE_EVENT_TIMELINE_MARKER:
        arm_loop();
        break;
    }
}

void Player::start_clock() {
    record_open_stage(OpenStage::clockRequest);
    KillTimer(window_, startTimer);
    startPending_ = stepping_ = false;
    const auto& engine = playback_.engine;
    if (engine->HasVideo()) prerollDropped_ = playback_.frame_count(MF_MEDIA_ENGINE_STATISTIC_FRAMES_DROPPED);
    engine->SetDefaultPlaybackRate(1.0);
    engine->SetPlaybackRate(1.0);
    if (const auto result = engine->Play(); FAILED(result) && !retry_preview_device_open()) fail(result);
}

void Player::set_video_message(const wchar_t* message) {
    if (videoMessage_ == message) return;
    videoMessage_ = message;
    SetWindowTextW(video_, message ? message : L"영상");
    update_open_prompt();
    InvalidateRect(video_, nullptr, FALSE);
}

void Player::fail(HRESULT detail) {
    cancel_playlist_prefetch();
    frameCapture_.cancel();
    KillTimer(window_, frameCaptureTimer);
    USHORT category = MF_MEDIA_ENGINE_ERR_NOERROR;
    if (playback_.engine) {
        media::ComPtr<IMFMediaError> error;
        if (SUCCEEDED(playback_.engine->GetError(&error)) && error) {
            category = error->GetErrorCode();
            if (SUCCEEDED(detail)) detail = error->GetExtendedErrorCode();
        }
    }
    const auto message = playback_error_message(detail, category, sourcePath_);
    frameStepPending_ = false;
    KillTimer(window_, frameStepTimer);
    KillTimer(window_, startTimer);
    startPending_ = firstFrameReady_ = stepping_ = false;
    reset_loop();
    stop_key_seek();
    seekPreview_.set_file(nullptr);
    KillTimer(window_, previewWarmTimer);
    previewAllowed_ = false;
    previewWarmRequested_ = previewWarm_ = false;
    playback_.close();
    pendingAudioTrack_.reset();
    sourcePath_.clear();
    sourceSubtitle_.clear();
    ready_ = false;
    dragSeek_.reset();
    dragResumePending_ = false;
    duration_ = 0;
    activeSeek_.reset();
    scrubTarget_.reset();
    KillTimer(window_, scrubTimer);
    bar_.set_seek_enabled(false);
    SendMessageW(bar_.controls().timeline, TBM_SETPOS, TRUE, 0);
    bar_.set_times(0, 0);
    set_playing(false);
    reset_file_metadata();
    caption(L"재생할 수 없음");
    set_video_message(message);
    update_video_format();
}

bool Player::handle_volume_wheel(const MSG& message) {
    const HWND slider = bar_.controls().volume;
    RECT bounds{};
    const POINT pointer{GET_X_LPARAM(message.lParam), GET_Y_LPARAM(message.lParam)};
    if (!IsWindowVisible(slider) || !GetWindowRect(slider, &bounds) || !PtInRect(&bounds, pointer)) {
        volumeWheelRemainder_ = 0;
        return message.hwnd == slider;
    }
    if (GET_KEYSTATE_WPARAM(message.wParam) & MK_CONTROL) {
        volumeWheelRemainder_ = 0;
        return true;
    }
    volumeWheelRemainder_ += GET_WHEEL_DELTA_WPARAM(message.wParam);
    const int steps = volumeWheelRemainder_ / WHEEL_DELTA;
    volumeWheelRemainder_ %= WHEEL_DELTA;
    if (steps) {
        const int increment = GET_KEYSTATE_WPARAM(message.wParam) & MK_SHIFT ? 1 : volumeStep;
        change_volume(static_cast<int>(volume_.active) + steps * increment);
    }
    return true;
}

bool Player::handle_input(const MSG& message) {
    if (message.message == WM_MOUSELEAVE && message.hwnd == fullscreenPointerWindow_) {
        fullscreenPointerWindow_ = nullptr;
        schedule_fullscreen_toolbar_check();
    } else if (message.message == WM_LBUTTONUP && fullscreenToolbar_ == FullscreenToolbar::pointer &&
               GetAncestor(message.hwnd, GA_ROOT) == window_) {
        schedule_fullscreen_toolbar_check();
    }
    if (message.message != WM_KEYDOWN && message.message != WM_KEYUP && message.message != WM_MOUSEWHEEL) return false;
    if (GetAncestor(message.hwnd, GA_ROOT) != window_) return false;
    if (message.message == WM_MOUSEWHEEL) return handle_volume_wheel(message);
    if (message.message == WM_KEYUP) {
        if (!keySeek_ || message.wParam != keySeek_->key) return false;
        if (!keySeek_->single) finish_key_seek();
        return true;
    }
    if (fullScreen_ && message.wParam == VK_TAB && GetKeyState(VK_CONTROL) >= 0) {
        if (fullscreenToolbar_ == FullscreenToolbar::hidden || GetFocus() == window_) {
            focus_fullscreen_toolbar();
            return true;
        }
        show_fullscreen_toolbar(FullscreenToolbar::keyboard);
        return false;
    }
    if (message.wParam == 'S' && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_SHIFT) < 0) {
        if (!(message.lParam & (1L << 30))) save_frame();
    } else if (message.wParam == 'B' && GetKeyState(VK_CONTROL) < 0) {
        if (!(message.lParam & (1L << 30))) bookmark_command(addBookmark);
    } else if ((message.wParam == 'G' && GetKeyState(VK_CONTROL) < 0) ||
               (message.wParam == VK_RETURN && message.hwnd == bar_.controls().time)) {
        if (!(message.lParam & (1L << 30))) jump_to_time();
    } else if (message.wParam == VK_RETURN && message.hwnd == openPrompt_) {
        if (!(message.lParam & (1L << 30))) browse();
    } else if (message.wParam == 'R' && GetKeyState(VK_CONTROL) < 0) {
        if (!(message.lParam & (1L << 30))) resume_position();
    } else if (message.wParam == 'O' && GetKeyState(VK_CONTROL) < 0) {
        if (!(message.lParam & (1L << 30)))
            browse(GetKeyState(VK_SHIFT) < 0 ? FileSelection::enqueue : FileSelection::media);
    } else if (message.wParam == 'L' && GetKeyState(VK_CONTROL) < 0 && playback_.engine) browse(FileSelection::subtitle);
    else if (GetKeyState(VK_CONTROL) < 0 &&
             (message.wParam == VK_LEFT || message.wParam == VK_RIGHT || message.wParam == '0')) {
        subtitle_command(message.wParam == VK_LEFT ? subtitleEarlier : message.wParam == VK_RIGHT ? subtitleLater : subtitleReset);
    }
    else if (message.wParam == VK_F1) {
        if (!(message.lParam & (1L << 30))) show_shortcuts();
    } else if (message.wParam == VK_F4) {
        if (!(message.lParam & (1L << 30))) show_playback_statistics();
    } else if (message.wParam == VK_F6) {
        if (!(message.lParam & (1L << 30))) show_playlist();
    } else if ((message.wParam == VK_PRIOR || message.wParam == VK_NEXT) && GetKeyState(VK_CONTROL) < 0 &&
               !playlist_.empty()) {
        if (!(message.lParam & (1L << 30)) && move_playlist(message.wParam == VK_PRIOR ? -1 : 1))
            playlistLoader_.cancel();
    } else if ((message.wParam == VK_PRIOR || message.wParam == VK_NEXT) && !chapters_.empty()) {
        if (!(message.lParam & (1L << 30)))
            chapter_command(message.wParam == VK_PRIOR ? previousChapter : nextChapter);
    } else if (message.wParam == VK_OEM_PERIOD) {
        step_frame();
    } else if (message.wParam == VK_OEM_4 || message.wParam == VK_OEM_6 || message.wParam == VK_OEM_5) {
        if (!(message.lParam & (1L << 30)))
            loop_command(message.wParam == VK_OEM_4 ? markLoopStart : message.wParam == VK_OEM_6 ? markLoopEnd : clearLoop);
    } else if (message.wParam == VK_F11 || (message.wParam == 'F' && GetKeyState(VK_CONTROL) >= 0) ||
               (message.wParam == VK_ESCAPE && fullScreen_)) {
        if (!(message.lParam & (1L << 30))) toggle_fullscreen();
    } else if (message.wParam == VK_SPACE && message.hwnd != openPrompt_ && !bar_.is_button(message.hwnd)) {
        if (!(message.lParam & (1L << 30))) toggle_play();
    } else if ((message.wParam == VK_UP || message.wParam == VK_DOWN) && GetKeyState(VK_CONTROL) >= 0) {
        const int increment = GetKeyState(VK_SHIFT) < 0 ? 1 : volumeStep;
        const int direction = message.wParam == VK_UP ? 1 : -1;
        change_volume(static_cast<int>(volume_.active) + direction * increment * std::max<WORD>(1, LOWORD(message.lParam)));
    } else if ((message.wParam == VK_LEFT || message.wParam == VK_RIGHT) &&
               message.hwnd != bar_.controls().volume && playback_.engine) {
        const double delta = (message.wParam == VK_LEFT ? -5.0 : 5.0) * std::max<WORD>(1, LOWORD(message.lParam));
        seek_relative(delta, message.wParam, (message.lParam & (1L << 30)) != 0,
                      GetKeyState(VK_SHIFT) < 0);
    } else if (message.wParam == 'V' && GetKeyState(VK_CONTROL) >= 0) {
        if (!(message.lParam & (1L << 30))) subtitle_command(toggleSubtitleVisibility);
    } else if (message.wParam == 'M') {
        if (!(message.lParam & (1L << 30))) toggle_mute();
    } else return false;
    return true;
}

LRESULT Player::dispatch(UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_CREATE: return create_controls() ? 0 : -1;
    case WM_ENDSESSION:
        if (wp) {
            save_volume();
            save_position();
            positionWrites_.flush();
        }
        return 0;
    case WM_CLOSE:
        playlistLoader_.cancel();
        cancel_playlist_prefetch();
        frameCapture_.cancel();
        save_volume();
        save_position();
        stop_key_seek();
        if (!backgroundTest_) ui::save_window_placement(window_, title, fullScreen_ ? &placement_ : nullptr);
        reset_file_metadata();
        playback_.close();
        DestroyWindow(window_);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_SIZE: {
        const bool minimized = wp == SIZE_MINIMIZED;
        const bool changed = std::exchange(minimized_, minimized) != minimized;
        layout();
        if (changed) {
            if (minimized_) {
                frameCapture_.cancel();
                finish_drag_seek();
                if (previewVisible_) hide_seek_preview();
                finish_key_seek(false);
            }
            update_progress_timer();
            refresh_subtitle(true);
            if (minimized_) {
                KillTimer(window_, previewWarmTimer);
                if (statisticsWindow_) KillTimer(statisticsWindow_, statisticsRefreshTimer);
            } else {
                progress();
                schedule_preview_warmup();
                if (statisticsWindow_) {
                    refresh_playback_statistics();
                    SetTimer(statisticsWindow_, statisticsRefreshTimer, statisticsRefreshInterval, nullptr);
                }
            }
            arm_playlist_prefetch();
        }
        return 0;
    }
    case WM_GETMINMAXINFO: {
        const UINT dpi = GetDpiForWindow(window_);
        auto& limits = *reinterpret_cast<MINMAXINFO*>(lp);
        const auto minimum = ui::window_size(window_, dpi, ui::MediaToolbar::minimumWidth, 200);
        limits.ptMinTrackSize = {minimum.cx, minimum.cy};
        return 0;
    }
    case WM_DPICHANGED:
        apply_theme();
        if (!fullScreen_) ui::apply_dpi_rect(window_, *reinterpret_cast<const RECT*>(lp));
        layout();
        return 0;
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
        apply_theme();
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) {
            finish_drag_seek();
            // Key-up may go to the newly active window.
            finish_key_seek(false);
            volumeWheelRemainder_ = 0;
            bar_.clear_hover();
            hide_fullscreen_toolbar(false);
        }
        break;
    case WM_EXITMENULOOP:
        schedule_fullscreen_toolbar_check();
        break;
    case WM_CONTEXTMENU: {
        const HWND control = reinterpret_cast<HWND>(wp);
        const auto& controls = bar_.controls();
        if (control == controls.volume) volume_menu(control);
        else if (control == controls.play && playback_.engine) transport_menu();
        else if (control == controls.playlist) playlist_menu();
        else if ((control == controls.timeline || control == controls.time) && can_jump_to_time())
            timeline_menu(control, lp);
        else video_menu(lp);
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case saveFrame: save_frame(); return 0;
        case openFrameFolder: media::open_frames_folder(window_); return 0;
        case openFile:
        case openFromVideo: browse(); return 0;
        case enqueueFiles: browse(FileSelection::enqueue); return 0;
        case previousFile:
        case nextFile:
            if (move_playlist(LOWORD(wp) == previousFile ? -1 : 1)) playlistLoader_.cancel();
            return 0;
        case choosePlaylistItem: show_playlist(); return 0;
        case savePlaylist: save_playlist(); return 0;
        case togglePlaylistRepeat:
            if (!playlist_.empty()) {
                playlistRepeat_ = !playlistRepeat_.value_or(false);
                cancel_playlist_prefetch();
                arm_playlist_prefetch();
                ui::write_setting(title, L"PlaylistRepeat", *playlistRepeat_ ? 1 : 0);
            }
            return 0;
        case revealMediaFile: reveal_media_file(); return 0;
        case playPause: toggle_play(); return 0;
        case seekForward: seek_relative(5.0, VK_RIGHT, false, true); return 0;
        case seekBack: seek_relative(-5.0, VK_LEFT, false, true); return 0;
        case fullscreen: toggle_fullscreen(); return 0;
        case settings: preferences(); return 0;
        case showShortcuts: show_shortcuts(); return 0;
        case subtitleMenu: show_subtitle_menu(); return 0;
        case playbackStatistics: show_playback_statistics(); return 0;
        case chooseChapter: show_chapters(); return 0;
        case nextFrame: step_frame(); return 0;
        case resumePosition: resume_position(); return 0;
        case toggleMute: toggle_mute(); return 0;
        case showFullscreenToolbar: focus_fullscreen_toolbar(); return 0;
        case toggleAlwaysOnTop: set_always_on_top(!always_on_top()); return 0;
        case jumpToTime: jump_to_time(); return 0;
        case audioOutputSettings: choose_audio_output(); return 0;
        case themeLight:
        case themeDark:
            theme_ = LOWORD(wp) == themeDark ? ui::Theme::dark : ui::Theme::light;
            ui::write_setting(title, L"DarkTheme", theme_ == ui::Theme::dark ? 1 : 0);
            apply_theme();
            return 0;
        }
        if (subtitle_command(LOWORD(wp)) || audio_command(LOWORD(wp)) || bookmark_command(LOWORD(wp)) ||
            chapter_command(LOWORD(wp)) ||
            loop_command(LOWORD(wp)) || rate_command(LOWORD(wp))) return 0;
        break;
    case media::subtitles_ready_message:
        update_file_metadata(wp);
        return 0;
    case media::external_subtitle_ready_message:
        apply_external_subtitle(wp);
        return 0;
    case media::seek_preview_ready:
        update_seek_preview(wp);
        return 0;
    case WM_HSCROLL:
        if (reinterpret_cast<HWND>(lp) == bar_.controls().timeline) {
            InvalidateRect(bar_.controls().timeline, nullptr, FALSE);
            scrub(LOWORD(wp));
        }
        if (reinterpret_cast<HWND>(lp) == bar_.controls().volume) {
            InvalidateRect(bar_.controls().volume, nullptr, FALSE);
            change_volume(static_cast<int>(SendMessageW(bar_.controls().volume, TBM_GETPOS, 0, 0)));
        }
        return 0;
    case WM_DROPFILES:
        open_drop(reinterpret_cast<HDROP>(wp));
        return 0;
    case WM_COPYDATA:
        if (backgroundTest_ && lp) {
            const auto& data = *reinterpret_cast<const COPYDATASTRUCT*>(lp);
            if (data.dwData != qa_open_file || !data.lpData || data.cbData < 2 * sizeof(wchar_t) ||
                data.cbData % sizeof(wchar_t) || data.cbData > 32768 * sizeof(wchar_t)) return 0;
            const auto path = static_cast<const wchar_t*>(data.lpData);
            const auto length = data.cbData / sizeof(wchar_t) - 1;
            if (std::wmemchr(path, L'\0', length + 1) != path + length) return 0;
            open(path);
            return 1;
        }
        break;
    case media::playlist_loaded:
        if (auto loaded = playlistLoader_.take(wp)) {
            if (loaded->entries) {
                const bool append = loaded->append && (!sourcePath_.empty() || !playlist_.empty());
                set_playlist(std::move(*loaded->entries), append,
                             loaded->endpoint.empty() ? nullptr : loaded->endpoint.c_str());
            } else {
                MessageBoxW(window_, L"로컬 재생 목록을 읽을 수 없습니다.", title, MB_OK | MB_ICONWARNING);
            }
        }
        return 0;
    case playlist_saved:
        playlistSaving_ = false;
        if (!wp) MessageBoxW(window_, L"재생 목록을 저장할 수 없습니다.", title, MB_OK | MB_ICONWARNING);
        return 0;
    case media::frame_capture_ready:
        if (!ready_ || !hasVideo_ || minimized_) return 0;
        if (!wp) MessageBoxW(window_, L"현재 화면을 저장할 수 없습니다.", title, MB_OK | MB_ICONWARNING);
        else if (SetTimer(window_, frameCaptureTimer, 1600, nullptr)) caption(L"화면 저장됨");
        return 0;
    case media::seek_preview_finished:
        if (wp == previewGeneration_ && previewContinuing_) {
            previewContinuing_ = false;
            if (playing_ && seek_preview_can_handoff()) {
                hide_seek_preview();
                refresh_subtitle(true);
            }
        }
        return 0;
    case media::media_event:
        if (playback_.matches(wp)) on_media(static_cast<DWORD>(lp));
        else if (prefetchState_ != PrefetchState::retiring && prefetchedPlayback_.matches(wp)) {
            if (lp == MF_MEDIA_ENGINE_EVENT_CANPLAYTHROUGH && prefetchState_ == PrefetchState::opening) {
                if (!prefetchedPlayback_.engine->HasVideo()) {
                    prefetchState_ = PrefetchState::ready;
                } else {
                    if (prefetchedPlayback_.uses_composition_output()) {
                        DWORD width{}, height{};
                        SIZE aspect{};
                        if (SUCCEEDED(prefetchedPlayback_.engine->GetVideoAspectRatio(&width, &height)) &&
                            width <= LONG_MAX && height <= LONG_MAX)
                            aspect = {static_cast<LONG>(width), static_cast<LONG>(height)};
                        RECT bounds{};
                        GetClientRect(prefetchedRender_, &bounds);
                        prefetchedPlayback_.resize(bounds, aspect, false);
                    }
                    if (prefetchedPlayback_.prime_video(video_container(prefetchedPath_.c_str()) == VideoContainer::mp4))
                        prefetchState_ = PrefetchState::stepping;
                }
            } else if (lp == MF_MEDIA_ENGINE_EVENT_FRAMESTEPCOMPLETED && prefetchState_ == PrefetchState::stepping) {
                prefetchState_ = PrefetchState::ready;
            } else if (lp == MF_MEDIA_ENGINE_EVENT_ERROR) cancel_playlist_prefetch();
        }
        return 0;
    case qa_statistic:
        if (backgroundTest_) {
            if (wp >= qa_open_stage_base && wp - qa_open_stage_base < qaOpenStages_.size()) {
                const auto ticks = qaOpenStages_[wp - qa_open_stage_base].QuadPart;
                if (!ticks) return -1;
                LARGE_INTEGER frequency{};
                QueryPerformanceFrequency(&frequency);
                return static_cast<LRESULT>((ticks - qaOpenStarted_.QuadPart) * 1000000 / frequency.QuadPart);
            }
            if (wp == 4) return static_cast<LRESULT>(qaSeekedAt_.QuadPart);
            if (wp == 6) return static_cast<LRESULT>(qaOpenTiming_.shutdownUs);
            if (wp == 7) return qaOpenTiming_.agile;
            if (wp == 44) return playback_.reused_preview_device() ? S_OK : S_FALSE;
            if (wp == 14) return static_cast<LRESULT>(qaPreviewSubmittedAt_);
            if (wp == 13) return previewWarm_;
            if (wp == 33) return pendingAudioTrack_.has_value();
            if (wp == 34) return qaPrefetchedOpen_;
            if (wp == 35) return prefetchState_ == PrefetchState::ready;
            if (wp == 12) return static_cast<LRESULT>(qaPreviewHiddenAt_.QuadPart);
            if (wp == 11) return static_cast<LRESULT>(seekPreview_.resume_present_time());
            if (wp == 5 && playback_.engine) {
                const double seconds = playback_.engine->GetCurrentTime();
                return std::isfinite(seconds) && seconds >= 0 && seconds <= 999999999
                    ? static_cast<LRESULT>(std::llround(seconds * 1000000)) : -1;
            }
            std::optional<ULONG> count;
            switch (wp) {
            case 0: count = playback_.frame_count(MF_MEDIA_ENGINE_STATISTIC_FRAMES_RENDERED); break;
            case 1: count = playback_.frame_count(MF_MEDIA_ENGINE_STATISTIC_FRAMES_DROPPED); break;
            case 2: count = prerollDropped_; break;
            case 3: count = subtitleInterval_; break;
            case 8: count = qaAspectReads_; break;
            case 9: count = static_cast<ULONG>(chapters_.size()); break;
            case 10: count = qaPreviews_; break;
            case 31: count = qaFullscreenToolbarChecks_; break;
            case 32: count = qaDeferredAudioTracks_; break;
            }
            return count ? static_cast<LRESULT>(*count) : -1;
        }
        break;
    case qa_seek:
        if (backgroundTest_ && ready_ && !startPending_ && duration_ > 0) {
            qaSeekedAt_ = {};
            seek(static_cast<double>(wp) / 1000);
            qaSeekPending_ = activeSeek_.has_value();
            return 1;
        }
        return 0;
    case WM_TIMER:
        if (wp == playlistPrefetchTimer) {
            KillTimer(window_, playlistPrefetchTimer);
            update_playlist_prefetch();
            return 0;
        }
        if (wp == frameCaptureTimer) {
            KillTimer(window_, frameCaptureTimer);
            if (ready_) caption(nullptr);
            return 0;
        }
        if (wp == previewWarmTimer) {
            KillTimer(window_, previewWarmTimer);
            if (!minimized_ && !previewWarmRequested_ && playing_ && !keySeek_ && !dragSeek_ && !previewVisible_ &&
                previewAllowed_ && playback_.supports_preview()) {
                previewWarmRequested_ = seekPreview_.request(window_, ++previewGeneration_, 0, 0, true);
            }
            return 0;
        }
        if (wp == previewTimer) {
            const auto elapsed = GetTickCount64() - previewRelease_;
            const auto& engine = playback_.engine;
            const bool ready = playing_ ? seek_preview_can_handoff() :
                               elapsed >= 65 && engine && !engine->IsSeeking();
            if (ready || elapsed >= (previewHandoff_ ? media::seek_preview_handoff_ms : 220)) {
                hide_seek_preview();
                refresh_subtitle(true);
            }
            return 0;
        }
        if (wp == seekKeyTimer) {
            if (keySeek_ && (keySeek_->single ||
                (GetTickCount64() - keySeek_->lastInput >= seekKeyTimeout &&
                 GetAsyncKeyState(static_cast<int>(keySeek_->key)) >= 0))) finish_key_seek();
            return 0;
        }
        if (wp == frameStepTimer) {
            KillTimer(window_, frameStepTimer);
            frameStepPending_ = false;
            if (apply_pending_audio_track()) {
                progress();
                refresh_subtitle();
            }
            return 0;
        }
        if (wp == startTimer) {
            if (startPending_) start_clock();
            return 0;
        }
        if (wp == scrubTimer) {
            if (dragSeek_ && activeSeek_ && playback_.engine->IsSeeking()) return 0;
            KillTimer(window_, scrubTimer);
            if (const auto target = std::exchange(scrubTarget_, std::nullopt)) seek(*target);
            return 0;
        }
        if (wp == fullscreenToolbarTimer) {
            KillTimer(window_, fullscreenToolbarTimer);
            fullscreenToolbarCheckPending_ = false;
            if (fullscreenToolbar_ != FullscreenToolbar::pointer) return 0;
            if (backgroundTest_) ++qaFullscreenToolbarChecks_;
            GUITHREADINFO info{sizeof(info)};
            if (GetGUIThreadInfo(GetCurrentThreadId(), &info) &&
                (info.hwndCapture || (info.flags & GUI_INMENUMODE))) {
                schedule_fullscreen_toolbar_check();
                return 0;
            }
            POINT cursor{};
            if (GetForegroundWindow() != window_ || !GetCursorPos(&cursor)) {
                hide_fullscreen_toolbar();
                return 0;
            }
            POINT client = cursor;
            if (!ScreenToClient(window_, &client) || !bar_.contains(client)) {
                hide_fullscreen_toolbar();
                return 0;
            }
            const HWND hovered = WindowFromPoint(cursor);
            // Track the child under the pointer across toolbar controls without a recurring timer.
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, hovered, 0};
            if (hovered && GetAncestor(hovered, GA_ROOT) == window_ && TrackMouseEvent(&tracking))
                fullscreenPointerWindow_ = hovered;
            else schedule_fullscreen_toolbar_check();
            return 0;
        }
        if (wp == progressTimer) progress();
        if (wp == subtitleTimer) refresh_subtitle();
        if (wp == sidecarTimer) {
            KillTimer(window_, sidecarTimer);
            auto path = std::exchange(pendingSidecar_, {});
            auto metadataPath = std::exchange(pendingMetadataPath_, {});
            const bool loadSidecar = playback_.engine && !path.empty() && !subtitles_.loaded();
            const bool scanSidecar = loadSidecar && !explicitSidecar_;
            if (scanSidecar || !metadataPath.empty()) {
                using Loader = media::SubtitleLoader;
                const auto metadata = Loader::metadata_for(metadataPath.c_str());
                const auto sidecar = scanSidecar ? Loader::SidecarMode::adjacent : Loader::SidecarMode::none;
                embeddedLoading_ = metadata == Loader::Metadata::matroska;
                subtitleLoader_.start(window_, scanSidecar ? std::move(path) : std::move(metadataPath),
                                      metadata, sidecar);
            }
            if (loadSidecar && explicitSidecar_) load_subtitle(path.c_str());
        }
        return 0;
    case WM_DRAWITEM:
        if (const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            item.hwndItem == openPrompt_ ? ui::draw_button(ui_, item) : bar_.draw_button(item)) return TRUE;
        break;
    case WM_NOTIFY:
        return bar_.customize(*reinterpret_cast<const NMHDR*>(lp));
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(window_, &ps);
        paint(dc);
        EndPaint(window_, &ps);
        return 0;
    }
    }
    return DefWindowProcW(window_, message, wp, lp);
}

LRESULT CALLBACK Player::window_proc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCCREATE) {
        auto* self = static_cast<Player*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    const auto self = reinterpret_cast<Player*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->dispatch(message, wp, lp) : DefWindowProcW(window, message, wp, lp);
}

LRESULT CALLBACK Player::video_proc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCCREATE)
        SetWindowLongPtrW(window, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    const auto self = reinterpret_cast<Player*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self) {
        if (message == WM_ERASEBKGND) return 1;
        if (message == WM_MOUSEMOVE && self->fullScreen_) {
            const POINT cursor{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (self->fullscreenToolbar_ == FullscreenToolbar::hidden) {
                RECT area{};
                GetClientRect(window, &area);
                if (cursor.y >= area.bottom - self->ui_.px(12))
                    self->show_fullscreen_toolbar(FullscreenToolbar::pointer);
            } else if (self->fullscreenToolbar_ == FullscreenToolbar::pointer && !self->bar_.contains(cursor)) {
                self->schedule_fullscreen_toolbar_check();
            }
        }
        if (message == WM_LBUTTONDOWN) {
            if (self->fullscreenToolbar_ == FullscreenToolbar::keyboard) self->hide_fullscreen_toolbar();
            SetFocus(self->window_);
            self->videoClickWasPaused_.reset();
            if (self->ready_ && !self->startPending_) {
                self->videoPress_ = POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                SetCapture(window);
            }
            return 0;
        }
        if (message == WM_LBUTTONUP) {
            const auto start = std::exchange(self->videoPress_, std::nullopt);
            if (GetCapture() == window) ReleaseCapture();
            if (!start) return 0;
            RECT area{};
            GetClientRect(window, &area);
            const POINT end{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            const UINT dpi = self->ui_.dpi();
            if (!PtInRect(&area, end) ||
                std::abs(end.x - start->x) >= GetSystemMetricsForDpi(SM_CXDRAG, dpi) ||
                std::abs(end.y - start->y) >= GetSystemMetricsForDpi(SM_CYDRAG, dpi)) return 0;
            const auto engine = self->playback_.engine;
            std::optional<bool> wasPaused;
            if (engine && !self->startPending_ && !self->frameStepPending_ && !engine->IsEnded())
                wasPaused = engine->IsPaused() != FALSE;
            self->toggle_play();
            if (engine.Get() == self->playback_.engine.Get())
                self->videoClickWasPaused_ = wasPaused;
            return 0;
        }
        if (message == WM_LBUTTONDBLCLK) {
            // The first click already took effect. Restore playback for fullscreen.
            const auto wasPaused = std::exchange(self->videoClickWasPaused_, std::nullopt);
            const auto engine = self->playback_.engine;
            if (wasPaused && engine) {
                if (*wasPaused) engine->Pause();
                else if (const auto result = engine->Play(); FAILED(result)) self->fail(result);
            }
            SendMessageW(self->window_, WM_COMMAND, fullscreen, 0);
            return 0;
        }
        if (message == WM_CAPTURECHANGED || message == WM_CANCELMODE) {
            self->videoPress_.reset();
            if (message == WM_CANCELMODE && GetCapture() == window) ReleaseCapture();
        }
        if (message == WM_PAINT) {
            PAINTSTRUCT ps{};
            const HDC dc = BeginPaint(window, &ps);
            RECT area{};
            GetClientRect(window, &area);
            self->paint_video(dc, area);
            EndPaint(window, &ps);
            return 0;
        }
    }
    return DefWindowProcW(window, message, wp, lp);
}

LRESULT CALLBACK Player::render_proc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(window, message, wp, lp);
}

}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
    int result = 1;
    {
        (void)ui::enable_per_monitor_dpi();
        const INITCOMMONCONTROLSEX common{sizeof(common), ICC_BAR_CLASSES | ICC_WIN95_CLASSES};
        InitCommonControlsEx(&common);
        wchar_t qaMode[2]{};
        const bool validMode = GetEnvironmentVariableW(L"FW3_MEDIA_QA_BACKGROUND", qaMode, 2) == 1;
        const bool visibleTest = validMode && qaMode[0] == L'2';
        const bool backgroundTest = visibleTest || (validMode && qaMode[0] == L'1');
        const bool saveResumePosition = !backgroundTest ||
            (visibleTest && GetEnvironmentVariableW(L"FW3_MEDIA_QA_SAVE_POSITION", nullptr, 0));
        Player player(instance, backgroundTest, visibleTest, saveResumePosition);
        if (player.create(show)) {
            int argc{};
            PWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
            if (argv && argc > 1) {
                if (std::wstring_view(argv[1]) == L"--play-list") {
                    player.open_selection(std::vector<std::wstring>(argv + 2, argv + argc));
                } else {
                    const auto options = media::parse_play_options(argc - 2, argv + 2).value_or(media::PlayOptions{});
                    player.open(argv[1], options.subtitle, options.audioOutput);
                }
            }
            LocalFree(argv);
            player.update_open_prompt();
            MSG message{};
            BOOL status;
            while ((status = GetMessageW(&message, nullptr, 0, 0)) > 0) {
                if (player.translate_statistics_dialog(message)) continue;
                if (player.handle_input(message)) continue;
                if (message.message == WM_KEYDOWN && message.wParam == VK_TAB &&
                    IsDialogMessageW(GetAncestor(message.hwnd, GA_ROOT), &message)) continue;
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if (status == 0) result = static_cast<int>(message.wParam);
        }
    }
    CoUninitialize();
    return result;
}

