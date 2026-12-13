#include "Fw3MediaInfo.hpp"
#include "Fw3AudioPane.hpp"
#include "audio_tools.hpp"
#include "composition.hpp"
#include <random>
#include "Fw3MediaToolbar.hpp"
#include "audio_output.hpp"
#include "mpv_engine.hpp"
#include "motion.hpp"
#include "video_quality.hpp"
#include "Fw3Data.hpp"
#include "play_options.hpp"
#include "playlist_dialog.hpp"
#include "playlist_file.hpp"
#include <thread>

#include "seek_dialog.hpp"

#include "subtitle_text.hpp"

#include <shlobj.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <atomic>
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
constexpr UINT_PTR encodingTimer=84;
constexpr UINT_PTR auditionTimer=71;
constexpr UINT_PTR infoTimer=72;
constexpr UINT_PTR qualityStartTimer = 83;
constexpr UINT_PTR progressTimer = 1;

constexpr UINT_PTR fullscreenToolbarTimer = 10;
constexpr UINT_PTR frameCaptureTimer = 11;

constexpr uint64_t screenshotTag = UINT64_MAX;
constexpr uint64_t subtitleTag = UINT64_MAX - 1;
constexpr UINT refreshTools=WM_APP+82;
constexpr UINT qa_statistic = WM_APP + 3;
constexpr UINT qa_seek = WM_APP + 4;
constexpr UINT playlist_saved = WM_APP + 15;
constexpr ULONG_PTR qa_open_file = 0x465733;
constexpr int seekSteps = 10000;
constexpr int volumeStep = 5;
enum Command { openFile = 100, playPause, fullscreen, settings, seekBar, volumeBar, themeLight, themeDark,
               openSubtitle, subtitleOff, subtitleEarlier = 111, subtitleLater, subtitleReset,
               markLoopStart = 115, markLoopEnd, clearLoop, nextFrame, playbackRateBase,
               resumePosition = 200, toggleMute, previousChapter, nextChapter, showFullscreenToolbar, toggleAlwaysOnTop,
               jumpToTime, toggleSubtitleVisibility, addBookmark, audioOutputSettings, subtitleMenu, revealMediaFile,
               previousFile, nextFile, choosePlaylistItem, enqueueFiles, togglePlaylistRepeat, saveFrame, openFrameFolder,
               savePlaylist, showShortcuts, chooseChapter, openFromVideo, seekForward, seekBack, showInfo, toggleMotion,
               editPrevious,editNext,editSpeed,pointIn,pointOut,clearPoints,equalTracks,
               scaleBase=400, noiseBase=404, toggleBand=408, compareQuality, resetQuality, qualityPopup, scaleFsr, flowBase,
               audioTrackBase = 1000, embeddedTrackBase = 2000,
               chapterBase = 3000, bookmarkBase = 5000, removeBookmarkBase = 6000 };
enum class FullscreenToolbar { hidden, pointer, keyboard };
enum class FileSelection { media, subtitle, enqueue };

struct VolumePreference {
    DWORD active = 100;
    DWORD lastAudible = 100;
    bool operator==(const VolumePreference&) const = default;
};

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
    std::optional<unsigned> launchQuality,launchFlow;
    std::optional<bool> launchInterpolation;
    bool handle_input(const MSG& message);

private:
    static LRESULT CALLBACK window_proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK video_proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK render_proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT dispatch(UINT, WPARAM, LPARAM);
    bool create_controls();
    void apply_theme();
    void layout();

    void paint(HDC dc);
    void paint_video(HDC dc, RECT area);
    void browse(FileSelection selection = FileSelection::media, HWND owner = nullptr);
    void reveal_media_file();
    void load_subtitle(const wchar_t* path);

    void open_drop(HDROP drop);
    void open_item(const wchar_t* path, const wchar_t* subtitle, const wchar_t* requestedEndpoint = nullptr, bool edited = false);
    bool open_playlist_item(size_t index, const wchar_t* requestedEndpoint = nullptr);

    bool move_playlist(int direction);
    void append_playlist_menu(HMENU menu, bool inlineCommands = false) const;
    void playlist_menu();
    void show_playlist();
    void open_playlist_file(const wchar_t* path, bool append, const media::PlayOptions& options = {});
    void set_playlist(std::vector<media::PlaylistEntry> entries, bool append, const wchar_t* requestedEndpoint = nullptr);
    void save_playlist();
    void reset_file_metadata();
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
    ui::MediaInfoOverlay infoOverlay_;
    bool infoEnabled_{};
    void toggle_info();
    void refresh_info(bool measure=false);
    void append_loop_menu(HMENU menu);
    void append_loop_commands(HMENU menu);
    void append_frame_menu(HMENU menu);
    void transport_menu();
    void append_rate_menu(HMENU menu);
    void append_rate_commands(HMENU menu, bool available);
    void append_audio_tracks(HMENU menu);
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
    void toggle_play(bool points=false);
    unsigned previewCycle_{};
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

    void progress();
    void scrub(unsigned action);

    void finish_drag_seek();

    bool can_jump_to_time() const;
    void jump_to_time();
    void seek(double to, bool approximate = false);
    void seek_relative(double delta, bool exact);
    void start_file();
    void process_events();
    void fail(const wchar_t* message);
    void set_video_message(const wchar_t* message);
    void caption(const wchar_t* state);
    void save_frame();

    HINSTANCE instance_;
    const bool backgroundTest_;
    const bool visibleTest_;
    const bool saveResumePosition_;

    std::wstring name_;
    std::vector<media::PlaylistEntry> playlist_;
    size_t playlistIndex_{};
    size_t playlistRevision_{};
    ui::AudioPane pane_;
    media::AudioWorker audioWorker_;
    std::shared_ptr<media::EncodeState> encoding_;
    int lastPercent_=-2;
    using Mix=std::vector<media::Layer>;
    Mix layers_;
    std::filesystem::path projectFile_;
    std::deque<Mix> mixUndo_,mixRedo_;
    bool mixing_{};
    media::LiveMix live_;
    std::optional<media::Layer> clipBoard_;
    Mix monitor_;
    media::ScenePreview scene_;
    media::SceneHit objectDrag_;
    POINT objectStart_{};
    bool object_input(UINT,LPARAM);
    void finish_object(bool);
    HWND sceneWindow_{};
    bool sceneDirty_=true;
    void close_scene(){
        objectDrag_={};
        scene_.stop();
        if(sceneWindow_){DestroyWindow(sceneWindow_);sceneWindow_=nullptr;}
    }
    media::MpvEngine preview_;
    HWND previewWindow_{};
    std::filesystem::path previewFile_;
    size_t previewIndex_=SIZE_MAX;
    double previewSpeed_{},previewOrigin_{};
    bool previewReverse_{},previewPlaying_{},previewLoaded_{};
    bool alignedPreview_{};
    void align_preview(){
        if(!preview_||alignedPreview_==!fullScreen_)return;
        alignedPreview_=!fullScreen_;
        preview_.set("video-align-x","0");
        preview_.set("video-align-y",alignedPreview_?"-1":"0");
    }
    uint64_t previewTag_{},previewAccepted_{},lastCheck_{};
    void sync_picture(bool force=false);
    void picture_events();
    unsigned track_count() const {
        unsigned n=0;
        for (const auto& c:layers_) n=std::max(n,c.track+1);
        return n;
    }
    void leave_mix(bool resumeMotion=true) {
        if (!mixing_) return;
        live_.stop();
        close_scene();
        mixing_=false;
        ShowWindow(render_,SW_SHOWNA);
        if(resumeMotion&&ready_&&wantMotion_)update_motion();
        monitor_.clear();
        if (previewWindow_) {
            preview_.close();
            alignedPreview_=false;
            DestroyWindow(previewWindow_);
            previewWindow_=nullptr;
            previewFile_.clear();
            ShowWindow(render_,SW_SHOWNA);
        }
        set_playing(false);
        progress();
    }
    void append_clip(media::Layer clip,int destination) {
        auto next=layers_;
        if(!media::append_media(next,std::move(clip),destination)){
            pane_.status(L"클립 종류와 빈 트랙을 확인하세요. 영상과 소리를 함께 넣으려면 트랙 두 개가 필요합니다.");
            return;
        }
        if (!layers_.empty()) remember_mix();
        layers_=std::move(next);
        mixing_=true;
        refresh_layers(layers_.size()-1);
    }
    void refresh_layers(size_t selected,std::wstring hint={},bool keepPoints=false);
    void remember_mix();
    void layer_command(UINT id);
    void track_popup(HWND button,bool exporting);
    media::Recorder recorder_;
    bool audioVisible_{},frequency_{},writing_{},gain_{},editOpen_{};
    UINT equalizer_=media::eqFlat;
    size_t writeRevision_{};
    std::vector<media::PlaylistEntry> undo_,redo_;
    std::optional<media::AudioJob> clipboard_;
    std::optional<double> auditionEnd_,clickOrigin_;
    void music_folder(bool previous);
    void scan_music(const std::wstring& path);
    bool editWhenReady_{};
    void graph_menu(bool pointer);
    bool contains_video()const {
        return mixing_?std::any_of(layers_.begin(),layers_.end(),[](const auto& c){return bool(c.picture);}):hasVideo_;
    }
    void apply_sound();
    void analyze(double from=0,double to=0);
    int audio_stream() const;
    void audio_command_menu(UINT id);
    void audio_finished(WPARAM id);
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
    media::MpvEngine mpv_;
    media::Motion motion_;
    media::VideoQuality quality_;
    media::QualityFilter qualityFilter_;
    bool comparing_{},qualityHdr_{},waitingQuality_{};
    void finish_quality_start(bool resume){
        if(!std::exchange(waitingQuality_,false))return;
        KillTimer(window_,qualityStartTimer);
        if(resume&&ready_&&!startPending_&&!mixing_&&!editOpen_&&!dragSeek_)
            mpv_.set("pause","no");
    }
    void apply_quality();
    void quality_menu(HMENU menu) const;
    void quality_command(UINT id,HWND anchor);
    static constexpr const wchar_t* flowNames[]={L"자동 · 1080p 기준",L"50% · 속도",L"75% · 균형",L"100% · 세부 움직임"};
    unsigned flowMode_{};
    bool wantMotion_{},motionError_{};
    HMONITOR motionMonitor_{};
    const wchar_t* motionStatus_=L"원본 출력";
    void update_motion();
    void stop_motion();
    std::atomic<HMODULE> pendingModule_{};
    std::jthread moduleWorker_;
    bool loadingModule_{}, loadAccepted_{};
    std::vector<media::Chapter> chapters_;
    std::wstring externalSubtitle_;
    long long subtitleDelayMs_{};
    ui::MediaHome home_;
    HWND window_{}, video_{}, render_{};
    HWND fullscreenPointerWindow_{};
    bool fullscreenToolbarCheckPending_{};
    ui::Theme theme_ = ui::Theme::dark;
    struct FrameSample {
        ULONGLONG time;
        std::optional<ULONG> rendered, dropped, decoder;
    };
    struct FrameMeasurement {
        FrameSample first;
        std::optional<FrameSample> last;
    };
    std::optional<FrameMeasurement> statisticsMeasurement_;
    WINDOWPLACEMENT placement_{sizeof(WINDOWPLACEMENT)};

    LONG_PTR windowStyle_{};
    double duration_{};
    double playbackRate_ = 1.0;
    struct DragSeek { double target; bool resume; };
    std::optional<DragSeek> dragSeek_;
    std::optional<double> activeSeek_;
    struct ForwardSeek { double from, target; };
    std::optional<ForwardSeek> forwardSeek_;
    LRESULT qaRestartCount_{};
    std::optional<double> loopStart_, loopEnd_;
    VolumePreference volume_;
    VolumePreference savedVolume_;
    int volumeWheelRemainder_{};
    std::optional<media::AudioOutput> audioOutput_;

    FullscreenToolbar fullscreenToolbar_{FullscreenToolbar::hidden};
    bool fullScreen_{}, minimized_{}, playing_{}, ready_{};
    bool hasVideo_{};
    bool startPending_{};
    std::optional<POINT> videoPress_;
    std::optional<bool> videoClickWasPaused_;

    const wchar_t* videoMessage_ = L"동영상이나 음악 파일을 여기에 끌어다 놓으세요.";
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
    gain_ = ui::read_setting(title,L"ReplayGain",0)!=0;
    equalizer_=std::clamp<UINT>(ui::read_setting(title,L"Equalizer",media::eqFlat),media::eqFlat,media::eqTreble);
    if (!ui::read_setting(title, L"DarkTheme", 1))
        theme_ = ui::Theme::light;
    video_ = CreateWindowExW(0, videoClass, videoMessage_, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
        0, 0, 0, 0, window_, nullptr, instance_, this);
    if (!video_) return false;
    render_ = CreateWindowExW(0, renderClass, nullptr, WS_CHILD | WS_CLIPCHILDREN,
        0, 0, 0, 0, video_, nullptr, instance_, nullptr);
    if (!render_ || !bar_.create(window_, instance_, ui_,
        {openFile, playPause, fullscreen, settings, seekBar, volumeBar, subtitleMenu, jumpToTime,
         choosePlaylistItem, seekForward, seekBack, toggleMute, media::audioMenu,editSpeed},
        seekSteps)) return false;
    if (!home_.create(window_, instance_, 122, openFromVideo, choosePlaylistItem, settings)) return false;
    SetWindowPos(video_, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    bar_.show(false);
    DragAcceptFiles(window_, TRUE);
    apply_theme();
    return true;
}

void Player::apply_theme() {
    if (!ui_.update_media_resources(GetDpiForWindow(window_), theme_)) return;
    ui_.apply_window_theme(window_);
    bar_.update_theme();
    if(audioVisible_)layout();
    if (pane_.window) RedrawWindow(pane_.window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    if (videoMessage_) update_open_prompt();
    ui_.release_previous_fonts();
    InvalidateRect(window_, nullptr, FALSE);
    InvalidateRect(video_, nullptr, FALSE);
}

void Player::layout() {
    if (!video_) return;
    RECT area{};
    GetClientRect(window_, &area);
    if (IsIconic(window_) || IsRectEmpty(&area)) return;
    const bool showBar = !audioVisible_ && !videoMessage_ && (!fullScreen_ || fullscreenToolbar_ != FullscreenToolbar::hidden);
    const bool showAudio=audioVisible_ && !fullScreen_ && !videoMessage_;
    const bool film=mixing_&&contains_video();
    const LONG toolbarTop=std::max(0L,showBar?bar_.layout(area):area.bottom);
    const LONG wanted=mixing_ ? std::max<LONG>(toolbarTop*2/3,ui_.px(100+int(track_count())*32)) : toolbarTop/2;
    const LONG defaultPanel = showAudio ? std::min<LONG>(film?toolbarTop/2:toolbarTop,std::clamp<LONG>(wanted,ui_.px(144),ui_.px(mixing_?490:340))) : 0;
    const LONG panelHeight=showAudio?std::min(std::max(0L,toolbarTop-ui_.px(ui::metrics::toolbarRow)),
        mixing_?pane_.panel_height(toolbarTop,defaultPanel,film,area.right):defaultPanel):0;
    const LONG videoBottom=fullScreen_?area.bottom:toolbarTop-panelHeight;
    const bool inspector=film&&showAudio&&area.right>=ui_.px(540)&&videoBottom>=ui_.px(78);
    pane_.place_panel({0,videoBottom,area.right,toolbarTop},showAudio,
        {ready_&&!writing_,mixing_?film:hasVideo_,inspector,!mixUndo_.empty(),!mixRedo_.empty()});
    const auto screen=pane_.preview({0,0,area.right,videoBottom},film,showAudio);
    if(showAudio)bar_.layout_editor(pane_.transport(),playbackRate_,film);
    ui::place(video_,screen);
    const RECT local{0,0,screen.right-screen.left,screen.bottom-screen.top};
    if (videoMessage_) home_.layout(ui_, {0,0,area.right,toolbarTop}, true);
    ui::place(render_,local);
    motion_.resize(local.right,local.bottom);
    if(sceneWindow_&&mixing_){
        ui::place(sceneWindow_,local);
        if(local.right&&local.bottom)sync_picture();
    }
    if (previewWindow_) {ui::place(previewWindow_,local);align_preview();}
    if (infoEnabled_) infoOverlay_.layout();
    InvalidateRect(window_, nullptr, FALSE);
}

void Player::update_open_prompt() {
    RECT area{};
    GetClientRect(window_, &area);
    if (!videoMessage_ && (GetFocus() == home_.open || GetFocus() == home_.playlist || GetFocus() == home_.settings))
        SetFocus(window_);
    home_.layout(ui_, area, videoMessage_ != nullptr);
    bar_.show(!videoMessage_ && !fullScreen_ && !audioVisible_);
}

void Player::paint(HDC dc) {
    if (!fullScreen_ && !videoMessage_) {if(audioVisible_)pane_.paint_preview(dc);else bar_.paint(dc);}
}

void Player::paint_video(HDC dc, RECT area) {
    if (videoMessage_) home_.paint(dc, ui_, area, videoMessage_);
    else FillRect(dc, &area, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
}

void Player::caption(const wchar_t* state) {
    std::wstring caption = name_.empty() ? title : name_ + L" — " + title;
    if (recorder_.active()) caption += L" · ● 녹음 중 · Ctrl+Shift+R로 중지";
    if (state) caption += std::wstring(L" · ") + state;
    SetWindowTextW(window_, caption.c_str());
}

static std::filesystem::path capture_folder() {
    auto path = fw3::data::directory(title);
    if (path.empty()) return {};
    path /= L"Captures";
    std::error_code error;
    std::filesystem::create_directories(path, error);
    return error ? std::filesystem::path{} : path;
}

void Player::save_frame() {
    if (!ready_ || !hasVideo_ || minimized_) return;
    const auto folder = capture_folder();
    const auto file = folder / (std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(GetCurrentProcessId()) + L".png");
    if (folder.empty() || !mpv_.command({"screenshot-to-file", media::utf8(file.wstring()), "subtitles"}, screenshotTag))
        MessageBoxW(window_, L"현재 화면을 저장할 수 없습니다.", title, MB_ICONWARNING);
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

void Player::open_item(const wchar_t* path, const wchar_t* subtitle, const wchar_t* requestedEndpoint, bool edited) {
    if (audioVisible_ && !writing_) audioWorker_.cancel();
    if (!edited) {
        const bool hadMix=mixing_;
        undo_.clear(); redo_.clear();
        leave_mix(false);
        if (hadMix) layout();
    }
    editOpen_=edited;
    auditionEnd_.reset();clickOrigin_.reset();
    KillTimer(window_,auditionTimer);
    if (!path || !*path) return;
    if (requestedEndpoint) {
        if (std::wstring_view(requestedEndpoint) == L"default") audioOutput_.reset();
        else audioOutput_ = media::find_audio_output(requestedEndpoint);
    }
    save_position();
    reset_loop();
    reset_file_metadata();
    sourcePath_ = path;
    sourceSubtitle_ = subtitle ? subtitle : L"";
    name_ = std::filesystem::path(sourcePath_).filename().wstring();
    positionKey_.clear();
    bookmarkKey_.clear();
    bookmarks_.reset();
    savedPosition_.reset();
    playbackRate_ = 1;
    live_.speed(1.);
    finish_quality_start(false);
    startPending_ = true;
    ready_ = hasVideo_ = false;
    if (infoEnabled_) infoOverlay_.hide();
    dragSeek_.reset();
    activeSeek_.reset();
    forwardSeek_.reset();
    duration_ = 0;
    set_playing(false);
    EnableWindow(bar_.controls().subtitles, FALSE);
    bar_.set_seek_enabled(false);
    SendMessageW(bar_.controls().timeline, TBM_SETPOS, TRUE, 0);
    bar_.set_times(0, 0);
    caption(L"여는 중");
    if (audioVisible_) pane_.reset(0,0,frequency_,0,L"파일 여는 중…");
    if (mpv_) {
        start_file();
    } else if (!loadingModule_) {
        loadingModule_ = true;
        moduleWorker_ = std::jthread([this, owner = window_] {
            const auto com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            const auto module = media::load_mpv(owner);
            if (SUCCEEDED(com)) CoUninitialize();
            pendingModule_.store(module);
            PostMessageW(owner, media::mpv_ready, 0, 0);
        });
    }
}

static std::string wasapi_device(std::wstring_view id) {
    constexpr std::wstring_view prefix = L"{0.0.0.00000000}.";
    if (id.starts_with(prefix)) id.remove_prefix(prefix.size());
    return "wasapi/" + media::utf8(id);
}

void Player::stop_motion(){
    if(!motion_.active())return;
    mpv_.set("vo","gpu-next");
    mpv_.set("audio-delay","0");
    motion_.stop();
    finish_quality_start(true);
}
void Player::update_motion(){
    stop_motion();
    motionError_=false;
    motionStatus_=L"원본 출력";
    if(!wantMotion_||!ready_||!hasVideo_||mixing_||mpv_.flag("current-tracks/video/albumart"))return;
    const double fps=mpv_.number("container-fps")*playbackRate_;
    const auto gamma=mpv_.text("video-params/gamma");
    if(gamma==L"pq"||gamma==L"hlg"){motionStatus_=L"HDR · 원본 출력";return;}
    if(!std::isfinite(fps)||fps<=0){motionStatus_=L"프레임률 미확인 · 원본 출력";return;}
    motionMonitor_=MonitorFromWindow(window_,MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW monitor{};monitor.cbSize=sizeof(monitor);
    DEVMODEW mode{};mode.dmSize=sizeof(mode);
    double hz=mpv_.number("display-fps");
    if(GetMonitorInfoW(motionMonitor_,&monitor)&&
        EnumDisplaySettingsW(monitor.szDevice,ENUM_CURRENT_SETTINGS,&mode)&&mode.dmDisplayFrequency>1)
        hz=mode.dmDisplayFrequency;
    if(!std::isfinite(hz)||hz<=1){motionStatus_=L"주사율 미확인 · 원본 출력";return;}
    if(fps>=hz){motionStatus_=L"화면 주사율 이상 · 원본 출력";return;}
    motionError_=!motion_.start(mpv_,window_,render_,fps,hz,media::flowValues[flowMode_]);
    // mpv audio-delay is expressed in media time, the renderer runs in wall time.
    const double delay=std::min(1./fps,media::Motion::maxTransitionSeconds)*playbackRate_;
    if(!motionError_)mpv_.set("audio-delay",std::to_string(delay));
    else caption(L"NVIDIA 보간을 시작할 수 없어 원본 재생을 유지합니다");
}

void Player::start_file() {
    // FILE_LOADED selects the renderer. Do not advance video during device setup.
    if(wantMotion_||quality_.enabled())mpv_.set("pause","yes");
    comparing_=false;
    stop_motion();
    motionError_=false;
    set_video_message(nullptr);
    ShowWindow(render_, SW_SHOWNA);
    mpv_.set("volume", std::to_string(volume_.active));
    mpv_.set("speed", "1");
    mpv_.set("sub-delay", "0");
    mpv_.set("sub-visibility", "yes");
    mpv_.set("sid", "auto");
    mpv_.set("aid", "auto");
    mpv_.set("audio-device", audioOutput_ && audioOutput_->available()
        ? wasapi_device(audioOutput_->id) : "auto");
    std::error_code error;
    const auto path = std::filesystem::absolute(sourcePath_, error);
    if (error || !mpv_.command({"loadfile", media::utf8(path.wstring()), "replace"}, mediaRevision_))
        fail(L"파일을 열 수 없습니다.");
}

void Player::fail(const wchar_t* message) {
    finish_quality_start(false);
    if (infoEnabled_) toggle_info();
    editWhenReady_ = ready_ = startPending_ = hasVideo_ = false;
    set_playing(false);
    ShowWindow(render_, SW_HIDE);
    caption(L"재생할 수 없음");
    set_video_message(message);
}

void Player::process_events() {
    while (const auto event = mpv_.poll()) {
        if (event->event_id == MPV_EVENT_COMMAND_REPLY) {
            if (event->reply_userdata == mediaRevision_) {
                if (event->error < 0) fail(L"파일을 열 수 없습니다.");
                else loadAccepted_ = true;
            } else if (event->reply_userdata == screenshotTag) {
                if (event->error < 0) MessageBoxW(window_, L"현재 화면을 저장할 수 없습니다.", title, MB_ICONWARNING);
                else if (SetTimer(window_, frameCaptureTimer, 1600, nullptr)) caption(L"화면 저장됨");
            } else if (event->reply_userdata == subtitleTag && event->error < 0) {
                MessageBoxW(window_, L"자막 파일을 읽을 수 없습니다.", title, MB_ICONWARNING);
            }
        } else if (event->event_id == MPV_EVENT_END_FILE) {
            const auto end = static_cast<mpv_event_end_file*>(event->data);
            if (end->reason == MPV_END_FILE_REASON_ERROR && loadAccepted_)
                fail(L"파일을 재생할 수 없습니다. 파일 형식과 접근 권한을 확인하세요.");
        } else if (event->event_id == MPV_EVENT_FILE_LOADED && loadAccepted_) {
            ready_ = true;
            startPending_ = false;
            EnableWindow(bar_.controls().subtitles, TRUE);
            duration_ = mpv_.number("duration");
            bar_.set_seek_enabled(duration_ > 0);
            hasVideo_ = mpv_.number("vid") > 0;
            apply_quality();
            update_motion();
            if(audioVisible_)PostMessageW(window_,refreshTools,0,0);
            chapters_ = mpv_.chapters();
            update_chapter_marks();
            if (!sourceSubtitle_.empty()) load_subtitle(sourceSubtitle_.c_str());
            update_subtitle_button();
            const bool startPlaying=!editWhenReady_&&!editOpen_&&!(backgroundTest_&&GetEnvironmentVariableW(L"FW3_MEDIA_QA_PAUSE",nullptr,0));
            // Cold shader compilation happens in the render thread. Start the clock
            // only after the first source frame reaches the swap chain.
            waitingQuality_=startPlaying&&motion_.active()&&quality_.enabled()&&!qualityHdr_&&
                !qualityFilter_.failed()&&SetTimer(window_,qualityStartTimer,2500,nullptr);
            mpv_.set("pause",startPlaying&&!waitingQuality_?"no":"yes");
            set_playing(startPlaying);
            if (gain_ || equalizer_!=media::eqFlat) apply_sound();
            if (infoEnabled_) refresh_info();
            if(std::exchange(editWhenReady_,false))audio_command_menu(media::panel);
            else if (audioVisible_ && mixing_) refresh_layers(pane_.lane());
            else if (audioVisible_) analyze();
            caption(nullptr);
            progress();
        } else if(ready_&&event->event_id==MPV_EVENT_VIDEO_RECONFIG&&quality_.enabled()){
            // Some decoders report the transfer function only after the first frame.
            const auto gamma=mpv_.text("video-params/gamma");
            if(!gamma.empty()&&qualityHdr_!=(gamma==L"pq"||gamma==L"hlg"))apply_quality();
        } else if(event->event_id==MPV_EVENT_SEEK){
            motion_.reset();
        } else if (ready_ && event->event_id == MPV_EVENT_PLAYBACK_RESTART) {
            if(motion_.active()&&mpv_.text("hwdec-current")!=L"d3d11va"){
                stop_motion();
                motionError_=true;
            }
            const auto pending=std::exchange(forwardSeek_,std::nullopt);
            activeSeek_.reset();
            // Some demuxers ignore forward seeks and return the previous keyframe.
            // Pay the exact-decode cost only when a forward request made no progress.
            if (pending && !mixing_ && !dragSeek_ && !mpv_.flag("seeking") &&
                mpv_.number("time-pos",pending->target)<=pending->from+.001 &&
                pending->target>pending->from+.001 && !mpv_.flag("eof-reached")) {
                seek(pending->target);
                continue;
            }
            if (backgroundTest_) ++qaRestartCount_;
            progress();
        } else if (ready_ && event->event_id == MPV_EVENT_PROPERTY_CHANGE) {
            const std::string_view key = static_cast<mpv_event_property*>(event->data)->name;
            if (mixing_ && (key=="pause" || key=="eof-reached")) {
                if (!mpv_.flag("pause")) mpv_.set("pause","yes");
                continue;
            }
            if (key == "pause") {
                if(waitingQuality_&&mpv_.flag("pause"))continue;
                finish_quality_start(false);
                if(mpv_.flag("pause"))motion_.reset();
                set_playing(!mpv_.flag("pause"));
                progress();
            } else if (key == "eof-reached" && mpv_.flag("eof-reached") && !dragSeek_ && !loopEnd_) {
                if (auditionEnd_ || editOpen_ || mixing_) {
                    const auto origin=clickOrigin_;
                    mpv_.set("pause","yes");
                    auditionEnd_.reset();clickOrigin_.reset();
                    if(origin&&!mixing_)mpv_.command({"seek",std::to_string(*origin),"absolute+exact"});
                    KillTimer(window_,auditionTimer);
                    set_playing(false);
                    progress();
                } else if (!move_playlist(1) && !(playlistRepeat_.value_or(false) && open_playlist_item(0))) {
                    save_position();
                    set_playing(false);
                    progress();
                }
            } else if (key == "sid") update_subtitle_button();
            else if (key == "vid") hasVideo_ = mpv_.number("vid") > 0;
            else if (key == "duration") {
                duration_ = mpv_.number("duration");
                bar_.set_seek_enabled(duration_ > 0);
                update_chapter_marks();
            } else if (key == "chapter-list") {
                chapters_ = mpv_.chapters();
                update_chapter_marks();
            }
        }
    }
}

void Player::browse(FileSelection selection, HWND owner) {
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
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
    Microsoft::WRL::ComPtr<IFileDialogCustomize> customization;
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
        Microsoft::WRL::ComPtr<IShellItem> folder;
        if (!error && SUCCEEDED(SHCreateItemFromParsingName(path.parent_path().c_str(), nullptr, IID_PPV_ARGS(&folder))))
            dialog->SetFolder(folder.Get());
    }
    if (FAILED(dialog->Show(owner ? owner : window_)) || (owner && !IsWindowVisible(owner))) return;
    if (!subtitle) {
        Microsoft::WRL::ComPtr<IShellItemArray> results;
        DWORD count{};
        if (FAILED(dialog->GetResults(&results)) || FAILED(results->GetCount(&count))) return;
        std::vector<std::wstring> paths;
        paths.reserve(count);
        for (DWORD index = 0; index < count; ++index) {
            Microsoft::WRL::ComPtr<IShellItem> item;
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
    Microsoft::WRL::ComPtr<IShellItem> result;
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
    std::error_code directoryError;
    if (paths.size()==1 && std::filesystem::is_directory(paths.front(),directoryError)) {
        scan_music(paths.front());
        return;
    }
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
        } else if (ready_ && mpv_) {
            load_subtitle(subtitlePaths.front().c_str());
        } else if (startPending_) {
            sourceSubtitle_ = std::move(subtitlePaths.front());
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
        caption(nullptr);
        MessageBoxW(window_, L"재생 목록 또는 음악 폴더를 읽을 수 없습니다.", title, MB_OK | MB_ICONWARNING);
    }
}

void Player::set_playlist(std::vector<media::PlaylistEntry> entries, bool append, const wchar_t* requestedEndpoint) {
    playlistLoader_.cancel();
    if (!append) media::close_playlist_for_update(playlistDialog_);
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
    } else open_playlist_item(0, requestedEndpoint);
}

void Player::save_playlist() {
    if (playlist_.empty() || playlistSaving_) return;
    Microsoft::WRL::ComPtr<IFileSaveDialog> dialog;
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
    Microsoft::WRL::ComPtr<IShellItem> result;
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
            const auto& entry=playlist_[index];
            return entry.description.empty()?entry.path:entry.description;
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
            return true;
        },
        [this](HWND owner) { browse(FileSelection::enqueue, owner); });
    if (selected && (*selected != playlistIndex_ || !mpv_) && open_playlist_item(*selected))
        playlistLoader_.cancel();
}

void Player::load_subtitle(const wchar_t* path) {
    if (!ready_) {
        if (startPending_) sourceSubtitle_ = path;
        return;
    }
    std::error_code error;
    const auto full = std::filesystem::absolute(path, error);
    if (error) return;
    const auto tracks = mpv_.tracks("sub");
    for (const auto& track : tracks) {
        if (!track.external.empty() && std::filesystem::equivalent(full, track.external, error)) {
            mpv_.set("sid", std::to_string(track.id));
            mpv_.set("sub-visibility", "yes");
            update_subtitle_button();
            return;
        }
    }
    mpv_.set("sub-visibility", "yes");
    mpv_.command({"sub-add", media::utf8(full.wstring()), "select"}, subtitleTag);
}

void Player::reset_file_metadata() {
    videoClickWasPaused_.reset();
    videoPress_.reset();
    if (video_ && GetCapture() == video_) ReleaseCapture();
    ++mediaRevision_;
    loadAccepted_ = false;
    statisticsMeasurement_.reset();
    chapters_.clear();
    bar_.set_chapter_marks({});
    externalSubtitle_.clear();
    subtitleDelayMs_ = 0;
    bar_.set_subtitle_status(false, true, 0);
}

void Player::update_subtitle_button() {
    const bool loaded = mpv_.number("sid") > 0;
    externalSubtitle_ = mpv_.text("current-tracks/sub/external-filename");
    bar_.set_subtitle_status(loaded, mpv_.flag("sub-visibility"), subtitleDelayMs_);
}

bool Player::subtitle_command(UINT command) {
    if (command == openSubtitle) {
        if (ready_) browse(FileSelection::subtitle);
        return true;
    }
    if (!ready_) return false;
    if (command >= embeddedTrackBase && command < chapterBase) {
        const auto tracks = mpv_.tracks("sub");
        const size_t index = command - embeddedTrackBase;
        if (index >= tracks.size()) return true;
        mpv_.set("sid", std::to_string(tracks[index].id));
        mpv_.set("sub-visibility", "yes");
    } else if (command == subtitleOff) mpv_.set("sid", "no");
    else if (command == toggleSubtitleVisibility) {
        mpv_.set("sub-visibility", mpv_.flag("sub-visibility") ? "no" : "yes");
    } else if (command == subtitleEarlier || command == subtitleLater || command == subtitleReset) {
        if (command == subtitleReset) subtitleDelayMs_ = 0;
        else subtitleDelayMs_ += command == subtitleLater ? subtitleStepMs : -subtitleStepMs;
        mpv_.set("sub-delay", std::to_string(static_cast<double>(subtitleDelayMs_) / 1000));
    } else return false;
    update_subtitle_button();
    return true;
}

void Player::append_subtitle_menu(HMENU menu, bool inlineSync) {
    AppendMenuW(menu, MF_STRING, openSubtitle, L"자막 열기\tCtrl+L");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const bool loaded = mpv_.number("sid") > 0;
    AppendMenuW(menu, MF_STRING | (loaded ? 0 : MF_CHECKED), subtitleOff, L"자막 트랙 끄기");
    const auto tracks = mpv_.tracks("sub");
    for (size_t i = 0; i < tracks.size(); ++i) {
        const auto& track = tracks[i];
        const auto label = (track.external.empty() ? L"내장 " : L"외부 ") + std::to_wstring(i+1) + L" · " + track.name;
        AppendMenuW(menu, MF_STRING | (track.selected ? MF_CHECKED : 0), embeddedTrackBase + i, label.c_str());
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const UINT visibility = !loaded ? MF_GRAYED : mpv_.flag("sub-visibility") ? MF_CHECKED : MF_UNCHECKED;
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
    if (!ready_ || !mpv_) return;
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

namespace fs = std::filesystem;

static fs::path audio_folder(const wchar_t* name) {
    auto root = fw3::data::directory(title);
    if (root.empty()) return {};
    root /= name;
    std::error_code error;
    fs::create_directories(root,error);
    return error ? fs::path{} : root;
}

static fs::path project_dialog(HWND owner,bool save,const fs::path& current) {
    Microsoft::WRL::ComPtr<IFileDialog> dialog;
    if(FAILED(CoCreateInstance(save?CLSID_FileSaveDialog:CLSID_FileOpenDialog,nullptr,
        CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return {};
    const COMDLG_FILTERSPEC type{L"FW3 멀티트랙 작업",L"*.fw3mix"};
    dialog->SetTitle(save?L"멀티트랙 작업 저장":L"멀티트랙 작업 열기");
    dialog->SetFileTypes(1,&type);
    dialog->SetDefaultExtension(L"fw3mix");
    if(FAILED(dialog->SetOptions(FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR|
        (save?FOS_OVERWRITEPROMPT|FOS_STRICTFILETYPES:FOS_FILEMUSTEXIST))))return {};
    if(!current.empty()){
        Microsoft::WRL::ComPtr<IShellItem> folder;
        if(SUCCEEDED(SHCreateItemFromParsingName(current.parent_path().c_str(),nullptr,IID_PPV_ARGS(&folder))))
            dialog->SetFolder(folder.Get());
        if(save)dialog->SetFileName(current.filename().c_str());
    }
    if(FAILED(dialog->Show(owner)))return {};
    Microsoft::WRL::ComPtr<IShellItem> file;
    PWSTR value{};
    if(FAILED(dialog->GetResult(&file))||FAILED(file->GetDisplayName(SIGDN_FILESYSPATH,&value)))return {};
    fs::path chosen(value);
    CoTaskMemFree(value);
    return chosen;
}

static fs::path audio_destination(HWND owner, bool png, bool video=false) {
    Microsoft::WRL::ComPtr<IFileSaveDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)))) return {};
    const COMDLG_FILTERSPEC formats[] = {{L"FLAC",L"*.flac"},{L"WAV",L"*.wav"},{L"MP3",L"*.mp3"},{L"AAC",L"*.m4a"}};
    const COMDLG_FILTERSPEC image{L"PNG",L"*.png"};
    const COMDLG_FILTERSPEC movie[]={{L"MP4",L"*.mp4"},{L"Matroska",L"*.mkv"}};
    dialog->SetFileTypes(video?2:png ? 1 : ARRAYSIZE(formats),video ? movie : png ? &image : formats);
    dialog->SetDefaultExtension(video ? L"mp4" : png ? L"png" : L"flac");
    dialog->SetOptions(FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_STRICTFILETYPES|FOS_OVERWRITEPROMPT|FOS_NOCHANGEDIR);
    if (FAILED(dialog->Show(owner))) return {};
    Microsoft::WRL::ComPtr<IShellItem> item;
    PWSTR value{};
    if (FAILED(dialog->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&value))) return {};
    fs::path result(value);
    CoTaskMemFree(value);
    return result;
}

void Player::music_folder(bool previous) {
    std::wstring path;
    if (previous) {
        wchar_t stored[32768]{};
        if (!ui::read_setting_text(title,L"MusicFolder",stored,sizeof(stored)) || !*stored) {
            music_folder(false);
            return;
        }
        path = stored;
    } else {
        Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)))) return;
        dialog->SetTitle(L"음악 폴더 선택 · 하위 폴더 포함");
        dialog->SetOptions(FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR);
        if (FAILED(dialog->Show(window_))) return;
        Microsoft::WRL::ComPtr<IShellItem> item;
        PWSTR value{};
        if (FAILED(dialog->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&value))) return;
        path = value;
        CoTaskMemFree(value);
    }
    scan_music(path);
}

void Player::scan_music(const std::wstring& path) {
    ui::write_setting_text(title,L"MusicFolder",path.c_str());
    caption(L"음악 폴더 읽는 중");
    open_playlist_file(path.c_str(),false);
}

void Player::graph_menu(bool pointer){
    using namespace fw3::media;
    if(mixing_||!ready_||writing_)return;
    HMENU menu=CreatePopupMenu();
    if(!menu)return;
    const bool range=pane_.selected();
    const auto item=[&](UINT id,const wchar_t* label,bool enabled=true){
        AppendMenuW(menu,MF_STRING|(enabled?0:MF_GRAYED),id,label);
    };
    item(undoAudio,L"실행 취소\tCtrl+Z",!undo_.empty());
    item(redoAudio,L"다시 실행\tCtrl+Y",!redo_.empty());
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    item(preciseRange,L"시작·끝 시각 입력…");
    item(selectAll,L"전체 선택\tCtrl+A");
    item(zoom,L"선택 구간 확대",range);
    item(zoomReset,L"전체 보기");
    item(saveGraph,L"그래프 PNG 저장…",!pane_.pixels().empty());
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    item(cutAudio,L"잘라내기\tCtrl+X",range);
    item(copyAudio,L"복사\tCtrl+C",range);
    item(pasteAudio,L"붙여넣기\tCtrl+V",bool(clipboard_));
    item(deleteAudio,L"삭제\tDel",range);
    item(cropAudio,L"선택 구간만 남기기",range);
    item(insertSilence,L"무음 삽입…");
    item(mixAudio,L"다른 음원 믹스…");
    if(auto effects=CreatePopupMenu()){
        if(AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(effects),L"오디오 효과")){
            AppendMenuW(effects,MF_STRING,adjustAudio,L"속도·음높이·음량 및 효과 조합…");
            AppendMenuW(effects,MF_STRING,silence,L"무음");
            AppendMenuW(effects,MF_STRING,fadeIn,L"페이드 인");
            AppendMenuW(effects,MF_STRING,fadeOut,L"페이드 아웃");
            AppendMenuW(effects,MF_STRING,amplify,L"증폭 +3 dB");
            AppendMenuW(effects,MF_STRING,attenuate,L"감쇠 −3 dB");
            AppendMenuW(effects,MF_STRING,normalize,L"음량 정규화 (−16 LUFS)");
            AppendMenuW(effects,MF_STRING,denoise,L"잡음 감소");
            AppendMenuW(effects,MF_STRING,reverseAudio,L"역방향");
        }else DestroyMenu(effects);
    }
    RECT box{};GetWindowRect(pane_.edit,&box);
    POINT pt{box.left,box.top};
    if(pointer)GetCursorPos(&pt);
    const auto id=track_media_menu(menu,TPM_RIGHTALIGN|TPM_RIGHTBUTTON,pt.x,pt.y,pointer?nullptr:pane_.edit);
    if(id)audio_command_menu(id);
}

void Player::apply_sound() {
    using namespace fw3::media;
    const char* filters[] = {"","lavfi=[bass=g=5:f=110]","lavfi=[equalizer=f=1800:t=q:w=1:g=4]","lavfi=[treble=g=4:f=5000]"};
    mpv_.set("replaygain",gain_ ? "track" : "no");
    mpv_.set("af",filters[equalizer_ - eqFlat]);
}

void Player::analyze(double from, double to) {
    if (!ready_ || !audioVisible_ || writing_ || mixing_) return;
    audioWorker_.cancel();
    if (to <= from) to = duration_;
    const int rate = std::clamp(static_cast<int>(mpv_.number("audio-params/samplerate",48000)),8000,384000);
    pane_.reset(from,to,frequency_,rate,L"오디오 분석 중 · 처음 사용할 때 FFmpeg를 설치합니다.");
    if (mpv_.tracks("audio").empty() || to <= from) {
        pane_.status(L"분석할 오디오 트랙이 없습니다.");
        return;
    }
    media::AudioJob job;
    job.action = frequency_ ? media::spectrum : media::waveform;
    job.input = sourcePath_;
    job.stream = audio_stream();
    job.begin = from;
    job.end = to;
    job.rate = rate;
    audioWorker_.start(window_,std::move(job));
}

int Player::audio_stream() const {
    const auto tracks = mpv_.tracks("audio");
    for (size_t i = 0; i < tracks.size(); ++i)
        if (tracks[i].selected) return static_cast<int>(i);
    return 0;
}

static fs::path unique_audio(const wchar_t* folder, const wchar_t* extension) {
    auto path = audio_folder(folder);
    if (path.empty()) return {};
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t name[96]{};
    swprintf_s(name,L"%04u-%02u-%02u_%02u-%02u-%02u-%03u_%lu.%ls",now.wYear,now.wMonth,now.wDay,
               now.wHour,now.wMinute,now.wSecond,now.wMilliseconds,GetCurrentProcessId(),extension);
    return path/name;
}

void Player::sync_picture(bool force) {
    if (!mixing_) return;
    const auto& clips=monitor_.empty()?layers_:monitor_;
    const auto cycle=live_.cycle();
    if(previewCycle_!=cycle){force=true;previewCycle_=cycle;}
    const auto now=live_.position();
    if(std::any_of(clips.begin(),clips.end(),media::styled)){
        RECT rect{};GetClientRect(video_,&rect);
        if(!rect.right||!rect.bottom)return;
        if(!sceneWindow_){
            sceneWindow_=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,renderClass,nullptr,WS_CHILD|WS_VISIBLE,
                0,0,rect.right,rect.bottom,video_,nullptr,instance_,nullptr);
            if(!sceneWindow_){pane_.status(L"합성 화면을 열 수 없습니다.");return;}
            update_progress_timer();
            if(previewPlaying_&&preview_)preview_.set("pause","yes");
            previewPlaying_=false;previewIndex_=SIZE_MAX;
            if(previewWindow_)ShowWindow(previewWindow_,SW_HIDE);
            ShowWindow(render_,SW_HIDE);
        }
        scene_.request(sceneWindow_,clips,std::min(now,std::max(0.,media::mix_duration(clips)-.00001)),
            rect.right,rect.bottom,std::exchange(sceneDirty_,false));
        return;
    }
    if(sceneWindow_){close_scene();update_progress_timer();force=true;}
    const auto* clip=media::picture_at(clips,std::min(now,std::max(0.,media::mix_duration(clips)-.00001)));
    if (!clip) {
        if (preview_ && previewPlaying_) preview_.set("pause","yes");
        previewPlaying_=false;
        if (previewWindow_ && IsWindowVisible(previewWindow_)) ShowWindow(previewWindow_,SW_HIDE);
        if(IsWindowVisible(render_))ShowWindow(render_,SW_HIDE);
        previewIndex_=SIZE_MAX;
        return;
    }
    if (!previewWindow_) {
        RECT rect{};
        GetClientRect(video_,&rect);
        previewWindow_=CreateWindowExW(0,renderClass,nullptr,WS_CHILD|WS_CLIPCHILDREN,
            0,0,rect.right,rect.bottom,video_,nullptr,instance_,nullptr);
        if (!previewWindow_ || !preview_.preview_from(mpv_,window_,previewWindow_)) {
            pane_.status(L"영상 미리보기를 초기화하지 못했습니다.");
            return;
        }
    }
    if (!preview_) return;
    align_preview();
    if (IsWindowVisible(render_)) ShowWindow(render_,SW_HIDE);
    const auto index=size_t(clip-clips.data());
    if (previewFile_!=clip->file) {
        preview_.set("pause","yes");
        preview_.set("play-direction","forward");
        previewPlaying_=false;
        previewLoaded_=false;
        previewFile_=clip->file;
        previewIndex_=SIZE_MAX;
        preview_.command({"loadfile",media::utf8(clip->file.wstring()),"replace"},++previewTag_);
        return;
    }
    if (!previewLoaded_) return;
    if (!IsWindowVisible(previewWindow_)) ShowWindow(previewWindow_,SW_SHOWNA);
    const auto target=std::min(media::source_time(*clip,now),std::max(0.,clip->out-.001));
    const bool playing=live_.active();
    const auto tick=GetTickCount64();
    const auto origin=clip->reverse?clip->out+clip->offset*clip->tempo:clip->in-clip->offset*clip->tempo;
    const double speed=clip->tempo*playbackRate_;
    const bool change=previewIndex_==SIZE_MAX || std::abs(previewOrigin_-origin)>.00001 ||
        previewSpeed_!=speed || previewReverse_!=clip->reverse;
    if (change) {
        preview_.set("speed",std::to_string(speed));
        preview_.set("play-direction",clip->reverse?"backward":"forward");
        previewIndex_=index;
        previewOrigin_=origin;
        previewSpeed_=speed;
        previewReverse_=clip->reverse;
    }
    const bool drift=playing && tick-lastCheck_>=180 && !preview_.flag("seeking");
    if (drift) lastCheck_=tick;
    if (force || change || (previewPlaying_ && !playing) || (drift && std::abs(preview_.number("time-pos",target)-target)>.09*clip->tempo)) {
        preview_.command({"seek",std::to_string(target),"absolute+exact"});
        lastCheck_=tick;
    }
    if (force || change || previewPlaying_!=playing) {
        preview_.set("pause",playing?"no":"yes");
        previewPlaying_=playing;
    }
}

void Player::picture_events() {
    while (const auto ev=preview_.poll()) {
        if (ev->event_id==MPV_EVENT_COMMAND_REPLY && ev->reply_userdata==previewTag_) {
            previewAccepted_=previewTag_;
            if (ev->error<0) pane_.status(L"영상 클립을 열 수 없습니다.");
        } else if (ev->event_id==MPV_EVENT_FILE_LOADED && previewAccepted_==previewTag_) {
            previewLoaded_=true;
            sync_picture(true);
        } else if (ev->event_id==MPV_EVENT_END_FILE && ev->data &&
                   static_cast<const mpv_event_end_file*>(ev->data)->reason==MPV_END_FILE_REASON_ERROR)
            pane_.status(L"영상 클립을 재생할 수 없습니다.");
    }
}

void Player::refresh_layers(size_t selected, std::wstring hint,bool keepPoints) {
    if (!mixing_ || layers_.empty()) return;
    scene_.select();
    media::order_tracks(layers_);
    stop_motion();
    const bool solo=std::any_of(layers_.begin(),layers_.end(),[](const auto& l){return !l.disabled&&l.solo;});
    std::vector<ui::AudioPane::Lane> rows;
    pane_.decode=media::timeline_frame;
    pane_.timestamps=media::frame_times;
    std::array<std::wstring,8> names;
    unsigned video=0,audio=0,titles=0;
    for(unsigned track=0;track<names.size();++track){
        auto it=std::find_if(layers_.begin(),layers_.end(),[&](const auto& l){return l.track==track;});
        if(it!=layers_.end())names[track]=it->empty()?L"빈 트랙":it->titleOnly?L"텍스트"+std::to_wstring(++titles):it->picture?
            L"영상"+std::to_wstring(++video):L"오디오"+std::to_wstring(++audio);
    }
    for(const auto& l:layers_){
        ui::AudioPane::Lane row{};
        row.track=l.track;
        row.name=names.at(l.track);
        row.disabled=l.disabled;
        row.folded=l.folded;row.titleOnly=l.titleOnly;
        row.source=l.titleOnly?l.visual.text:l.file.wstring();
        if(!l.empty()){
            row.offset=l.offset;row.length=l.length();
            row.duration=l.duration;row.from=l.in/l.duration;row.to=l.out/l.duration;
            row.reverse=l.reverse;row.video=bool(l.picture);
            row.tempo=l.tempo;row.fadeIn=l.fadeInSec;row.fadeOut=l.fadeOutSec;
            row.width=l.picture.width;row.height=l.picture.height;
            row.mute=l.mute;row.solo=l.solo;
            row.muted=l.pcm&&(l.mute||(solo&&!l.solo));
            row.peaks=l.peaks;
            if(l.pcm){
                row.stereo=std::shared_ptr<const float>(l.pcm,l.pcm->data);
                row.frames=l.pcm->frames;
            }
            if(l.picture){
                row.aspect=double(l.picture.width)/l.picture.height;
                row.fps=l.picture.fps;
                if(l.visual!=media::Visual{}){
                    const auto& v=l.visual;
                    row.effectSummary=std::to_wstring(v.scale)+L"%  ·  불투명도 "+std::to_wstring(v.alpha)+L"%";
                    if(!v.text.empty())row.effectSummary+=L"  ·  글자";
                    if(v.shape)row.effectSummary+=L"  ·  도형";
                    if(v.enter||v.exit)row.effectSummary+=L"  ·  전환";
                }
            }
        }
        rows.push_back(std::move(row));
    }
    pane_.lanes(std::move(rows),std::min(selected,layers_.size()-1),std::move(hint),keepPoints);
    monitor_.clear();
    sceneDirty_=true;
    live_.update(layers_);
    live_.volume(volume_.active);
    if (live_.position()>media::mix_duration(layers_)) live_.seek(0);
    set_playing(live_.active());
    layout();
    sync_picture(!live_.active());
    progress();
}

void Player::remember_mix() {
    if (mixUndo_.size()>=64) mixUndo_.pop_front();
    mixUndo_.push_back(layers_);
    mixRedo_.clear();

}

void Player::track_popup(HWND button,bool exporting){
    using namespace fw3::media;
    if(!mixing_||writing_||pane_.lane()>=layers_.size())return;
    const auto& c=layers_[pane_.lane()];
    const bool clip=!c.empty();
    const double at=live_.position();
    const bool inside=clip&&at>=c.offset+.005&&at<=c.offset+c.length()-.005;
    const auto menu=CreatePopupMenu();
    if(!menu)return;
    HMENU group=menu;
    const auto submenu=[&](const wchar_t* label){
        group=CreatePopupMenu();
        if(!group||!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(group),label)){
            if(group)DestroyMenu(group);
            group=menu;
        }
    };
    const auto item=[&](UINT command,const wchar_t* text,bool enabled=true,bool checked=false){
        AppendMenuW(group,MF_STRING|(enabled?0:MF_GRAYED)|(checked?MF_CHECKED:0),command,text);
    };
    const auto divider=[&]{AppendMenuW(menu,MF_SEPARATOR,0,nullptr);};
    if(exporting){
        item(exportTrack,c.picture?L"이 영상 트랙만 인코딩…":L"이 오디오 트랙만 내보내기…",clip);
        divider();
        if(contains_video())item(exportVideo,L"전체 영상 인코딩…\tCtrl+E");
        item(exportAudio,L"오디오 믹스 내보내기…");
    }else{
        if(!clip)item(addTitle,L"텍스트 추가…");
        if(clip){
            if(c.picture)item(visualEdit,L"영상 합성 및 효과…");
            submenu(L"분할 및 다듬기");
            item(splitClip,L"재생 위치에서 분할\tCtrl+K",inside);
            item(splitAcross,L"모든 트랙 분할\tCtrl+Shift+K");
            item(trimBefore,L"재생 위치 앞부분 자르기",inside);
            item(trimAfter,L"재생 위치 뒷부분 자르기",inside);
            item(trimRange,L"선택 구간만 남기기",pane_.selected()&&pane_.end()>c.offset&&pane_.begin()<c.offset+c.length());
            group=menu;
            item(fitSelection,L"선택 구간에 맞춰 확대",pane_.selected());
            divider();
            item(cutAudio,L"잘라내기\tCtrl+X");
            item(copyAudio,L"복사\tCtrl+C");
        }
        item(pasteAudio,L"재생 위치에 붙여넣기\tCtrl+V",bool(clipBoard_));
        if(clip){
            item(cloneClip,L"클립 복제\tCtrl+D");
            item(removeClip,L"클립 삭제\tDel");
            item(rippleDelete,L"클립 삭제 후 간격 닫기\tShift+Del");
            divider();
            submenu(L"재생 및 효과");
            item(reverseClip,L"역방향 재생",true,c.reverse);
            if(c.pcm){
                item(quickFade,L"양끝 페이드 0.5초");
                item(clearFades,L"페이드 해제",c.fadeInSec>0||c.fadeOutSec>0);
                item(muteLayer,L"음소거",true,c.mute);
                item(soloLayer,L"솔로",true,c.solo);
            }
            item(editLayer,c.picture?L"원본 구간 및 배속…":L"클립 속성 및 효과…");
            group=menu;
        }
        divider();
        submenu(L"트랙 관리");
        if(!c.titleOnly)item(addClip,L"트랙 끝에 클립 추가…");
        auto peer=[&](unsigned track){
            return std::any_of(layers_.begin(),layers_.end(),[&](const auto& other){
                return other.track==track&&bool(other.pcm&&!other.picture)==bool(c.pcm&&!c.picture);
            });
        };
        item(raiseTrack,L"트랙 위로 이동",c.track>0&&peer(c.track-1));
        item(lowerTrack,L"트랙 아래로 이동",peer(c.track+1));
        item(closeGaps,L"이 트랙의 모든 간격 닫기",clip);
        item(cloneLayer,L"트랙 복제",track_count()<8);
        item(removeLayer,L"트랙 제거",track_count()>1);
    }
    RECT rect{};GetWindowRect(button,&rect);
    const auto chosen=track_media_menu(menu,TPM_TOPALIGN|(exporting?TPM_RIGHTALIGN:TPM_LEFTALIGN),
        exporting?rect.right:rect.left,rect.bottom,button);
    if(chosen&&mixing_)audio_command_menu(chosen);
}

void Player::layer_command(UINT id) {
    using namespace fw3::media;
    if (writing_) { refresh_layers(pane_.lane(),L"처리 중입니다."); return; }
    const auto revision=mediaRevision_;
    if (id==previewMix) return toggle_play();
    if (id==saveSession || id==loadSession) {
        AudioJob job;
        job.action=static_cast<AudioAction>(id);
        const auto path=project_dialog(window_,id==saveSession,projectFile_);
        if(path.empty()||revision!=mediaRevision_||writing_)return;
        if(id==saveSession){
            if(layers_.empty())return;
            job.output=path;
            job.layers=layers_;
        }else job.input=path;
        pane_.status(id==saveSession ? L"작업 저장 중…" : L"저장한 트랙 복원 중…");
        if (id==loadSession) mpv_.set("pause","yes");
        writing_=true;
        writeRevision_=revision;
        audioWorker_.start(window_,std::move(job));
        return;
    }
    if (id==tracksView && !layers_.empty()) {
        if(mixing_)return;
        mixing_=true;
        mpv_.set("pause","yes");
        audioWorker_.cancel();
        refresh_layers(0);
        return;
    }
    if(id==addLayer){
        const auto next=track_count();
        if(next>=8||layers_.size()>=512){pane_.status(L"트랙 8개 또는 클립 수 제한에 도달했습니다.");return;}
        remember_mix();
        for(auto& c:layers_)++c.track;
        layers_.emplace_back();
        refresh_layers(layers_.size()-1,L"빈 트랙의 T로 텍스트를, +로 미디어를 추가하세요.");
        return;
    }
    if(id==trackContext){
        if(pane_.lane()>=layers_.size())return;
        const auto menu=CreatePopupMenu();
        if(!menu)return;
        const UINT flag=pane_.has_click()?MF_STRING:MF_GRAYED;
        AppendMenuW(menu,flag,pointIn,L"시작 포인트 지정");
        AppendMenuW(menu,flag,pointOut,L"종료 포인트 지정");
        AppendMenuW(menu,pane_.marked()?MF_STRING:MF_GRAYED,clearPoints,L"포인트 해제");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,equalTracks,L"트랙 높이 균등하게");
        const auto track=layers_[pane_.lane()].track;
        const auto at=pane_.context_time();
        if(at>=0&&std::any_of(layers_.begin(),layers_.end(),[&](const auto& c){return c.track==track&&c.offset>at;})&&
           std::none_of(layers_.begin(),layers_.end(),[&](const auto& c){return c.track==track&&at>=c.offset&&at<c.offset+c.length();}))
            AppendMenuW(menu,MF_STRING,closeGap,L"이 간격 닫기");
        POINT pt{};GetCursorPos(&pt);
        const auto chosen=track_media_menu(menu,TPM_RIGHTBUTTON,pt.x,pt.y);
        if(chosen&&mixing_){
            if(chosen==equalTracks){pane_.equalize();layout();}
            else if(chosen==closeGap)layer_command(closeGap);
            else if(chosen==pointIn||chosen==pointOut||chosen==clearPoints){
                if(chosen==clearPoints&&live_.active()&&pane_.point(1)>=0)live_.seek(live_.position());
                pane_.mark(chosen==pointIn?0:chosen==pointOut?1:-1);
            }
        }
        return;
    }
    if(id==addClip&&pane_.lane()<layers_.size()&&layers_[pane_.lane()].titleOnly)return;
    if (id==newMix || id==tracksView || id==addClip || id==exportAudio || id==exportVideo || id==exportTrack) {
        AudioJob job;
        job.input=sourcePath_;
        job.stream=audio_stream();
        job.end=std::max(duration_,1.);
        job.rate=48000;
        if (id!=exportAudio && id!=exportVideo && id!=exportTrack) {
            if (id==addClip) {
                job.destination=int(layers_.at(pane_.lane()).track);
                Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
                if (FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)))) return;
                dialog->SetTitle(L"선택한 트랙 끝에 추가할 클립");
                if (FAILED(dialog->Show(window_)) || revision!=mediaRevision_) return;
                Microsoft::WRL::ComPtr<IShellItem> item;
                PWSTR value{};
                if (FAILED(dialog->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&value))) return;
                job.input=value;
                job.stream=0;
                CoTaskMemFree(value);
                // When both streams are cached, appending a movie needs no second decode.
                Layer cached;
                for(const auto& c:layers_)if(c.file==job.input&&!c.stream){
                    if(c.picture)cached.picture=c.picture;
                    if(c.pcm){
                        cached.file=c.file;cached.pcm=c.pcm;cached.peaks=c.peaks;
                        cached.out=cached.duration=c.duration;
                    }
                }
                if(cached.picture&&cached.pcm)return append_clip(std::move(cached),job.destination);
            }
            job.action=scanLayer;
            job.replace=id==newMix;
            pane_.status(L"트랙 파형 읽는 중…");
        } else {
            const bool one=id==exportTrack;
            if(one&&(pane_.lane()>=layers_.size()||layers_[pane_.lane()].empty()))return;
            const unsigned track=one?layers_[pane_.lane()].track:0;
            for(auto c:layers_){
                if(c.empty()||(one&&c.track!=track))continue;
                if(!one&&c.disabled)continue;
                if(one)c.disabled=c.mute=c.solo=false;
                job.layers.push_back(std::move(c));
            }
            const bool video=id==exportVideo||(one&&bool(layers_[pane_.lane()].picture));
            const bool solo=std::any_of(job.layers.begin(),job.layers.end(),[](const auto& l){return l.solo;});
            if(video&&std::none_of(job.layers.begin(),job.layers.end(),[](const auto& c){return bool(c.picture);})){
                pane_.status(L"활성화된 영상 트랙이 없습니다.");return;
            }
            if(!video&&std::none_of(job.layers.begin(),job.layers.end(),[solo](const auto& l){return l.pcm&&!l.mute&&(!solo||l.solo);})){
                pane_.status(L"소리가 켜진 트랙이 없습니다.");return;
            }
            job.action=renderMix;
            job.singleTrack=one;
            job.replace=true;
            if(video&&(!choose_encoding(window_,instance_,theme_,job)||revision!=mediaRevision_))return;
            job.output=audio_destination(window_,false,video);
            if(job.output.empty()||revision!=mediaRevision_)return;
            std::error_code ec;
            for(const auto& c:layers_)if(!c.empty()&&fs::equivalent(c.file,job.output,ec)){
                pane_.status(L"트랙 원본과 다른 이름으로 저장하세요.");return;
            }
            if(video){
                const auto ext=job.output.extension().wstring();
                if(_wcsicmp(ext.c_str(),L".mp4")&&_wcsicmp(ext.c_str(),L".mkv")){
                    pane_.status(L"MP4 또는 MKV 파일을 선택하세요.");return;
                }
                if(live_.active())toggle_play();
                job.encoding.state=encoding_=std::make_shared<EncodeState>();
                lastPercent_=-2;SetTimer(window_,encodingTimer,200,nullptr);
            }
            if(one)pane_.select(0,0);
            pane_.status(one?L"선택한 트랙 내보내는 중…":L"믹스 내보내는 중…");
        }
        mpv_.set("pause","yes");
        writing_=true;
        writeRevision_=revision;
        audioWorker_.start(window_,std::move(job));
        return;
    }
    if (layers_.empty()) return;
    const auto index=std::min(pane_.lane(),layers_.size()-1);
    auto l=layers_[index];
    if(id==foldTrack){
        for(auto& c:layers_)if(c.track==l.track)c.folded=!l.folded;
        return refresh_layers(index,{},true);
    }
    if(id==raiseTrack||id==lowerTrack){
        const unsigned other=id==raiseTrack?l.track-1:l.track+1;
        if(std::none_of(layers_.begin(),layers_.end(),[&](const auto& c){
            return c.track==other&&bool(c.pcm&&!c.picture)==bool(l.pcm&&!l.picture);
        }))return;
        remember_mix();
        for(auto& c:layers_){
            if(c.track==other)c.track=l.track;
            else if(c.track==l.track)c.track=other;
        }
        return refresh_layers(index,{},true);
    }
    if(id==addTitle){
        if(!l.empty())return;
        if(live_.active())toggle_play();
        l.titleOnly=true;l.duration=86400;l.picture={1920,1080,30,0};
        l.offset=std::min(86400.,pane_.selected()?pane_.begin():live_.position());
        l.out=pane_.selected()?std::clamp(pane_.end()-l.offset,.005,86400.):5.;
        l.visual.ty=50;
        l.folded=false;
        id=visualEdit;
    }
    if(id==fitSelection)return pane_.fit_selection();
    if(id==splitClip||id==splitAcross){
        auto next=layers_;
        const auto selected=split_at(next,index,live_.position(),id==splitAcross);
        if(selected==SIZE_MAX){pane_.status(L"클립 안쪽에서 분할하세요. 최대 512개까지 편집할 수 있습니다.");return;}
        remember_mix();layers_=std::move(next);
        return refresh_layers(selected);
    }
    if(id==closeGaps||id==closeGap){
        auto next=layers_;
        if(!close_gaps(next,l.track,id==closeGap?pane_.context_time():-1))return;
        remember_mix();layers_=std::move(next);
        return refresh_layers(index);
    }
    if(l.empty()&&(id==cutAudio||id==copyAudio||id==cloneClip||id==splitClip||id==removeClip||
        id==deleteAudio||id==moveLayer||id==editLayer||id>=trimEdge))return;
    if(!l.pcm&&(id==muteLayer||id==soloLayer))return;
    if (id==zoomIn || id==zoomOut || id==zoomReset) return pane_.zoom(id==zoomIn?1:id==zoomOut?-1:0);
    if ((id==copyAudio || id==cutAudio) && pane_.selected()) {
        const auto a=std::clamp(pane_.begin()-l.offset,0.,l.length());
        const auto b=std::clamp(pane_.end()-l.offset,0.,l.length());
        if (b<=a) return;
        const auto slice=[&](double start,double end,double at) {
            auto part=l;
            part.offset=at;
            part.in=l.reverse?l.out-end*l.tempo:l.in+start*l.tempo;
            part.out=l.reverse?l.out-start*l.tempo:l.in+end*l.tempo;
            part.fadeInSec=start<=.00001?std::min(l.fadeInSec,part.length()):0;
            part.fadeOutSec=end>=l.length()-.00001?std::min(l.fadeOutSec,part.length()-part.fadeInSec):0;
            return part;
        };
        clipBoard_=slice(a,b,0);
        if (id==copyAudio) {
            pane_.select(0,0);
            pane_.status(L"구간을 복사했습니다. 눈금에서 삽입할 위치를 클릭하세요.");
            return;
        }
        if (a>.00001 || b<l.length()-.00001) {
            if (a>.00001 && b<l.length()-.00001 && layers_.size()>=512) {
                pane_.select(0,0);
                pane_.status(L"클립 수 제한으로 잘라내지 못했습니다.");
                return;
            }
            remember_mix();
            for (auto& other:layers_) if (other.track==l.track && other.offset>=l.offset+l.length()-.00001)
                other.offset=std::max(0.,other.offset-(b-a));
            if (a>.00001) {
                layers_[index]=slice(0,a,l.offset);
                if (b<l.length()-.00001) layers_.push_back(slice(b,l.length(),l.offset+a));
            } else layers_[index]=slice(b,l.length(),l.offset);
            live_.seek(l.offset+a);
            return refresh_layers(index,L"선택 구간을 잘라냈습니다. Ctrl+V로 다시 삽입할 수 있습니다.");
        }
    }
    if (id==copyAudio || id==cutAudio) {

        clipBoard_=l;
        if (id==copyAudio) { pane_.status(L"클립을 복사했습니다. 눈금에서 위치를 고르고 Ctrl+V로 삽입하세요."); return; }
        remember_mix();
        layers_.erase(layers_.begin()+index);
        bool remains=false;
        for (auto& c:layers_) if (c.track==l.track) {
            remains=true;
            if (c.offset>=l.offset+l.length()-.00001) c.offset=std::max(0.,c.offset-l.length());
        }
        if(!remains){
            Layer empty;empty.track=l.track;empty.folded=l.folded;empty.disabled=l.disabled;
            layers_.insert(layers_.begin()+index,empty);
        }
        live_.seek(l.offset);
        return refresh_layers(index,L"클립을 잘라냈습니다. 붙여넣을 위치를 선택하세요.");
    }
    if (id==pasteAudio) {
        if (!clipBoard_) return;
        auto inserted=*clipBoard_;
        if(!l.empty()&&(l.titleOnly!=inserted.titleOnly||bool(l.picture)!=bool(inserted.picture))){
            pane_.status(L"같은 종류의 트랙이나 빈 트랙에 붙여넣으세요.");return;
        }
        const double pos=std::min(live_.position(),mix_duration(layers_));
        inserted.offset=pos;
        inserted.track=l.track;
        inserted.disabled=l.disabled;
        inserted.folded=l.folded;
        inserted.mute=l.mute;
        inserted.solo=l.solo;
        Mix next;
        for (auto c:layers_) {
            if(c.track==l.track&&c.empty())continue;
            if (c.track==l.track) {
                const double delta=pos-c.offset;
                if (delta<=.00001) c.offset+=inserted.length();
                else if (delta<c.length()-.00001) {
                    auto tail=c;
                    if (c.reverse) { c.in=c.out-delta*c.tempo; tail.out=c.in; }
                    else { c.out=c.in+delta*c.tempo; tail.in=c.out; }
                    c.fadeOutSec=tail.fadeInSec=0;
                    c.fadeInSec=std::min(c.fadeInSec,c.length());
                    tail.fadeOutSec=std::min(tail.fadeOutSec,tail.length());
                    tail.offset=pos+inserted.length();
                    next.push_back(std::move(tail));
                }
            }
            next.push_back(std::move(c));
        }
        next.push_back(std::move(inserted));
        if (next.size()>512 || std::any_of(next.begin(),next.end(),[](const auto& c){return c.offset>86400.;})) {
            pane_.status(L"클립 수 또는 타임라인 길이 제한을 초과합니다.");
            return;
        }
        remember_mix();
        layers_=std::move(next);
        return refresh_layers(layers_.size()-1);
    }

    if (id==undoAudio || id==redoAudio) {
        auto& from=id==undoAudio?mixUndo_:mixRedo_;
        auto& to=id==undoAudio?mixRedo_:mixUndo_;
        if (from.empty()) return;
        to.push_back(std::move(layers_));
        layers_=std::move(from.back());
        from.pop_back();
    } else if (id==removeLayer || id==removeClip || id==deleteAudio||id==rippleDelete) {
        if (id==removeLayer && track_count()==1) return;
        remember_mix();
        if (id==removeLayer) std::erase_if(layers_,[&](const auto& c){return c.track==l.track;});
        else layers_.erase(layers_.begin()+index);
        if(id==rippleDelete){
            // Collapse only the part of the deleted interval not occupied by other clips.
            double start=l.offset,end=l.offset+l.length();
            for(const auto& other:layers_)if(other.track==l.track){
                if(other.offset<=l.offset)start=std::max(start,other.offset+other.length());
                else end=std::min(end,other.offset);
            }
            if(end>start)for(auto& other:layers_)if(other.track==l.track&&other.offset>=end)
                other.offset-=end-start;
        }
        if(id==removeLayer){
            for(auto& c:layers_)if(c.track>l.track)--c.track;
        }else if(std::none_of(layers_.begin(),layers_.end(),[&](const auto& c){return c.track==l.track;})){
            Layer empty;empty.track=l.track;empty.folded=l.folded;empty.disabled=l.disabled;
            layers_.insert(layers_.begin()+index,empty);
        }
    } else if (id==cloneLayer) {
        const auto next=track_count();
        if (next>=8) return;
        Mix copies;
        for (auto c:layers_) if (c.track==l.track) {
            c.track=next;
            copies.push_back(std::move(c));
        }
        if (copies.size()+layers_.size()>512) { pane_.status(L"클립 수 제한을 초과합니다."); return; }
        remember_mix();
        layers_.insert(layers_.end(),copies.begin(),copies.end());
        return refresh_layers(layers_.size()-1);
    } else if (id==cloneClip) {
        return append_clip(l,int(l.track));
    } else if (id==toggleTrack) {
        remember_mix();
        for(auto& c:layers_)if(c.track==l.track)c.disabled=!l.disabled;
    } else if (id==muteLayer || id==soloLayer) {
        remember_mix();
        const bool enable=id==muteLayer?!l.mute:!l.solo;
        for (auto& c:layers_) if (c.track==l.track) {
            if (id==muteLayer) { c.mute=enable; if (c.mute) c.solo=false; }
            else { c.solo=enable; if (c.solo) c.mute=false; }
        }
    } else {
        if (id==moveLayer) l.offset=std::min(86400.,pane_.offset());
        else if(id==trimRange){
            if(!pane_.selected()||!trim_clip(l,std::max(l.offset,pane_.begin()),std::min(l.offset+l.length(),pane_.end())))return;
        }else if(id==trimEdge||id==trimBefore||id==trimAfter){
            const double from=id==trimEdge?pane_.offset():id==trimBefore?live_.position():l.offset;
            const double to=id==trimEdge?pane_.drag_end():id==trimAfter?live_.position():l.offset+l.length();
            if(!trim_clip(l,from,to))return;
        }else if(id==reverseClip)l.reverse=!l.reverse;
        else if(id==quickFade||id==clearFades){
            if(!l.pcm)return;
            l.fadeInSec=l.fadeOutSec=id==quickFade?std::min(.5,l.length()/2):0.;
        }
        else if (id==editLayer||id==visualEdit) {
            if(id==visualEdit){
                if(!l.picture)return;
                if(!live_.active()&&(live_.position()<l.offset||live_.position()>=l.offset+l.length()))
                    seek(l.offset+std::min(.5,l.length()/2));
            }
            auto listen=[&](const Layer& value,bool toggle) {
                if (mediaRevision_!=revision || !mixing_ || index>=layers_.size()) return;
                auto edited=layers_;
                edited[index]=value;
                media::order_tracks(edited);
                monitor_=std::move(edited);
                sceneDirty_=true;
                if(id!=visualEdit)live_.update(monitor_);
                sync_picture(!live_.active());
                if (toggle) {
                    if (!live_.active()) live_.seek(value.offset);
                    toggle_play();
                }
            };
            const bool accepted=id==visualEdit?change_visual(window_,instance_,theme_,l,listen):
                change_layer(window_,instance_,theme_,l,EditMode::layer,listen);
            if(!accepted||revision!=mediaRevision_||!mixing_||index>=layers_.size()){
                sceneDirty_=true;
                monitor_.clear();
                live_.update(layers_);
                sync_picture(!live_.active());
                return;
            }
        } else return;
        remember_mix();
        layers_[index]=std::move(l);
    }
    refresh_layers(index,{},id==trimEdge||id==toggleTrack||id==muteLayer||id==soloLayer);
}

void Player::audio_command_menu(UINT id) {
    using namespace fw3::media;
    const auto action = static_cast<AudioAction>(id);
    if (action == audioMenu) return audio_command_menu(panel);
    if((action==waveform||action==spectrum)&&contains_video())return;
    if (action==panel && !ready_ && !audioVisible_) {
        if(!startPending_)browse(FileSelection::media);
        if(!ready_){editWhenReady_=startPending_;return;}
    }
    if(audioVisible_&&action!=graphSeek)PostMessageW(window_,refreshTools,0,0);
    if (action == library || action == lastLibrary) return music_folder(action == lastLibrary);
    if (action == shuffleList && playlistIndex_ < playlist_.size()) {
        close_playlist_for_update(playlistDialog_);
        std::shuffle(playlist_.begin()+playlistIndex_+1,playlist_.end(),std::mt19937(std::random_device{}()));
        ++playlistRevision_;
        return;
    }
    if (action == stopRecord) {
        recorder_.stop();
        return;
    }
    if (action == recordMic || action == recordSystem) {
        if (recorder_.active()) return;
        const auto path = unique_audio(L"Recordings",L"wav");
        if (path.empty()) return;
        recorder_.start(window_,action == recordSystem,path);
        caption(nullptr);
        return;
    }
    if (action == panel && audioVisible_ && !writing_) {
        leave_mix();
        audioVisible_ = false;
        bar_.show(!videoMessage_&&!fullScreen_);
        ui::set_tool_button_active(bar_.controls().audio,false);
        SetFocus(bar_.controls().audio);
        audioWorker_.cancel();
        pane_.reset(0,0,false,0,{});

        layout();
        return;
    }
    if (action == replayGain || (action >= eqFlat && action <= eqTreble)) {
        if (action == replayGain) gain_ = !gain_;
        else equalizer_ = action;
        if(ready_)apply_sound();
        ui::write_setting(title,L"ReplayGain",gain_);
        ui::write_setting(title,L"Equalizer",equalizer_);
        return;
    }
    if (!ready_) return;
    if(action==graphSeek){
        if(mixing_&&pane_.scrubbing())return seek(pane_.scrub_time());
        const auto at=pane_.begin();
        const bool cue=mixing_?!live_.active():(clickOrigin_.has_value()||!playing_);
        seek(at);
        if(cue&&mixing_&&at<media::mix_duration(layers_)){
            live_.start(window_,audioOutput_&&audioOutput_->available()?audioOutput_->id:L"",true);
        }else if(cue&&!mixing_&&at<duration_){
            clickOrigin_=at;
            auditionEnd_=std::min(at+.2,duration_);
            if(SetTimer(window_,auditionTimer,15,nullptr))mpv_.set("pause","no");
            else {auditionEnd_.reset();clickOrigin_.reset();}
        }
        return;
    }
    if (writing_) {
        if (mixing_ && action==moveLayer) refresh_layers(pane_.lane(),L"처리 중입니다.");
        return;
    }

    if (!audioVisible_) {
        if (!pane_.window && !pane_.create(window_,ui_,{waveform,spectrum,audition,audioMenu,exportAudio,panel,graphSeek,tracksView,moveLayer,editLayer,addLayer,trackContext,refreshTools,addClip,exportTrack,muteLayer,soloLayer,editPrevious,editNext,loadSession,saveSession,splitClip,toggleTrack,cloneLayer,removeLayer,cutAudio,copyAudio,pasteAudio,cloneClip,removeClip,exportVideo,exportAudio,newMix,undoAudio,redoAudio,trackMore,exportOptions,trimEdge,foldTrack,addTitle})) return;
        if (fullScreen_) toggle_fullscreen();
        audioVisible_ = true;
        bar_.clear_hover();
        bar_.show(false);
        ui::set_tool_button_active(bar_.controls().audio,true);

        layout();
        if (action == spectrum || action == waveform) frequency_ = action == spectrum;
        if (action==panel) return layer_command(tracksView);
        if (action!=tracksView && action!=loadSession) analyze();
        if (action == spectrum || action == waveform) return;
    }
    if (action==tracksView || action==loadSession) return layer_command(id);
    if (mixing_) {
        if (action==newMix) {
            if (MessageBoxW(window_,L"현재 트랙 배치와 편집 기록을 비우고 새 믹스를 시작할까요?",title,
                            MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES) return;
            return layer_command(newMix);
        }
        if (action==waveform || action==spectrum) {
            leave_mix();
            layout();
            frequency_=action==spectrum;
            return analyze();
        }
        return layer_command(action==audition ? previewMix : id);
    }
    const bool selected = pane_.selected();
    switch (action) {
    case panel: return;
    case waveform:
    case spectrum:
        frequency_ = action == spectrum;
        {
            const double a=pane_.begin(), b=pane_.end();
            analyze(pane_.start(),pane_.limit());
            pane_.select(a,b);
        }
        return;
    case zoom:
        if (selected) analyze(pane_.begin(),pane_.end());
        return;
    case zoomReset: return analyze();
    case selectAll: pane_.select(0,duration_); return;
    case audition:
        if (selected) {
            reset_loop();
            seek(pane_.begin());
            auditionEnd_ = pane_.end();
            mpv_.set("pause","no");
            SetTimer(window_,auditionTimer,15,nullptr);
        }
        return;
    case saveGraph: {
        const auto path = audio_destination(window_,true);
        if (path.empty()) return;
        if (_wcsicmp(path.extension().c_str(),L".png") || !save_graph(path,pane_.pixels()))
            MessageBoxW(window_,L"그래프를 저장할 수 없습니다.",title,MB_ICONWARNING);
        return;
    }
    case undoAudio:
    case redoAudio: {
        auto& from = action == undoAudio ? undo_ : redo_;
        auto& to = action == undoAudio ? redo_ : undo_;
        if (from.empty()) return;
        to.push_back({sourcePath_,sourceSubtitle_});
        auto item = std::move(from.back());
        from.pop_back();
        open_item(item.path.c_str(),item.subtitle.c_str(),nullptr,true);
        return;
    }
    default: break;
    }
    if ((action == copyAudio || action == cutAudio || action == cropAudio || action == deleteAudio) && !selected) return;
    AudioJob job;
    job.action = action;
    job.input = sourcePath_;
    job.stream = audio_stream();
    job.rate = static_cast<int>(mpv_.number("audio-params/samplerate",48000));
    job.duration = duration_;
    job.begin = selected ? pane_.begin() : 0;
    job.end = selected ? pane_.end() : duration_;
    if (action==preciseRange || action==insertSilence || action==adjustAudio) {
        Layer l;
        l.duration=duration_;
        l.in=action==insertSilence ? pane_.begin() : job.begin;
        l.out=action==insertSilence ? 1. : job.end;
        const auto mode=action==preciseRange?EditMode::range:action==insertSilence?EditMode::silence:EditMode::effects;
        const auto before=mediaRevision_;
        if (!change_layer(window_,instance_,theme_,l,mode) || before!=mediaRevision_) return;
        job.begin=l.in;
        job.end=l.out;
        if (action==preciseRange) {
            if (l.in<pane_.start() || l.out>pane_.limit()) analyze();
            pane_.select(l.in,l.out);
            pane_.status({});
            return;
        }
        if (action==insertSilence) { job.extraEnd=l.out; job.end=duration_; }
        else job.layers.push_back(l);
    }
    if ((action == deleteAudio || action == cutAudio) && job.begin<=0 && job.end>=duration_) {
        pane_.status(L"전체 구간을 지우려면 대신 무음 효과를 사용하세요.");
        return;
    }
    if (action == copyAudio) {
        clipboard_ = job;
        pane_.status(L"선택 구간을 복사했습니다.");
        return;
    }
    const auto revision = mediaRevision_;
    if (action == exportAudio) {
        job.output = audio_destination(window_,false);
        if (job.output.empty() || revision != mediaRevision_) return;
        const auto protectedSource = [&](const auto& item) {
            std::error_code error;
            return fs::equivalent(item.path,job.output,error);
        };
        if (std::any_of(undo_.begin(),undo_.end(),protectedSource) ||
            std::any_of(redo_.begin(),redo_.end(),protectedSource)) {
            MessageBoxW(window_,L"원본과 편집 기록을 보존하려면 새 이름으로 저장하세요.",title,MB_ICONWARNING);
            return;
        }
        job.replace = true;
    } else {
        if (action == pasteAudio) {
            if (!clipboard_) return;
            job.extra = clipboard_->input;
            job.extraStream = clipboard_->stream;
            job.extraBegin = clipboard_->begin;
            job.extraEnd = clipboard_->end;
            job.begin = pane_.begin();
            job.end = duration_;
        } else if (action == mixAudio) {
            Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
            if (FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))) ||
                FAILED(dialog->Show(window_))) return;
            Microsoft::WRL::ComPtr<IShellItem> item;
            PWSTR value{};
            if (FAILED(dialog->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&value))) return;
            job.extra = value;
            CoTaskMemFree(value);
            job.begin = pane_.begin();
        }
        job.output = unique_audio(L"Edits",L"flac");
    }
    if (revision != mediaRevision_ || job.output.empty()) return;
    if (action != exportAudio) {
        mpv_.set("pause","yes");
        auditionEnd_.reset();clickOrigin_.reset();
        KillTimer(window_,auditionTimer);
    }
    writing_ = true;
    writeRevision_ = mediaRevision_;
    pane_.status(action == exportAudio ? L"오디오 내보내는 중…" : L"편집본 만드는 중…");
    audioWorker_.start(window_,std::move(job));
}

void Player::audio_finished(WPARAM id) {
    auto result = audioWorker_.take(id);
    if (!result) return;
    const bool write = std::exchange(writing_,false);
    if(encoding_){
        KillTimer(window_,encodingTimer);
        if(encoding_->cancel&&!result->error.empty())result->error=L"인코딩을 취소했습니다.";
        encoding_.reset();
    }
    if (write && writeRevision_ != mediaRevision_) {
        if (!result->error.empty()) MessageBoxW(window_,result->error.c_str(),title,MB_ICONWARNING);
        analyze();
        return;
    }
    if (!result->error.empty()) {
        pane_.status(result->error);
        return;
    }
    const auto& job=result->job;
    if (job.action==media::saveSession) {
        projectFile_=job.output;
        pane_.status(L"작업 저장 완료 · "+projectFile_.filename().wstring());
        return;
    }
    if (job.action==media::loadSession) {
        if (!layers_.empty()) remember_mix();
        pane_.mark(-1);
        projectFile_=job.input;
        layers_=job.layers;
        live_.stop();
        live_.seek(0);
        mixing_=true;
        refresh_layers(0);
        return;
    }
    if (job.action==media::scanLayer) {
        if (job.replace) {
            pane_.mark(-1);
            projectFile_.clear();
            layers_.clear();
            mixUndo_.clear();
            mixRedo_.clear();
            live_.stop();
            live_.seek(0);
        }
        return append_clip(job.layers.front(),job.destination);
    }
    if (job.action==media::renderMix) {
        if(job.encoding.state){
            const auto device=job.encoding.state->device.load();
            constexpr const wchar_t* names[]={L"자동",L"NVENC",L"Quick Sync",L"CPU",L"영상 복사"};
            pane_.status(std::wstring(names[std::clamp(device,0,4)])+(job.encoding.state->gpuFrames?L" · Zero Copy 완료 · ":L" 완료 · ")+job.output.filename().wstring());
            return;
        }
        pane_.status((job.singleTrack?L"트랙 저장 완료 · ":L"믹스 저장 완료 · ")+job.output.filename().wstring());
        return;
    }
    if (job.action==media::cutAudio) clipboard_=job;
    if (!write) {
        pane_.display(std::move(result->pixels),media::graphWidth,media::graphHeight);
        progress();
    } else if (result->job.action == media::exportAudio) {
        pane_.status(L"저장 완료 · " + result->job.output.filename().wstring());
        if (pane_.pixels().empty()) analyze();
    } else {
        undo_.push_back({sourcePath_,sourceSubtitle_});
        redo_.clear();
        open_item(result->job.output.c_str(),nullptr,nullptr,true);
    }
}

void Player::apply_quality(){
    if(!mpv_)return;
    motion_.reset();
    const bool video=ready_&&hasVideo_&&!mpv_.flag("current-tracks/video/albumart");
    const auto gamma=video&&quality_.enabled()?mpv_.text("video-params/gamma"):L"";
    qualityHdr_=gamma==L"pq"||gamma==L"hlg";
    if(!qualityFilter_.apply(mpv_,video&&!qualityHdr_&&!comparing_?quality_:media::VideoQuality{}))
        caption(L"화질 개선을 적용하지 못해 기본 출력으로 전환했습니다");
}

void Player::quality_menu(HMENU menu) const {
    for(unsigned i=0;i<4;++i)AppendMenuW(menu,MF_STRING,scaleBase+i,media::scales[i]);
    AppendMenuW(menu,MF_STRING,scaleFsr,media::scales[4]);
    CheckMenuRadioItem(menu,scaleBase,scaleFsr,quality_.scale==4?scaleFsr:scaleBase+quality_.scale,MF_BYCOMMAND);
    if(auto flow=CreatePopupMenu()){
        for(unsigned i=0;i<4;i++)AppendMenuW(flow,MF_STRING,flowBase+i,flowNames[i]);
        CheckMenuRadioItem(flow,flowBase,flowBase+3,flowBase+flowMode_,MF_BYCOMMAND);
        if(!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(flow),L"보간 · 움직임 분석 해상도"))DestroyMenu(flow);
    }
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    if(auto noise=CreatePopupMenu()){
        for(unsigned i=0;i<4;++i)AppendMenuW(noise,MF_STRING,noiseBase+i,media::strengths[i]);
        CheckMenuRadioItem(noise,noiseBase,noiseBase+3,noiseBase+quality_.noise,MF_BYCOMMAND);
        const auto label=std::wstring(L"노이즈·잡티 제거  ·  ")+media::strengths[quality_.noise];
        if(!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(noise),label.c_str()))DestroyMenu(noise);
    }
    AppendMenuW(menu,MF_STRING|(quality_.deband?MF_CHECKED:0),toggleBand,L"색상 띠 제거 (디밴딩)");
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING|(comparing_?MF_CHECKED:0)|(quality_.enabled()?0:MF_GRAYED),compareQuality,L"원본과 비교\tJ");
    AppendMenuW(menu,MF_STRING|(quality_.enabled()?0:MF_GRAYED),resetQuality,L"모든 화질 개선 끄기");
}
void Player::quality_command(UINT id,HWND anchor){
    if(!ready_||!hasVideo_||mixing_)return;
    if(id==qualityPopup){
        auto menu=CreatePopupMenu();
        if(!menu)return;
        quality_menu(menu);
        RECT r{};GetWindowRect(anchor,&r);
        id=track_media_menu(menu,TPM_RIGHTBUTTON|TPM_BOTTOMALIGN,r.left,r.top,anchor);
        if(!id)return;
    }
    if(id>=flowBase&&id<flowBase+4){
        if(flowMode_==id-flowBase)return;
        flowMode_=id-flowBase;
        if(!backgroundTest_)ui::write_setting(title,L"MotionFlowMode",flowMode_);
        if(wantMotion_)update_motion();
        if(infoEnabled_)refresh_info();
        return;
    }
    if(id==compareQuality){
        if(!quality_.enabled())return;
        comparing_=!comparing_;
    }else{
        comparing_=false;
        if(id==resetQuality)quality_={};
        else if(id==toggleBand)quality_.deband=!quality_.deband;
        else if(id==scaleFsr)quality_.scale=4;
        else if(id>=noiseBase&&id<toggleBand)quality_.noise=id-noiseBase;
        else if(id>=scaleBase&&id<noiseBase)quality_.scale=id-scaleBase;
        else return;
    }
    apply_quality();
    if(!backgroundTest_&&id!=compareQuality&&!qualityFilter_.failed())
        ui::write_setting(title,L"VideoQuality",(quality_.scale==4?32u:quality_.scale)|(quality_.noise<<2)|(quality_.deband?16u:0u));
    if(audioVisible_)layout();
    if(infoEnabled_)refresh_info();
}

void Player::append_playback_menu(HMENU menu) {
    const auto add_group = [&](const wchar_t* label, auto populate) {
        const HMENU group = CreatePopupMenu();
        if (!group) return;
        populate(group);
        if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(group), label)) DestroyMenu(group);
    };
    append_rate_menu(menu);
    if(ready_&&hasVideo_&&!mixing_)add_group(L"화질 개선",[&](HMENU group){quality_menu(group);});
    AppendMenuW(menu,MF_STRING|(wantMotion_?MF_CHECKED:0),toggleMotion,L"NVIDIA 프레임 보간 (SDR · 화면 주사율에 맞춤)");
    if (ready_ && mpv_) {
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
    AppendMenuW(menu, MF_STRING | (infoEnabled_?MF_CHECKED:0), showInfo, L"재생 정보 표시\tTab");
}

void Player::video_menu(LPARAM location) {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu,MF_STRING|(audioVisible_?MF_CHECKED:0),media::audioMenu,L"편집하기\tF7");
    AppendMenuW(menu, MF_STRING, openFile, L"열기…\tCtrl+O");
    if (mpv_) {
        AppendMenuW(menu, MF_STRING | (ready_ && !startPending_ ? 0 : MF_GRAYED),
                    playPause, playing_ ? L"일시 정지\tSpace" : L"재생\tSpace");
    }
    AppendMenuW(menu, MF_STRING, fullscreen, fullScreen_ ? L"전체 화면 종료\tF" : L"전체 화면\tF");
    if (mpv_) {
        if (!sourcePath_.empty()) AppendMenuW(menu, MF_STRING, revealMediaFile, L"파일 위치 열기");
        if (fullScreen_)
            AppendMenuW(menu, MF_STRING, showFullscreenToolbar, L"재생 막대로 이동\tCtrl+Tab");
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
    AppendMenuW(menu,MF_STRING|(audioVisible_?MF_CHECKED:0),media::audioMenu,L"편집하기\tF7");
    if(const HMENU effects=CreatePopupMenu()){
        AppendMenuW(effects,MF_STRING|(gain_?MF_CHECKED:0),media::replayGain,L"ReplayGain 트랙 음량 보정");
        AppendMenuW(effects,MF_SEPARATOR,0,nullptr);
        AppendMenuW(effects,MF_STRING,media::eqFlat,L"이퀄라이저 기본");
        AppendMenuW(effects,MF_STRING,media::eqBass,L"저음 강화");
        AppendMenuW(effects,MF_STRING,media::eqVoice,L"목소리 강조");
        AppendMenuW(effects,MF_STRING,media::eqTreble,L"고음 강화");
        CheckMenuRadioItem(effects,media::eqFlat,media::eqTreble,equalizer_,MF_BYCOMMAND);
        if(!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(effects),L"음향 효과"))DestroyMenu(effects);
    }
    if(const HMENU music=CreatePopupMenu()){
        AppendMenuW(music,MF_STRING,media::library,L"음악 폴더 열기…\tCtrl+Shift+L");
        AppendMenuW(music,MF_STRING,media::lastLibrary,L"최근 음악 폴더 다시 읽기");
        AppendMenuW(music,MF_STRING|(playlist_.size()>1?0:MF_GRAYED),media::shuffleList,L"현재 곡 다음부터 섞기");
        AppendMenuW(music,MF_SEPARATOR,0,nullptr);
        if(recorder_.active())AppendMenuW(music,MF_STRING,media::stopRecord,L"녹음 중지 및 저장\tCtrl+Shift+R");
        else{
            AppendMenuW(music,MF_STRING,media::recordMic,L"마이크 녹음 시작\tCtrl+Shift+R");
            AppendMenuW(music,MF_STRING,media::recordSystem,L"시스템 소리 녹음 시작");
        }
        if(!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(music),L"음악 및 녹음"))DestroyMenu(music);
    }
    if (!mpv_) AppendMenuW(menu, MF_STRING, audioOutputSettings, L"오디오 출력 장치…");
    append_always_on_top_menu(menu);
    if (const HMENU themes = CreatePopupMenu()) {
        AppendMenuW(themes, MF_STRING, themeLight, L"밝은 테마");
        AppendMenuW(themes, MF_STRING, themeDark, L"어두운 테마");
        CheckMenuRadioItem(themes, themeLight, themeDark, theme_ == ui::Theme::dark ? themeDark : themeLight, MF_BYCOMMAND);
        if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(themes), L"테마")) DestroyMenu(themes);
    }
    append_playlist_menu(menu);
    if (mpv_) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        append_playback_menu(menu);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, showShortcuts, L"키보드 단축키\tF1");
    const HWND button = videoMessage_ ? home_.settings : bar_.controls().settings;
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
    if (mpv_ && !mpv_.set("audio-device", command == 1 ? "auto" : wasapi_device(outputs[command - 2].id))) {
        MessageBoxW(window_, L"선택한 오디오 장치로 전환할 수 없습니다.", title, MB_ICONWARNING);
        return;
    }
    if (command == 1) audioOutput_.reset();
    else audioOutput_ = std::move(outputs[command - 2]);
}

bool Player::can_step_frame() const {
    return ready_ && !activeSeek_ && !dragSeek_ && !playing_ && hasVideo_;
}

void Player::append_frame_menu(HMENU menu) {
    AppendMenuW(menu, MF_STRING | (can_step_frame() ? 0 : MF_GRAYED), nextFrame, L"다음 프레임\t.");
}

void Player::append_rate_menu(HMENU menu) {
    const HMENU rates = CreatePopupMenu();
    if (!rates) return;
    const bool available = ready_ && !startPending_;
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
        const UINT state = available ? 0 : MF_GRAYED;
        AppendMenuW(menu, MF_STRING | state, command, label);
        if (rate == playbackRate_) selected = command;
    }
    CheckMenuRadioItem(menu, playbackRateBase, playbackRateBase + playbackRateCount - 1, selected, MF_BYCOMMAND);
}

void Player::transport_menu() {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    append_rate_commands(menu, ready_ && !startPending_);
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
    if (ready_ && !startPending_ && rate != playbackRate_ && mpv_.set("speed", std::to_string(rate))) {
        playbackRate_ = rate;
        live_.speed(rate);
        if(mixing_)sync_picture(true);
        else update_motion();
        if(audioVisible_)layout();
    }
    return true;
}

void Player::append_audio_tracks(HMENU menu) {
    if (!ready_) return;
    const auto tracks = mpv_.tracks("audio");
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
    const auto tracks = mpv_.tracks("audio");
    const auto index = command - audioTrackBase;
    if (index < tracks.size() && mpv_.set("aid", std::to_string(tracks[index].id))) analyze();
    return true;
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
    if (!saveResumePosition_ || !ready_ || mpv_.flag("seeking") || sourcePath_.empty()) return;
    const bool ended = mpv_.flag("eof-reached");
    const double seconds = ended ? 0 : mpv_.number("time-pos");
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
    if (!ready_ || startPending_) return;
    const double seconds = saved_position();
    if (seconds < 1 || seconds >= duration_) return;
    seek(seconds);
    mpv_.set("pause", "no");
}

std::span<const media::Chapter> Player::available_chapters() const {
    const auto limit = std::lower_bound(chapters_.begin(), chapters_.end(), duration_ * 1000,
        [](const media::Chapter& chapter, double end) { return static_cast<double>(chapter.startMs) < end; });
    return {chapters_.begin(), limit};
}

size_t Player::next_chapter_index(std::span<const media::Chapter> chapters) const {
    const double position = activeSeek_ ? *activeSeek_ : mpv_.number("time-pos");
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
    const auto revision = mediaRevision_;
    const auto next = next_chapter_index(chapters);
    // A playlist can open the next file while its owner is in the modal loop.
    const std::vector<media::Chapter> snapshot(chapters.begin(), chapters.end());
    ChapterDialog dialog{ui::DialogAppearance(theme_), snapshot, next ? next - 1 : 0};
    const auto row = DialogBoxParamW(instance_, L"MEDIA_CHAPTERS", window_, chapter_dialog,
                                    reinterpret_cast<LPARAM>(&dialog));
    if (row > 0 && static_cast<size_t>(row) <= snapshot.size() && mediaRevision_ == revision)
        seek(static_cast<double>(snapshot[static_cast<size_t>(row - 1)].startMs) / 1000);
}

bool Player::chapter_command(UINT command) {
    const bool relative = command == previousChapter || command == nextChapter;
    if (!relative && command < chapterBase) return false;
    if (!ready_ || startPending_) return relative;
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
        const double current = mpv_.number("time-pos");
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
    if (can_step_frame()) mpv_.command({"frame-step"});
}

static std::wstring info_number(double value,int digits,const wchar_t* suffix) {
    if (!std::isfinite(value)) return {};
    wchar_t buf[80]{};
    swprintf_s(buf,L"%.*f%ls",digits,value,suffix);
    return buf;
}

static std::wstring info_join(std::initializer_list<std::wstring> parts) {
    std::wstring value;
    for (const auto& part:parts) if (!part.empty() && part!=L"unknown" && part!=L"unavailable") {
        if (!value.empty()) value+=L"  ·  ";
        value+=part;
    }
    return value;
}

void Player::toggle_info() {
    if (infoEnabled_) {
        KillTimer(window_,infoTimer);
        infoEnabled_=false;
        statisticsMeasurement_.reset();
        mpv_.monitor_clock(false);
        preview_.monitor_clock(false);
        infoOverlay_.hide();
    } else if (ready_) {
        infoEnabled_=true;
        refresh_info();
        if (infoEnabled_) SetTimer(window_,infoTimer,500,nullptr);
    }
}

void Player::refresh_info(bool measure) {
    if (!infoEnabled_ || minimized_) return;
    if (!ready_ || startPending_ || videoMessage_) {
        infoOverlay_.hide();
        return;
    }
    ui::MediaInfo info;
    const auto add=[&](const wchar_t* label,std::wstring value) {
        if (!value.empty()) info.rows.emplace_back(label,std::move(value));
    };
    const auto bitrate=[](double n) {
        return n<=0 ? std::wstring{} : n>=1000000 ? info_number(n/1000000.,2,L" Mbps") : info_number(n/1000.,0,L" kbps");
    };
    const auto clock=[](double s) {
        wchar_t buf[24]{};
        ui::format_media_time(buf,s);
        return std::wstring(buf);
    };
    const auto& clips=monitor_.empty()?layers_:monitor_;
    const double pos=mixing_?live_.position():mpv_.number("time-pos");
    const double duration=mixing_?media::mix_duration(clips):duration_;
    const auto* picture=mixing_?media::picture_at(clips,pos):nullptr;
    auto& engine=mixing_?preview_:mpv_;
    const bool video=mixing_ ? picture && previewLoaded_ && preview_ :
        hasVideo_ && !mpv_.flag("current-tracks/video/albumart");
    if(mixing_||!video)statisticsMeasurement_.reset();
    mpv_.monitor_clock(video && !mixing_);
    preview_.monitor_clock(video && mixing_);
    info.title=mixing_ ? (picture?(picture->titleOnly?picture->visual.text:picture->file.filename().wstring()):L"멀티트랙 믹스") : name_;
    info.clock=clock(pos)+L"  /  "+(duration>0?clock(duration):L"—");
    info.progress=duration>0?pos/duration:0;
    info.state=info_join({mixing_?L"편집":video?L"영상":L"음악",playing_?L"재생 중":L"일시 정지",
        std::to_wstring(volume_.active)+L"%"});
    if (mixing_) {
        add(L"타임라인",std::to_wstring(track_count())+L" 트랙  ·  "+std::to_wstring(std::count_if(clips.begin(),clips.end(),[](const auto& c){return !c.empty();}))+L" 클립");
        add(L"믹스 출력",L"48 kHz  ·  스테레오  ·  WASAPI");
        if (picture) add(L"원본 시각",info_join({clock(media::source_time(*picture,pos)),
            info_number(picture->tempo,2,L"×"),picture->reverse?L"역방향":L""}));
    } else {
        const auto tag=[&](const char* key) {
            auto str=mpv_.text(key);
            if (str.size()>512) str.resize(512);
            std::replace(str.begin(),str.end(),L'\n',L' ');
            std::replace(str.begin(),str.end(),L'\r',L' ');
            return str;
        };
        const auto titleTag=tag("metadata/by-key/title");
        if (!titleTag.empty() && titleTag!=name_) add(video?L"제목":L"곡명",titleTag);
        add(L"아티스트",tag("metadata/by-key/artist"));
        add(L"앨범",info_join({tag("metadata/by-key/album"),tag("metadata/by-key/track")}));
        add(L"발매 · 장르",info_join({tag("metadata/by-key/date"),tag("metadata/by-key/genre")}));
        const double bytes=mpv_.number("file-size");
        auto format=mpv_.text("file-format");
        if (format.find(L',')!=format.npos) {
            auto ext=std::filesystem::path(name_).extension().wstring();
            if (ext.size()>1) {
                ext.erase(0,1);
                CharLowerBuffW(ext.data(),static_cast<DWORD>(ext.size()));
                if ((L","+format+L",").find(L","+ext+L",")!=std::wstring::npos) {
                    CharUpperBuffW(ext.data(),static_cast<DWORD>(ext.size()));
                    format=ext;
                }
            }
        }
        add(L"파일",info_join({format,bytes>=1e9?info_number(bytes/1e9,2,L" GB"):
            bytes>0?info_number(bytes/1e6,2,L" MB"):L"",duration>0?bitrate(bytes*8/duration):L""}));
    }
    if (video) {
        const double fps=engine.number("container-fps");
        const auto w=engine.text("width"), h=engine.text("height");
        add(L"영상",info_join({w.empty()||h.empty()?L"":w+L" × "+h,
            fps>0?info_number(fps,3,L" fps"):L"",engine.text("video-format")}));
        add(L"디코딩",info_join({engine.text("hwdec-current"),engine.text("video-params/pixelformat"),
            bitrate(engine.number("video-bitrate"))}));
        const auto count=[&](const char* key) {
            const auto n=engine.count(key);
            return n?std::to_wstring(*n):L"—";
        };
        const FrameSample sample{GetTickCount64(),engine.count("estimated-frame-number"),
            engine.count("frame-drop-count"),engine.count("decoder-frame-drop-count")};
        const auto label=[](std::optional<ULONG> n){return n?std::to_wstring(*n):std::wstring(L"—");};
        add(L"누락 프레임",L"출력 "+label(sample.dropped)+L"  ·  디코더 "+label(sample.decoder));
        if(!mixing_&&quality_.enabled()){
            add(L"화질 개선",qualityHdr_?L"HDR · 기본 출력":comparing_?L"원본 비교 중 (J)":qualityFilter_.description());
            if(!qualityHdr_&&!comparing_&&!qualityFilter_.failed()&&quality_.scale>=2){
                const auto passes=engine.text("vo-passes");
                if(!passes.empty()&&passes.find(L"\"desc\"")!=passes.npos){
                    if(quality_.scale==4){
                        const bool active=passes.find(L"EASU -")!=passes.npos&&passes.find(L"RCAS -")!=passes.npos;
                        add(L"FSR",active?L"EASU + RCAS":L"대기 · 현재 배율 또는 영상 형식");
                    }else{
                        const bool anime=quality_.scale==2;
                        const bool doubled=passes.find(anime?L"Upscale-CNN-x2":L"CuNNy-fast-SOFT")!=passes.npos;
                        add(L"2배 확대",doubled?(anime?L"Anime4K · RGB":L"CuNNy · 밝기 채널"):L"대기 · 현재 배율 또는 영상 형식");
                    }
                }
            }
        }
        if(wantMotion_&&!mixing_){
            if(motion_.active()){
                const auto size=motion_.analysisSize.load();
                add(L"움직임 분석",std::to_wstring(LOWORD(size))+L" × "+std::to_wstring(HIWORD(size))+
                    (motion_.costActive.load()?L" · 양방향 신뢰도":L" · 왕복 검증"));
                if(const auto n=motion_.protectedPairs.load())
                    add(L"보간 보호",std::to_wstring(n)+L"개 프레임 쌍 · 영역별 보정");
                const auto hints=motion_.hintPairs.load();
                if(hints)add(L"Temporal Hints",std::to_wstring(hints)+L"개 프레임 쌍에 적용");
                const auto output=motion_.fps10.load();
                auto source=info_number(fps,3,L"");
                if(playbackRate_!=1)source+=L" × "+info_number(playbackRate_,2,L"");
                const auto result=!playing_?std::wstring(L"일시 정지"):
                    output?info_number(output/10.,1,L" fps"):std::wstring(L"측정 중");
                add(L"원본 → 보간",source+L" → "+result);
                add(L"NVIDIA 보간",L"GPU "+info_number(motion_.gpuUs.load()/1000.,2,L" ms")+
                    L"  ·  중간 시점 출력 "+std::to_wstring(motion_.generated.load())+L"  ·  지연 "+std::to_wstring(motion_.missed.load()));
            }else add(L"NVIDIA 보간",motionError_?L"사용 불가 · 원본 출력":motionStatus_);
        }
        info.canMeasure=!mixing_&&(sample.rendered||sample.dropped||sample.decoder||statisticsMeasurement_);
        if(measure&&info.canMeasure){
            if(statisticsMeasurement_&&!statisticsMeasurement_->last)statisticsMeasurement_->last=sample;
            else statisticsMeasurement_=FrameMeasurement{sample,std::nullopt};
        }
        if(statisticsMeasurement_){
            const auto& span=*statisticsMeasurement_;
            info.measuring=!span.last;
            const auto& end=span.last?*span.last:sample;
            const auto diff=[&](auto field){
                const auto a=span.first.*field,b=end.*field;
                return a&&b&&*b>=*a?std::to_wstring(*b-*a):std::wstring(L"—");
            };
            add(info.measuring?L"측정 중":L"측정 완료",clock(double(end.time-span.first.time)/1000.)+
                L"  ·  프레임 차이 약 "+diff(&FrameSample::rendered));
            add(L"구간 누락",L"출력 "+diff(&FrameSample::dropped)+L"  ·  디코더 "+diff(&FrameSample::decoder));
        }
        const auto jitter=engine.clock_jitter_ms();
        const double vsync=engine.number("vsync-jitter",-1);
        const bool synced=engine.flag("display-sync-active");
        const auto vsyncText=vsync>=0?info_number(vsync*100,2,L"%"):L"—";
        add(L"지터",info_join({L"시계 "+(jitter?info_number(*jitter,2,L" ms"):std::wstring(L"—")),
            std::wstring(L"VSync ")+vsyncText}));
        add(L"출력 타이밍",synced ? L"지연 "+count("vo-delayed-frame-count")+L"  ·  시점 오류 "+count("mistimed-frame-count")
            : info_join({engine.text("video-sync"),fps>0?info_number(1000./fps,2,L" ms/프레임"):L""}));
        add(L"색상",info_join({engine.text("video-params/primaries"),engine.text("video-params/gamma"),
            engine.text("video-params/colorlevels")}));
        const double hz=engine.number("display-fps");
        const auto frame=label(sample.rendered);
        add(L"화면 출력",info_join({engine.text("current-vo"),hz>0?info_number(hz,2,L" Hz"):L"",
            frame==L"—"?L"":L"약 "+frame+L" 프레임"}));
        if (!mixing_ && mpv_.number("aid")>0) {
            const auto offset=mpv_.number("avsync",NAN);
            add(L"영상·음성 차",std::isfinite(offset)?info_number(offset*1000,1,L" ms"):L"—");
        }
    }
    if (!mixing_) {
        if(!video)add(L"영상",L"영상 트랙 없음");
        const auto sampleRate=mpv_.number("audio-params/samplerate");
        const auto codec=mpv_.text("audio-codec-name");
        if (sampleRate>0 || !codec.empty()) {
            const auto channels=mpv_.text("audio-params/channel-count");
            add(L"오디오",info_join({codec,sampleRate>0?info_number(sampleRate/1000.,sampleRate==std::floor(sampleRate/1000.)*1000?0:1,L" kHz"):L"",
                channels.empty()?L"":channels+L" ch",
                bitrate(mpv_.number("audio-bitrate"))}));
            add(L"음성 트랙",info_join({mpv_.text("current-tracks/audio/title"),mpv_.text("current-tracks/audio/lang"),
                mpv_.text("audio-params/format"),mpv_.text("current-ao")}));
        }
        else add(L"오디오",L"오디오 트랙 없음");
        if (mpv_.number("sid")>0) add(L"자막",info_join({mpv_.text("current-tracks/sub/codec"),
            mpv_.text("current-tracks/sub/lang"),mpv_.flag("sub-visibility")?L"표시":L"숨김",
            info_number(mpv_.number("sub-delay")*1000,0,L" ms")}));
        add(L"챕터",mpv_.text("chapter-metadata/by-key/title"));
    }
    add(L"재생",info_join({duration>0?clock(std::max(0.,duration-pos))+L" 남음":L"",
        mixing_?L"":info_number(mpv_.number("speed",1),2,L"×"),playlist_.empty()?L"":
        L"목록 "+std::to_wstring(playlistIndex_+1)+L" / "+std::to_wstring(playlist_.size())}));
    if (mixing_ || mpv_.number("audio-params/samplerate")>0)
        add(L"출력 장치",audioOutput_&&!audioOutput_->name.empty()?audioOutput_->name:L"Windows 기본 장치");
    if (!infoOverlay_.show(video_,ui_,std::move(info))) toggle_info();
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
        return true;
    }
    if (command != markLoopStart && command != markLoopEnd) return false;
    if (!ready_ || duration_ <= 0 || activeSeek_ || dragSeek_) return true;
    const double position = mpv_.number("time-pos");
    if (!std::isfinite(position)) return true;
    if (command == markLoopStart) {
        reset_loop();
        loopStart_ = position;
        bar_.set_loop_marks(loopStart_, loopEnd_, duration_);
    } else if (loopStart_ && position > *loopStart_) {
        loopEnd_ = position;
        bar_.set_loop_marks(loopStart_, loopEnd_, duration_);
        mpv_.set("ab-loop-a", std::to_string(*loopStart_));
        mpv_.set("ab-loop-b", std::to_string(*loopEnd_));
        seek(*loopStart_);
    }
    return true;
}

void Player::reset_loop() {
    if (loopEnd_) {
        mpv_.set("ab-loop-a", "no");
        mpv_.set("ab-loop-b", "no");
    }
    loopStart_.reset();
    loopEnd_.reset();
    bar_.set_loop_marks({}, {}, duration_);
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
    live_.volume(level);
    if (mpv_) mpv_.set("volume", std::to_string(level));
}

void Player::toggle_mute() {
    change_volume(volume_.active > 0 ? 0 : static_cast<int>(volume_.lastAudible));
}

void Player::toggle_play(bool points) {
    if(waitingQuality_){
        finish_quality_start(false);
        set_playing(false);
        return;
    }
    if(clickOrigin_){
        clickOrigin_.reset();auditionEnd_.reset();KillTimer(window_,auditionTimer);
        mpv_.set("pause","no");return;
    }
    if (mixing_ && ready_) {
        if (live_.active()) live_.stop();
        else {
            const bool marked=points&&pane_.marked();
            live_.start(window_,audioOutput_ && audioOutput_->available()?audioOutput_->id:L"",false,
                marked?pane_.point(0):-1,marked?pane_.point(1):-1);
            if(marked)sync_picture(true);
        }
        set_playing(live_.active());
        progress();
        return;
    }
    videoClickWasPaused_.reset();
    finish_drag_seek();
    if (!ready_) return;
    if (mpv_.flag("eof-reached")) {
        seek(0);
        mpv_.set("pause", "no");
    } else mpv_.command({"cycle", "pause"});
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
        bar_.show(!videoMessage_&&!audioVisible_);
    }
    bar_.set_fullscreen(fullScreen_);
    layout();
    set_playing(playing_);
    progress();
}

bool Player::show_fullscreen_toolbar(FullscreenToolbar mode) {
    if (!fullScreen_ || videoMessage_ || audioVisible_) return false;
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
    if (playing_ && (mixing_ || (!minimized_ && (!fullScreen_ || fullscreenToolbar_ != FullscreenToolbar::hidden))))
        SetTimer(window_, progressTimer, mixing_?(sceneWindow_?15:33):200, nullptr);
    else KillTimer(window_, progressTimer);
}

void Player::set_playing(bool playing) {
    playing_ = playing;
    update_progress_timer();
    bar_.set_playing(playing);
}

void Player::progress() {
    if (mixing_) sync_picture();
    if (minimized_ || (fullScreen_ && fullscreenToolbar_ == FullscreenToolbar::hidden) ||
        !ready_ || !mpv_) return;
    const auto slider = SendMessageW(bar_.controls().timeline, TBM_GETPOS, 0, 0);
    if (mixing_) {
        const auto t=live_.position(), length=media::mix_duration(layers_);
        const auto step=length>0 ? int(std::clamp(t/length,0.,1.)*seekSteps) : 0;
        if (slider!=step) SendMessageW(bar_.controls().timeline,TBM_SETPOS,TRUE,step);
        bar_.set_times(t,length);
        pane_.set_position(t);
        return;
    }
    const double position = dragSeek_ ? dragSeek_->target :
        activeSeek_ ? *activeSeek_ : mpv_.number("time-pos");
    if (!std::isfinite(position)) return;
    if (!dragSeek_ && duration_ > 0) {
        const auto step = static_cast<int>(std::clamp(position / duration_, 0.0, 1.0) * seekSteps);
        if (step != slider) SendMessageW(bar_.controls().timeline, TBM_SETPOS, TRUE, step);
    }
    bar_.set_times(position, duration_);
    if (audioVisible_) pane_.set_position(position);
}

bool Player::can_jump_to_time() const {
    return ready_ && !startPending_ && duration_ > 0 && mpv_;
}

void Player::jump_to_time() {
    if (!can_jump_to_time()) return;
    const auto revision = mediaRevision_;
    const HWND clock = bar_.controls().time;
    const bool restoreClockFocus = GetFocus() == clock;
    const auto toolbarMode = fullscreenToolbar_;
    if (const auto target = media::choose_seek_time(window_, instance_, theme_, mixing_?live_.position():mpv_.number("time-pos"), mixing_?media::mix_duration(layers_):duration_);
        target && mediaRevision_ == revision) seek(*target);
    if (restoreClockFocus && GetForegroundWindow() == window_ && IsWindowEnabled(clock)) {
        if (fullScreen_ && toolbarMode != FullscreenToolbar::hidden) show_fullscreen_toolbar(toolbarMode);
        if (IsWindowVisible(clock)) SetFocus(clock);
    }
}

void Player::seek(double to, bool approximate) {
    forwardSeek_.reset();
    if (mixing_) {
        live_.seek(std::clamp(to,0.,media::mix_duration(layers_)));
        sync_picture(true);
        progress();
        return;
    }
    if (!can_jump_to_time()) return;
    if (auditionEnd_) {
        auditionEnd_.reset();clickOrigin_.reset();
        KillTimer(window_,auditionTimer);
    }
    const double target = std::clamp(to, 0.0, std::max(0.0, duration_ - 0.001));
    const bool restart = !dragSeek_ && mpv_.flag("eof-reached");
    motion_.reset();
    if (!mpv_.command({"seek", std::to_string(target), approximate ? "absolute+keyframes" : "absolute+exact"})) return;
    activeSeek_ = target;
    if (restart) mpv_.set("pause", "no");
    progress();
}

void Player::seek_relative(double delta, bool exact) {
    if (mixing_) return seek(live_.position()+delta);
    if (!can_jump_to_time()) return;
    const auto current=activeSeek_ ? *activeSeek_ : mpv_.number("time-pos");
    const auto target=std::clamp(current+delta,0.,std::max(0.,duration_-.001));
    if (exact || dragSeek_) return seek(target);
    if (auditionEnd_) {
        auditionEnd_.reset();clickOrigin_.reset();
        KillTimer(window_,auditionTimer);
    }
    // Preserve the sign for mpv's relative seek queue and forward keyframe selection.
    // No additional absolute seek on release: resume from the displayed frame.
    const bool restart=delta<0 && mpv_.flag("eof-reached");
    motion_.reset();
    if (!mpv_.command({"seek",std::to_string(delta),"relative"})) return;
    if (delta>0) {
        const auto from=forwardSeek_ ? forwardSeek_->from : current;
        forwardSeek_=ForwardSeek{from,target};
    } else forwardSeek_.reset();
    activeSeek_=target;
    if (restart) mpv_.set("pause","no");
    progress();
}

void Player::scrub(unsigned action) {
    if (!can_jump_to_time() || (action == TB_ENDTRACK && !dragSeek_)) return;
    const auto step = static_cast<double>(SendMessageW(bar_.controls().timeline, TBM_GETPOS, 0, 0));
    if (mixing_) return seek(media::mix_duration(layers_)*step/seekSteps);
    const auto target = duration_ * step / seekSteps;
    if (action == TB_THUMBTRACK) {
        if (!dragSeek_) {
            finish_quality_start(false);
            dragSeek_ = DragSeek{target, playing_};
            mpv_.set("pause", "yes");
        }
        dragSeek_->target = target;
        seek(target, true);
    } else if (dragSeek_) {
        dragSeek_->target = target;
        finish_drag_seek();
    } else seek(target);
}

void Player::finish_drag_seek() {
    if (!dragSeek_) return;
    const auto drag = *dragSeek_;
    seek(drag.target);
    dragSeek_.reset();
    if (drag.resume) mpv_.set("pause", "no");
}

void Player::set_video_message(const wchar_t* message) {
    if (videoMessage_ == message) return;
    videoMessage_ = message;
    SetWindowTextW(video_, message ? message : L"영상");
    update_open_prompt();
    layout();
    InvalidateRect(video_, nullptr, FALSE);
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
    if(objectDrag_.index!=SIZE_MAX&&message.message==WM_KEYDOWN){
        if(message.wParam==VK_ESCAPE)finish_object(false);
        return true;
    }
    if(audioVisible_&&!mixing_&&message.message==WM_LBUTTONUP&&message.hwnd==pane_.window)
        PostMessageW(window_,refreshTools,0,0);
    if (message.message == WM_MOUSELEAVE && message.hwnd == fullscreenPointerWindow_) {
        fullscreenPointerWindow_ = nullptr;
        schedule_fullscreen_toolbar_check();
    } else if (message.message == WM_LBUTTONUP && fullscreenToolbar_ == FullscreenToolbar::pointer &&
               GetAncestor(message.hwnd, GA_ROOT) == window_) {
        schedule_fullscreen_toolbar_check();
    }
    if (message.message != WM_KEYDOWN && message.message != WM_KEYUP && message.message != WM_MOUSEWHEEL) return false;
    if (GetAncestor(message.hwnd, GA_ROOT) != window_) return false;
    if (message.message == WM_MOUSEWHEEL) {
        if (mixing_ && !fullScreen_ && pane_.wheel({GET_X_LPARAM(message.lParam),GET_Y_LPARAM(message.lParam)},
                GET_WHEEL_DELTA_WPARAM(message.wParam),(GET_KEYSTATE_WPARAM(message.wParam)&MK_SHIFT)==0)) return true;
        return handle_volume_wheel(message);
    }
    if (message.message == WM_KEYUP) return false;
    UINT audioId=0;
    const bool ctrl=GetKeyState(VK_CONTROL)<0;
    if(message.wParam==VK_ESCAPE&&encoding_){encoding_->cancel=true;pane_.status(L"인코딩 취소 중…");return true;}
    if (message.wParam==VK_F7) audioId=media::panel;
    else if (ctrl && GetKeyState(VK_SHIFT)<0) {
        if (message.wParam=='K'&&mixing_) audioId=media::splitAcross;
        if (message.wParam=='L') audioId=media::library;
        if (message.wParam=='R') audioId=recorder_.active()?media::stopRecord:media::recordMic;
    } else if (audioVisible_ && !fullScreen_) {
        if(message.wParam==VK_ESCAPE&&pane_.editing_clip()){ReleaseCapture();return true;}
        if (message.wParam==VK_DELETE) audioId=mixing_&&GetKeyState(VK_SHIFT)<0?media::rippleDelete:media::deleteAudio;
        else if (ctrl) switch(message.wParam) {
        case VK_OEM_PLUS: case VK_ADD: if (mixing_) audioId=media::zoomIn; break;
        case VK_OEM_MINUS: case VK_SUBTRACT: if (mixing_) audioId=media::zoomOut; break;
        case '0': if (mixing_) audioId=media::zoomReset; break;
        case 'E': if(mixing_)audioId=contains_video()?media::exportVideo:media::exportAudio;break;
        case 'D': if(mixing_)audioId=media::cloneClip;break;
        case 'K': if (mixing_) audioId=media::splitClip; break;
        case 'A': audioId=media::selectAll; break;
        case 'Z': audioId=media::undoAudio; break;
        case 'Y': audioId=media::redoAudio; break;
        case 'X': audioId=media::cutAudio; break;
        case 'C': audioId=media::copyAudio; break;
        case 'V': audioId=media::pasteAudio; break;
        }
    }
    if (audioId) {
        if (!(message.lParam & (1L<<30))) audio_command_menu(audioId);
        return true;
    }
    if (message.wParam==VK_TAB && ready_ && !ctrl && GetKeyState(VK_SHIFT)>=0) {
        if (!(message.lParam & (1L<<30))) toggle_info();
        return true;
    }
    if (fullScreen_ && message.wParam == VK_TAB) {
        if (fullscreenToolbar_ == FullscreenToolbar::hidden || GetFocus() == window_) {
            focus_fullscreen_toolbar();
            return true;
        }
        show_fullscreen_toolbar(FullscreenToolbar::keyboard);
        return false;
    }
    if(message.wParam=='J'&&!ctrl&&ready_&&hasVideo_&&!mixing_){
        if(!(message.lParam&(1L<<30)))quality_command(compareQuality,nullptr);
        return true;
    }
    if (message.wParam == 'S' && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_SHIFT) < 0) {
        if (!(message.lParam & (1L << 30))) save_frame();
    } else if (message.wParam == 'B' && GetKeyState(VK_CONTROL) < 0) {
        if (!(message.lParam & (1L << 30))) bookmark_command(addBookmark);
    } else if ((message.wParam == 'G' && GetKeyState(VK_CONTROL) < 0) ||
               (message.wParam == VK_RETURN && message.hwnd == bar_.controls().time)) {
        if (!(message.lParam & (1L << 30))) jump_to_time();
    } else if (message.wParam == VK_RETURN && message.hwnd == home_.open) {
        if (!(message.lParam & (1L << 30))) browse();
    } else if (message.wParam == 'R' && GetKeyState(VK_CONTROL) < 0) {
        if (!(message.lParam & (1L << 30))) resume_position();
    } else if (message.wParam == 'O' && GetKeyState(VK_CONTROL) < 0) {
        if (!(message.lParam & (1L << 30)))
            browse(GetKeyState(VK_SHIFT) < 0 ? FileSelection::enqueue : FileSelection::media);
    } else if (message.wParam == 'L' && GetKeyState(VK_CONTROL) < 0 && mpv_) browse(FileSelection::subtitle);
    else if (GetKeyState(VK_CONTROL) < 0 &&
             (message.wParam == VK_LEFT || message.wParam == VK_RIGHT || message.wParam == '0')) {
        subtitle_command(message.wParam == VK_LEFT ? subtitleEarlier : message.wParam == VK_RIGHT ? subtitleLater : subtitleReset);
    }
    else if (message.wParam == VK_F1) {
        if (!(message.lParam & (1L << 30))) show_shortcuts();
    } else if (message.wParam == VK_F6) {
        if (!(message.lParam & (1L << 30))) show_playlist();
    } else if ((message.wParam == VK_PRIOR || message.wParam == VK_NEXT) && GetKeyState(VK_CONTROL) < 0 &&
               !playlist_.empty()) {
        if (!(message.lParam & (1L << 30)) && move_playlist(message.wParam == VK_PRIOR ? -1 : 1))
            playlistLoader_.cancel();
    } else if ((message.wParam == VK_PRIOR || message.wParam == VK_NEXT) && !chapters_.empty()) {
        if (!(message.lParam & (1L << 30)))
            chapter_command(message.wParam == VK_PRIOR ? previousChapter : nextChapter);
    } else if(mixing_&&!ctrl&&(message.wParam==VK_OEM_4||message.wParam==VK_OEM_6)){
        SendMessageW(window_,WM_COMMAND,message.wParam==VK_OEM_4?editPrevious:editNext,0);
    } else if (message.wParam == VK_OEM_PERIOD) {
        step_frame();
    } else if (message.wParam == VK_OEM_4 || message.wParam == VK_OEM_6 || message.wParam == VK_OEM_5) {
        if (!(message.lParam & (1L << 30)))
            loop_command(message.wParam == VK_OEM_4 ? markLoopStart : message.wParam == VK_OEM_6 ? markLoopEnd : clearLoop);
    } else if (message.wParam == VK_F11 || (message.wParam == 'F' && GetKeyState(VK_CONTROL) >= 0) ||
               (message.wParam == VK_ESCAPE && fullScreen_)) {
        if (!(message.lParam & (1L << 30))) toggle_fullscreen();
    } else if (message.wParam == VK_SPACE && (mixing_ || (message.hwnd != home_.open && message.hwnd != home_.playlist &&
               message.hwnd != home_.settings && !bar_.is_button(message.hwnd)))) {
        if (!(message.lParam & (1L << 30))) toggle_play(true);
    } else if ((message.wParam == VK_UP || message.wParam == VK_DOWN) && GetKeyState(VK_CONTROL) >= 0) {
        const int increment = GetKeyState(VK_SHIFT) < 0 ? 1 : volumeStep;
        const int direction = message.wParam == VK_UP ? 1 : -1;
        change_volume(static_cast<int>(volume_.active) + direction * increment * std::max<WORD>(1, LOWORD(message.lParam)));
    } else if ((message.wParam == VK_LEFT || message.wParam == VK_RIGHT) &&
               message.hwnd != bar_.controls().volume && mpv_) {
        const double delta = (message.wParam == VK_LEFT ? -5.0 : 5.0) * std::max<WORD>(1, LOWORD(message.lParam));
        seek_relative(delta,GetKeyState(VK_SHIFT)<0);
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
        if (infoEnabled_) toggle_info();
        live_.stop();
        playlistLoader_.cancel();
        save_volume();
        save_position();
        if (!backgroundTest_) ui::save_window_placement(window_, title, fullScreen_ ? &placement_ : nullptr);
        reset_file_metadata();
        close_scene();
        preview_.close();
        motion_.stop();
        mpv_.close();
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
                finish_drag_seek();
            }
            update_progress_timer();
            if (minimized_) {
                if (infoEnabled_) {
                    KillTimer(window_,infoTimer);
                    mpv_.monitor_clock(false);
                    preview_.monitor_clock(false);
                }
            } else {
                progress();
                if (infoEnabled_) { refresh_info(); SetTimer(window_,infoTimer,500,nullptr); }
            }
        }
        return 0;
    }
    case WM_GETMINMAXINFO: {
        const UINT dpi = GetDpiForWindow(window_);
        auto& limits = *reinterpret_cast<MINMAXINFO*>(lp);
        const auto minimum = ui::window_size(window_, dpi, ui::MediaToolbar::minimumWidth, audioVisible_?320:200);
        limits.ptMinTrackSize = {minimum.cx, minimum.cy};
        return 0;
    }
    case WM_EXITSIZEMOVE:
        if(ready_&&wantMotion_&&motionMonitor_!=MonitorFromWindow(window_,MONITOR_DEFAULTTONEAREST))
            update_motion();
        break;
    case WM_DISPLAYCHANGE:
        if(ready_&&wantMotion_)update_motion();
        break;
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
        if (control == controls.volume || control == controls.mute) volume_menu(control);
        else if (control == controls.play && mpv_) transport_menu();
        else if (control == controls.audio) audio_command_menu(media::panel);
        else if (control == controls.playlist) playlist_menu();
        else if ((control == controls.timeline || control == controls.time) && can_jump_to_time())
            timeline_menu(control, lp);
        else video_menu(lp);
        return 0;
    }
    case refreshTools:
        if((audioVisible_||mixing_)&&!fullScreen_)layout();
        return 0;
    case media::mixDone:
        if (wp==live_.serial()) {
            live_.stop();
            set_playing(false);
            if (!lp) pane_.status(L"믹스 재생 실패 · 오디오 출력 장치를 확인하세요.");
            progress();
        }
        return 0;
    case media::audio_done: audio_finished(wp); if(audioVisible_)layout(); return 0;
    case media::recording_done: {
        const auto path=recorder_.finish();
        if(audioVisible_)layout();
        caption(nullptr);
        if (path.empty()) MessageBoxW(window_,L"녹음 장치와 저장 공간을 확인해 주세요.",title,MB_ICONWARNING);
        else open(path.c_str());
        return 0;
    }
    case WM_COMMAND:
        if(LOWORD(wp)>=scaleBase&&LOWORD(wp)<flowBase+4){
            quality_command(LOWORD(wp),reinterpret_cast<HWND>(lp));
            return 0;
        }
        if(LOWORD(wp)==media::audioMenu&&lp&&audioVisible_&&
           (lp==reinterpret_cast<LPARAM>(pane_.window)||lp==reinterpret_cast<LPARAM>(pane_.edit))){
            graph_menu(lp==reinterpret_cast<LPARAM>(pane_.window));
            return 0;
        }
        if(LOWORD(wp)==media::trackMore||LOWORD(wp)==media::exportOptions){
            track_popup(reinterpret_cast<HWND>(lp),LOWORD(wp)==media::exportOptions);
            return 0;
        }
        if(LOWORD(wp)==media::editLayer&&mixing_&&pane_.lane()<layers_.size()&&layers_[pane_.lane()].picture){
            audio_command_menu(media::visualEdit);
            return 0;
        }
        if (LOWORD(wp)>=media::audioMenu && LOWORD(wp)<=media::lowerTrack) {
            audio_command_menu(LOWORD(wp));
            return 0;
        }
        switch (LOWORD(wp)) {
        case toggleMotion:
            wantMotion_=!wantMotion_;
            motionError_=false;
            update_motion();
            if(audioVisible_)layout();
            if(!backgroundTest_)ui::write_setting(title,L"NvidiaMotion",wantMotion_);
            if(infoEnabled_)refresh_info();
            return 0;
        case saveFrame: save_frame(); return 0;
        case openFrameFolder: if (const auto folder = capture_folder(); !folder.empty())
            ShellExecuteW(window_, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL); return 0;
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
                ui::write_setting(title, L"PlaylistRepeat", *playlistRepeat_ ? 1 : 0);
            }
            return 0;
        case revealMediaFile: reveal_media_file(); return 0;
        case editSpeed:{
            const HMENU menu=CreatePopupMenu();
            if(!menu)return 0;
            append_rate_commands(menu,ready_&&!startPending_);
            RECT rect{};
            const auto button=bar_.controls().speed;
            GetWindowRect(button,&rect);
            const auto id=track_media_menu(menu,TPM_LEFTALIGN|TPM_TOPALIGN,rect.left,rect.bottom,button);
            SetFocus(window_);
            if(id)rate_command(id);
            return 0;
        }
        case editPrevious: case editNext:{
            if(!mixing_)return 0;
            if(live_.active())toggle_play();
            const double at=live_.position();
            const auto* clip=media::picture_at(layers_,at);
            const double fps=clip&&clip->picture.fps>0?clip->picture.fps*clip->tempo:30.;
            seek(at+(LOWORD(wp)==editPrevious?-1.:1.)/fps);
            SetFocus(window_);
            return 0;
        }
        case playPause: if(audioVisible_)SetFocus(window_);toggle_play(); return 0;
        case seekForward: seek_relative(5.0, true); return 0;
        case seekBack: seek_relative(-5.0, true); return 0;
        case fullscreen: toggle_fullscreen(); return 0;
        case settings: preferences(); return 0;
        case showShortcuts: show_shortcuts(); return 0;
        case subtitleMenu: show_subtitle_menu(); return 0;
        case showInfo: toggle_info(); return 0;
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
    case media::mpv_downloading:
        set_video_message(L"재생 모듈 다운로드 중 (32.2 MB)…");
        return 0;
    case media::motionReady:
        if(motion_.owns(reinterpret_cast<HWND>(lp)))finish_quality_start(true);
        return 0;
    case media::motionFailed:
        if(motion_.owns(reinterpret_cast<HWND>(lp))){
            stop_motion();motionError_=true;
            caption(L"GPU 보간 오류 · 원본으로 재생합니다");
        }
        return 0;
    case media::mpv_ready:
        if (!loadingModule_) return 0;
        loadingModule_ = false;
        {
            const auto saved=backgroundTest_?0u:ui::read_setting(title,L"VideoQuality",0);
            flowMode_=backgroundTest_?0u:(ui::read_setting(title,L"MotionFlowMode",0)&3u);
            quality_={(saved&32u)?4u:(saved&3u),(saved>>2)&3u,(saved&16u)!=0};
            if(launchFlow)flowMode_=*launchFlow;
            if(launchQuality)quality_={*launchQuality,0,false};
        }
        wantMotion_=backgroundTest_?GetEnvironmentVariableW(L"FW3_MEDIA_QA_FLOW",nullptr,0)!=0:
            ui::read_setting(title,L"NvidiaMotion",0)!=0;
        if(launchInterpolation)wantMotion_=*launchInterpolation;
        if (!mpv_.initialize(pendingModule_.exchange(nullptr), window_, render_)) {
            mpv_.close();
            fail(L"재생 모듈을 준비할 수 없습니다. 인터넷 연결을 확인한 뒤 파일을 다시 열어 주세요.");
        } else if (startPending_) start_file();
        return 0;
    case media::mpv_wakeup:
        process_events();
        if (preview_) picture_events();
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
    case qa_statistic:
        if (!backgroundTest_ || !ready_) return -1;
        if (wp == 0) return static_cast<LRESULT>(mpv_.number("estimated-frame-number", -1));
        if (wp == 1) return static_cast<LRESULT>(mpv_.number("frame-drop-count", -1));
        if (wp == 2) return static_cast<LRESULT>(mpv_.number("decoder-frame-drop-count", -1));
        if (wp == 5) return static_cast<LRESULT>(mpv_.number("time-pos") * 1000000);
        if (wp == 8) return static_cast<LRESULT>(mpv_.clock_jitter_ms().value_or(-1)*1000);
        if (wp == 9) return static_cast<LRESULT>(chapters_.size());
        if (wp == 14) return qaRestartCount_;
        if (wp == 15) return motion_.active()?static_cast<LRESULT>(motion_.generated.load()):-1;
        if (wp == 16) return motion_.presented.load();
        if (wp == 17) return motion_.gpuUs.load();
        if (wp == 18) return motion_.missed.load();
        if (wp == 19) return mpv_.text("hwdec-current")==L"d3d11va";
        if (wp == 20) return mpv_.text("current-vo")==L"libmpv";
        if (wp == 21) return motionError_;
        if (wp == 22) return motion_.active()&&motion_.costActive.load();
        if (wp == 23) return motion_.active()?motion_.analysisSize.load():0;
        if (wp == 26) return motion_.active()?motion_.protectedPairs.load():0;
        if (wp == 25) return motion_.active()?motion_.hintPairs.load():0;
        if (wp == 24) {
            const auto passes=mpv_.text("vo-passes");
            if(passes.find(L"\"desc\"")==passes.npos)return -1;
            return passes.find(L"EASU -")!=passes.npos&&passes.find(L"RCAS -")!=passes.npos;
        }
        if (wp == 27 && mixing_)return scene_.presents.load();
        if (wp == 10 && mixing_) return static_cast<LRESULT>(live_.position()*1000000);
        if (wp == 11 && previewLoaded_ && preview_) return static_cast<LRESULT>(preview_.number("time-pos",-1)*1000000);
        if (wp == 12 && mixing_) return static_cast<LRESULT>(layers_.size());
        if (wp == 13 && mixing_) return static_cast<LRESULT>((pane_.limit()-pane_.start())*1000000);
        return -1;
    case qa_seek:
        if (!backgroundTest_ || !can_jump_to_time()) return 0;
        seek(static_cast<double>(wp) / 1000);
        return 1;
    case media::sceneError:
        if(sceneWindow_)pane_.status(L"합성 미리보기를 처리하지 못했습니다. 영상 원본과 GPU를 확인하세요.");
        return 0;
    case WM_TIMER:
        if(wp==encodingTimer&&encoding_){
            const int percent=encoding_->progress.load();
            if(!encoding_->cancel&&percent!=lastPercent_){
                lastPercent_=percent;
                constexpr const wchar_t* names[]={L"자동",L"NVENC",L"Quick Sync",L"CPU",L"영상 복사"};
                const int device=std::clamp(encoding_->device.load(),0,4);
                pane_.status((percent<0?std::wstring(L"인코더 준비 중"):std::wstring(names[device])+L"  "+std::to_wstring(percent)+L"%")+L"  ·  Esc 취소");
            }
            return 0;
        }
        if(wp==qualityStartTimer){finish_quality_start(true);return 0;}
        if (wp==infoTimer) { refresh_info(); return 0; }
        if (wp == auditionTimer) {
            if (!ready_ || !auditionEnd_ || (!activeSeek_ && mpv_.number("time-pos")>=*auditionEnd_)) {
                const auto origin=clickOrigin_;
                if (ready_ && auditionEnd_) mpv_.set("pause","yes");
                auditionEnd_.reset();clickOrigin_.reset();
                KillTimer(window_,auditionTimer);
                if(ready_&&origin&&!mixing_)seek(*origin);
            }
            return 0;
        }
        if (wp == frameCaptureTimer) {
            KillTimer(window_, frameCaptureTimer);
            if (ready_) caption(nullptr);
            return 0;
        }

        if (wp == fullscreenToolbarTimer) {
            KillTimer(window_, fullscreenToolbarTimer);
            fullscreenToolbarCheckPending_ = false;
            if (fullscreenToolbar_ != FullscreenToolbar::pointer) return 0;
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

        return 0;
    case WM_DRAWITEM:
        if (const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            home_.draw(ui_, item) || bar_.draw_button(item)) return TRUE;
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

void Player::finish_object(bool commit){
    auto hit=std::exchange(objectDrag_,media::SceneHit{});
    if(hit.index==SIZE_MAX)return;
    if(GetCapture()==video_)ReleaseCapture();
    if(!mixing_||hit.index>=layers_.size()||monitor_.size()!=layers_.size())return;
    auto value=monitor_[hit.index].visual;
    monitor_.clear();
    if(commit&&value!=layers_[hit.index].visual){
        remember_mix();
        layers_[hit.index].visual=std::move(value);
    }
    sceneDirty_=true;
    if(commit)refresh_layers(hit.index,{},true);
    else sync_picture(true);
    scene_.select(hit.index,hit.text);
}

bool Player::object_input(UINT msg,LPARAM lp){
    if(!mixing_||!sceneWindow_||writing_)return false;
    if(msg==WM_CANCELMODE||msg==WM_CAPTURECHANGED){
        finish_object(false);return false;
    }
    if(msg==WM_SETCURSOR&&LOWORD(lp)==HTCLIENT){
        POINT pt{};GetCursorPos(&pt);ScreenToClient(video_,&pt);
        auto h=scene_.hit(pt);
        if(h.index==SIZE_MAX||infoOverlay_.action_at(pt)!=ui::MediaInfoOverlay::Action::none)return false;
        SetCursor(LoadCursorW(nullptr,!h.horizontal?IDC_SIZEALL:h.horizontal==h.vertical?IDC_SIZENWSE:IDC_SIZENESW));
        return true;
    }
    POINT pt{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
    if(msg==WM_LBUTTONDOWN||msg==WM_LBUTTONDBLCLK){
        if(infoOverlay_.action_at(pt)!=ui::MediaInfoOverlay::Action::none)return false;
        const auto hit=scene_.hit(pt);
        if(hit.index>=layers_.size()){scene_.select();return false;}
        auto& l=layers_[hit.index];
        if(l.disabled||!l.picture||(hit.text?l.visual.text.empty():!l.visual.shape))return false;
        if(live_.active())toggle_play();
        videoPress_.reset();videoClickWasPaused_.reset();
        SetFocus(window_);SetCapture(video_);
        objectDrag_=hit;objectStart_=pt;monitor_=layers_;
        scene_.select(hit.index,hit.text);
        return true;
    }
    auto& hit=objectDrag_;
    if(hit.index==SIZE_MAX||(msg!=WM_MOUSEMOVE&&msg!=WM_LBUTTONUP))return false;
    if(hit.index>=layers_.size()||monitor_.size()!=layers_.size()){finish_object(false);return true;}
    const float dx=float(pt.x-objectStart_.x),dy=float(pt.y-objectStart_.y);
    const float u=dx*hit.xx+dy*hit.xy,v=dx*hit.yx+dy*hit.yy;
    auto next=layers_[hit.index].visual;
    if(!hit.horizontal){
        auto& x=hit.text?next.tx:next.sx;
        auto& y=hit.text?next.ty:next.sy;
        x=std::clamp(x+int(std::lround(100*u)),0,100);
        y=std::clamp(y+int(std::lround(100*v)),0,100);
    }else if(hit.text){
        const float scale=1+(u*hit.horizontal*hit.rx+v*hit.vertical*hit.ry)/(hit.rx*hit.rx+hit.ry*hit.ry);
        next.size=std::clamp(int(std::lround(next.size*scale)),1,40);
    }else{
        next.sw=std::clamp(next.sw+int(std::lround(200*u*hit.horizontal)),1,100);
        next.sh=std::clamp(next.sh+int(std::lround(200*v*hit.vertical)),1,100);
    }
    auto& value=monitor_[hit.index].visual;
    if(value!=next){value=std::move(next);sceneDirty_=true;sync_picture();}
    if(msg==WM_LBUTTONUP)finish_object(true);
    return true;
}

LRESULT CALLBACK Player::video_proc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCCREATE)
        SetWindowLongPtrW(window, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    const auto self = reinterpret_cast<Player*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self) {
        if (message == WM_ERASEBKGND) return 1;
        if(self->object_input(message,lp))return message==WM_SETCURSOR?TRUE:0;
        using Action=ui::MediaInfoOverlay::Action;
        if(message==WM_SETCURSOR&&self->infoEnabled_){
            POINT pt{};GetCursorPos(&pt);ScreenToClient(window,&pt);
            if(self->infoOverlay_.action_at(pt)!=Action::none){
                SetCursor(LoadCursorW(nullptr,IDC_HAND));return TRUE;
            }
        }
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
            const auto action=self->infoOverlay_.action_at(end);
            if(action!=self->infoOverlay_.action_at(*start))return 0;
            if(action==Action::measure){self->refresh_info(true);return 0;}
            if(action==Action::next){self->infoOverlay_.next_page();return 0;}
            if(action==Action::copy){
                if(!ui::copy_text(self->window_,self->infoOverlay_.text()))MessageBeep(MB_ICONWARNING);
                return 0;
            }
            const bool paused = self->mpv_.flag("pause");
            self->toggle_play();
            self->videoClickWasPaused_ = paused;
            return 0;
        }
        if (message == WM_LBUTTONDBLCLK) {
            if(self->infoOverlay_.action_at({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)})!=Action::none)return 0;
            // The first click already took effect. Restore playback for fullscreen.
            const auto wasPaused = std::exchange(self->videoClickWasPaused_, std::nullopt);
            if (wasPaused) self->mpv_.set("pause", *wasPaused ? "yes" : "no");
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
                    player.launchQuality=options.quality;
                    player.launchFlow=options.flow;
                    player.launchInterpolation=options.interpolation;
                    player.open(argv[1], options.subtitle, options.audioOutput);
                }
            }
            LocalFree(argv);
            player.update_open_prompt();
            MSG message{};
            BOOL status;
            while ((status = GetMessageW(&message, nullptr, 0, 0)) > 0) {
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

