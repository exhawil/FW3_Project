#pragma once

#include "Fw3Ui.hpp"

#include <optional>
#include <string>
#include <vector>

namespace fw3::ui {

class MediaHome final {
public:
    bool create(HWND owner, HINSTANCE instance, int artwork, int open, int playlist, int settings);
    void layout(const Context& ui, RECT area, bool visible);
    void paint(HDC dc, const Context& ui, RECT area, const wchar_t* message);
    bool draw(const Context& ui, const DRAWITEMSTRUCT& item) const;
    HWND open{}, playlist{}, settings{};
private:
    void load_artwork();
    void background(HDC dc, const Context& ui, POINT offset) const;
    int artwork_{};
    RECT area_{};
    LONG left_{}, center_{};
    BITMAPINFO info_{};
    std::vector<BYTE> pixels_;
};

void format_media_time(wchar_t (&buffer)[24], double seconds) noexcept;

// Owns the presentation and native controls. Playback and command handling stay with the host.
class MediaToolbar final {
public:
    static constexpr int minimumWidth = 460;
    struct Commands {
        int open, play, fullscreen, settings, timeline, volume, subtitles, jumpToTime, playlist, forward, back, mute, audio, speed;
    };
    struct Controls {
        HWND open{}, play{}, fullscreen{}, settings{}, timeline{}, volume{}, time{}, subtitles{}, playlist{};
        HWND forward{}, back{}, mute{}, audio{}, speed{};
    };
    struct ChapterMark {
        int step;
        UINT command;
        std::wstring label;
        bool operator==(const ChapterMark&) const = default;
    };

    bool create(HWND owner, HINSTANCE instance, const Context& ui, Commands commands, int seekSteps) noexcept;
    [[nodiscard]] const Controls& controls() const noexcept { return controls_; }
    void update_theme() const noexcept;
    void show(bool visible) const noexcept;
    void layout_editor(RECT row,double speed,bool frames) noexcept;
    [[nodiscard]] bool show_overlay(HWND video, bool visible) noexcept;
    [[nodiscard]] bool contains(POINT clientPoint) const noexcept;
    void set_playing(bool playing) noexcept;
    void set_fullscreen(bool fullscreen) noexcept;
    void set_volume(int percent) noexcept;
    void set_subtitle_status(bool loaded, bool visible, long long delayMs) noexcept;
    void set_seek_enabled(bool enabled) const noexcept;
    void set_times(double elapsed, double duration) noexcept;
    void set_loop_marks(std::optional<double> start, std::optional<double> end, double duration) noexcept;
    void set_chapter_marks(std::vector<ChapterMark> marks) noexcept;
    void clear_hover() noexcept;
    [[nodiscard]] bool is_button(HWND control) const noexcept;
    [[nodiscard]] LONG layout(RECT client) noexcept;
    void paint(HDC dc) const noexcept;
    [[nodiscard]] bool draw_button(const DRAWITEMSTRUCT& item) const noexcept;
    [[nodiscard]] LRESULT customize(const NMHDR& item) const noexcept;

private:
    static LRESULT CALLBACK overlay_proc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR) noexcept;
    static LRESULT CALLBACK timeline_mouse(HWND window, UINT message, WPARAM wp, LPARAM lp,
                                          UINT_PTR id, DWORD_PTR data) noexcept;
    void update_clock() const noexcept;
    const wchar_t* volume_tooltip() noexcept;
    [[nodiscard]] const ChapterMark* chapter_mark_at(RECT rail, LONG x) const noexcept;
    void cancel_chapter_press() noexcept;
    void show_timeline_tip(LONG x, double seconds = -1, const ChapterMark* mark = nullptr) noexcept;
    const Context* ui_{};
    Controls controls_;
    ToolbarLayout groups_;
    HWND overlay_{}, timelineTooltip_{};
    RECT bounds_{};
    int volumePercent_ = 100;
    wchar_t volumeTip_[80]{};
    wchar_t subtitleTip_[80]{};
    std::optional<long long> subtitleDelay_;
    bool subtitleVisible_{};
    std::vector<ChapterMark> chapterMarks_;
    const ChapterMark* chapterTipMark_{};
    UINT pressedChapter_{};
    LONG chapterPressX_{};
    int seekSteps_{};
    int loopStartStep_ = -1, loopEndStep_ = -1;
    LONG hoverX_ = -1;
    double elapsed_{}, duration_{}, tooltipSecond_ = -1;
    bool trackingTimeline_{};
    bool playing_{};
};

} // namespace fw3::ui
