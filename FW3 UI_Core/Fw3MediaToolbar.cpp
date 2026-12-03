#include "Fw3MediaToolbar.hpp"

#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <utility>

namespace fw3::ui {
namespace {
constexpr wchar_t playLabel[] = L"재생 (Space)";
constexpr wchar_t pauseLabel[] = L"일시 정지 (Space)";
constexpr UINT finishTimelineDrag = WM_APP + 1;

LRESULT CALLBACK button_mouse(HWND window, UINT message, WPARAM wp, LPARAM lp,
                             UINT_PTR id, DWORD_PTR hot) {
    if (message == WM_MOUSEMOVE && !hot) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
        if (TrackMouseEvent(&track)) {
            SetWindowSubclass(window, button_mouse, id, 1);
            InvalidateRect(window, nullptr, FALSE);
        }
    } else if ((message == WM_MOUSELEAVE || message == WM_SHOWWINDOW) && hot) {
        SetWindowSubclass(window, button_mouse, id, 0);
        InvalidateRect(window, nullptr, FALSE);
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, button_mouse, id);
    }
    return DefSubclassProc(window, message, wp, lp);
}

LRESULT CALLBACK track_mouse(HWND window, UINT message, WPARAM wp, LPARAM lp,
                            UINT_PTR id, DWORD_PTR timeline) {
    if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
        RECT thumb{}, channel{};
        SendMessageW(window, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
        SendMessageW(window, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&channel));
        LONG x = GET_X_LPARAM(lp);
        if ((x < thumb.left || x >= thumb.right) && channel.right > channel.left) {
            const int range = static_cast<int>(SendMessageW(window, TBM_GETRANGEMAX, 0, 0));
            const int offset = std::clamp(x, channel.left, channel.right) - channel.left;
            SendMessageW(window, TBM_SETPOS, TRUE, MulDiv(offset, range, channel.right - channel.left));
            SendMessageW(GetParent(window), WM_HSCROLL, timeline ? TB_THUMBTRACK : TB_THUMBPOSITION,
                         reinterpret_cast<LPARAM>(window));
            // Feed the native drag handler the center of the thumb after jumping to the click.
            SendMessageW(window, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
            x = (thumb.left + thumb.right) / 2;
        }
        lp = MAKELPARAM(x, (thumb.top + thumb.bottom) / 2);
        message = WM_LBUTTONDOWN;
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, track_mouse, id);
    }
    const LRESULT result = DefSubclassProc(window, message, wp, lp);
    if (message == TBM_SETPOS && wp) InvalidateRect(window, nullptr, FALSE);
    return result;
}

void pill(HDC dc, RECT area, COLORREF color) noexcept {
    const HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    const HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    const auto oldColor = SetDCBrushColor(dc, color);
    const LONG diameter = std::min(area.right - area.left, area.bottom - area.top);
    RoundRect(dc, area.left, area.top, area.right, area.bottom, diameter, diameter);
    SetDCBrushColor(dc, oldColor);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
}
} // namespace

void format_media_time(wchar_t (&buffer)[24], double seconds) noexcept {
    const auto whole = static_cast<unsigned long long>(std::clamp(seconds, 0.0, 999999999.0));
    if (whole >= 3600)
        swprintf_s(buffer, L"%llu:%02llu:%02llu", whole / 3600, whole / 60 % 60, whole % 60);
    else
        swprintf_s(buffer, L"%llu:%02llu", whole / 60, whole % 60);
}

LRESULT CALLBACK MediaToolbar::timeline_mouse(HWND window, UINT message, WPARAM wp, LPARAM lp,
                                              UINT_PTR id, DWORD_PTR data) noexcept {
    auto& bar = *reinterpret_cast<MediaToolbar*>(data);
    if (message == finishTimelineDrag) {
        if (GetCapture() != window)
            SendMessageW(GetParent(window), WM_HSCROLL, TB_ENDTRACK, reinterpret_cast<LPARAM>(window));
        return 0;
    }
    if (bar.pressedChapter_) {
        if (message == WM_LBUTTONUP) {
            const UINT command = bar.pressedChapter_;
            bar.cancel_chapter_press();
            RECT area{};
            GetClientRect(window, &area);
            if (PtInRect(&area, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}))
                SendMessageW(GetParent(window), WM_COMMAND, command, 0);
            return 0;
        }
        if (message == WM_MOUSEMOVE) {
            // A drag that starts on a chapter uses the native trackbar once the pointer has moved.
            const int threshold = GetSystemMetricsForDpi(SM_CXDRAG, bar.ui_->dpi());
            if (std::abs(GET_X_LPARAM(lp) - bar.chapterPressX_) < threshold) return 0;
            bar.cancel_chapter_press();
            DefSubclassProc(window, WM_LBUTTONDOWN, MK_LBUTTON, lp);
        }
    }
    if (message == WM_MOUSEMOVE && bar.duration_ > 0 && IsWindowEnabled(window)) {
        RECT rail{};
        SendMessageW(window, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&rail));
        if (rail.right > rail.left) {
            if (!bar.trackingTimeline_) {
                TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, window, 0};
                bar.trackingTimeline_ = TrackMouseEvent(&tracking) != FALSE;
            }
            const LONG x = std::clamp<LONG>(GET_X_LPARAM(lp), rail.left, rail.right);
            const double seconds = std::floor(bar.duration_ * (x - rail.left) / (rail.right - rail.left));
            if (bar.hoverX_ != x) {
                bar.hoverX_ = x;
                InvalidateRect(window, nullptr, FALSE);
                const auto* mark = GetCapture() == window ? nullptr : bar.chapter_mark_at(rail, x);
                bar.show_timeline_tip(x, seconds, mark);
            }
        }
    } else if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
        bar.clear_hover();
        if (!bar.chapterMarks_.empty() && IsWindowEnabled(window)) {
            RECT rail{};
            SendMessageW(window, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&rail));
            const LONG x = GET_X_LPARAM(lp);
            if (const auto* mark = bar.chapter_mark_at(rail, x)) {
                SetFocus(window);
                SetCapture(window);
                if (GetCapture() == window) {
                    bar.pressedChapter_ = mark->command;
                    bar.chapterPressX_ = x;
                    return 0;
                }
            }
        }
    } else if (message == WM_MOUSELEAVE || message == WM_CAPTURECHANGED ||
               ((message == WM_ENABLE || message == WM_SHOWWINDOW) && !wp)) {
        if (message != WM_MOUSELEAVE) bar.cancel_chapter_press();
        if (message != WM_CAPTURECHANGED) bar.trackingTimeline_ = false;
        bar.clear_hover();
        if (message == WM_CAPTURECHANGED) PostMessageW(window, finishTimelineDrag, 0, 0);
    } else if (message == WM_CANCELMODE) {
        bar.cancel_chapter_press();
        PostMessageW(window, finishTimelineDrag, 0, 0);
    } else if (message == WM_NCDESTROY) {
        if (bar.timelineTooltip_) DestroyWindow(std::exchange(bar.timelineTooltip_, nullptr));
        RemoveWindowSubclass(window, timeline_mouse, id);
    }
    return DefSubclassProc(window, message, wp, lp);
}

void MediaToolbar::update_clock() const noexcept {
    wchar_t elapsed[24]{}, duration[24]{}, text[60]{};
    format_media_time(elapsed, elapsed_);
    format_media_time(duration, duration_);
    swprintf_s(text, L"%ls / %ls", elapsed, duration);
    SetWindowTextW(controls_.time, text);
}

void MediaToolbar::clear_hover() noexcept {
    if (hoverX_ < 0) return;
    hoverX_ = -1;
    show_timeline_tip(0);
    InvalidateRect(controls_.timeline, nullptr, FALSE);
}

void MediaToolbar::set_times(double elapsed, double duration) noexcept {
    const double second = std::floor(elapsed);
    if (elapsed_ == second && duration_ == duration) return;
    const bool newDuration = duration_ != duration;
    elapsed_ = second;
    duration_ = duration;
    if (newDuration) clear_hover();
    update_clock();
}

void MediaToolbar::set_chapter_marks(std::vector<ChapterMark> marks) noexcept {
    if (chapterMarks_ == marks) return;
    cancel_chapter_press();
    clear_hover();
    chapterMarks_ = std::move(marks);
    InvalidateRect(controls_.timeline, nullptr, FALSE);
}

void MediaToolbar::set_loop_marks(std::optional<double> start, std::optional<double> end, double duration) noexcept {
    const auto step = [&](std::optional<double> position) {
        return position && duration > 0
            ? static_cast<int>(std::lround(std::clamp(*position / duration, 0.0, 1.0) * seekSteps_)) : -1;
    };
    const int first = step(start), last = step(end);
    if (loopStartStep_ == first && loopEndStep_ == last) return;
    loopStartStep_ = first;
    loopEndStep_ = last;
    InvalidateRect(controls_.timeline, nullptr, FALSE);
}

void MediaToolbar::cancel_chapter_press() noexcept {
    if (std::exchange(pressedChapter_, 0) && GetCapture() == controls_.timeline) ReleaseCapture();
}

const MediaToolbar::ChapterMark* MediaToolbar::chapter_mark_at(RECT rail, LONG x) const noexcept {
    if (chapterMarks_.empty() || rail.right <= rail.left) return nullptr;
    x = std::clamp(x, rail.left, rail.right);
    const auto position = [&](const ChapterMark& mark) {
        return rail.left + MulDiv(mark.step, rail.right - rail.left, seekSteps_);
    };
    auto mark = std::lower_bound(chapterMarks_.begin(), chapterMarks_.end(), x,
        [&](const ChapterMark& mark, LONG cursor) { return position(mark) < cursor; });
    if (mark != chapterMarks_.begin() &&
        (mark == chapterMarks_.end() || x - position(*(mark - 1)) <= position(*mark) - x)) --mark;
    if (mark == chapterMarks_.end() || std::abs(position(*mark) - x) > ui_->px(5)) return nullptr;
    return &*mark;
}

void MediaToolbar::show_timeline_tip(LONG x, double seconds, const ChapterMark* mark) noexcept {
    if (seconds < 0 && tooltipSecond_ < 0) return;
    TTTOOLINFOW info{sizeof(info)};
    info.hwnd = GetParent(controls_.timeline);
    info.uId = reinterpret_cast<UINT_PTR>(controls_.timeline);
    info.uFlags = TTF_IDISHWND | TTF_TRACK;
    const auto tool = reinterpret_cast<LPARAM>(&info);
    if (seconds < 0) {
        SendMessageW(timelineTooltip_, TTM_TRACKACTIVATE, FALSE, tool);
        tooltipSecond_ = -1;
        chapterTipMark_ = nullptr;
        return;
    }
    const bool textChanged = chapterTipMark_ != mark || (!mark && tooltipSecond_ != seconds);
    wchar_t time[24]{};
    if (textChanged) {
        if (!mark) format_media_time(time, seconds);
        info.lpszText = mark ? const_cast<wchar_t*>(mark->label.c_str()) : time;
    }
    if (!timelineTooltip_) {
        timelineTooltip_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, nullptr,
            WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX | TTS_NOANIMATE | TTS_NOFADE,
            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
            info.hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!timelineTooltip_) return;
        if (!SendMessageW(timelineTooltip_, TTM_ADDTOOLW, 0, tool)) {
            DestroyWindow(std::exchange(timelineTooltip_, nullptr));
            return;
        }
        SendMessageW(timelineTooltip_, TTM_SETMAXTIPWIDTH, 0, ui_->px(320));
    } else if (textChanged) {
        SendMessageW(timelineTooltip_, TTM_UPDATETIPTEXTW, 0, tool);
    }
    POINT anchor{x, -ui_->px(32)};
    ClientToScreen(controls_.timeline, &anchor);
    SendMessageW(timelineTooltip_, TTM_TRACKPOSITION, 0, MAKELPARAM(anchor.x, anchor.y));
    if (tooltipSecond_ < 0) SendMessageW(timelineTooltip_, TTM_TRACKACTIVATE, TRUE, tool);
    tooltipSecond_ = seconds;
    chapterTipMark_ = mark;
}

bool MediaToolbar::create(HWND owner, HINSTANCE instance, const Context& ui,
                          Commands commands, int seekSteps) noexcept {
    ui_ = &ui;
    seekSteps_ = seekSteps;
    const auto child = [&](const wchar_t* klass, const wchar_t* name, int id, DWORD style) {
        return CreateWindowExW(0, klass, name, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | style,
            0, 0, 0, 0, owner, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
    };
    const auto button = [&](const wchar_t* name, int id, const wchar_t* tip) -> HWND {
        const HWND window = child(WC_BUTTONW, name, id, WS_TABSTOP | BS_OWNERDRAW);
        if (!window) return nullptr;
        SetWindowSubclass(window, button_mouse, 1, 0);
        add_tooltip(window, tip);
        return window;
    };
    const auto slider = [&](const wchar_t* name, int id, int range) -> HWND {
        const HWND window = child(TRACKBAR_CLASSW, name, id, WS_TABSTOP | TBS_NOTICKS);
        if (!window) return nullptr;
        SendMessageW(window, TBM_SETRANGEMAX, FALSE, range);
        SendMessageW(window, TBM_SETLINESIZE, 0, std::max(1, range / 100));
        SetWindowSubclass(window, track_mouse, 1, id == commands.timeline);
        return window;
    };
    controls_.open = child(WC_BUTTONW, L"열기", commands.open, WS_TABSTOP | BS_PUSHBUTTON);
    controls_.volume = slider(L"볼륨", commands.volume, 100);
    controls_.forward = child(WC_BUTTONW, L"5초 앞으로", commands.forward, WS_TABSTOP | BS_PUSHBUTTON);
    controls_.play = child(WC_BUTTONW, playLabel, commands.play, WS_TABSTOP | BS_PUSHBUTTON);
    controls_.back = child(WC_BUTTONW, L"5초 뒤로", commands.back, WS_TABSTOP | BS_PUSHBUTTON);
    controls_.timeline = slider(L"재생 위치", commands.timeline, seekSteps);
    controls_.time = button(L"0:00 / 0:00", commands.jumpToTime,
                            L"시각으로 이동 (Ctrl+G) · 우클릭으로 챕터, 북마크 및 구간 반복");
    controls_.subtitles = child(WC_BUTTONW, L"자막", commands.subtitles, WS_TABSTOP | BS_PUSHBUTTON);
    controls_.playlist = child(WC_BUTTONW, L"재생 목록", commands.playlist, WS_TABSTOP | BS_PUSHBUTTON);
    controls_.fullscreen = child(WC_BUTTONW, L"전체 화면 (F / F11)", commands.fullscreen, WS_TABSTOP | BS_PUSHBUTTON);
    controls_.settings = child(WC_BUTTONW, L"설정", commands.settings, WS_TABSTOP | BS_PUSHBUTTON);
    const auto& c = controls_;
    if (!c.open || !c.play || !c.fullscreen || !c.settings || !c.timeline || !c.volume || !c.time ||
        !c.subtitles || !c.playlist || !c.forward || !c.back)
        return false;
    add_tooltip(c.open, L"열기 (Ctrl+O)");
    add_tooltip(c.fullscreen, L"전체 화면 (F / F11)");
    add_tooltip(c.settings, L"설정");
    add_tooltip(c.play, L"재생 / 일시 정지 (Space) · 우클릭 또는 Shift+F10으로 재생 속도");
    add_tooltip(c.subtitles, L"선택된 자막 없음 · 자막 열기 및 트랙 선택");
    add_tooltip(c.playlist, L"재생 목록 (F6) · 빈 목록에 파일 추가 · 우클릭으로 목록 메뉴");
    add_tooltip(c.forward, L"5초 앞으로");
    add_tooltip(c.back, L"5초 뒤로");
    add_tooltip(c.volume, volume_tooltip());
    if (!SetWindowSubclass(c.timeline, timeline_mouse, 1, reinterpret_cast<DWORD_PTR>(this))) return false;
    if (!style_tool_button(c.open, ui, ToolIcon::folder, ToolLabel::iconOnly) ||
        !style_tool_button(c.subtitles, ui, ToolIcon::subtitles, ToolLabel::iconOnly) ||
        !style_tool_button(c.playlist, ui, ToolIcon::playlist, ToolLabel::iconOnly) ||
        !style_tool_button(c.forward, ui, ToolIcon::forwardFive, ToolLabel::iconOnly) ||
        !style_tool_button(c.play, ui, ToolIcon::play, ToolLabel::iconOnly) ||
        !style_tool_button(c.back, ui, ToolIcon::backFive, ToolLabel::iconOnly) ||
        !style_tool_button(c.fullscreen, ui, ToolIcon::fullscreen, ToolLabel::iconOnly) ||
        !style_tool_button(c.settings, ui, ToolIcon::settings, ToolLabel::iconOnly)) return false;
    SendMessageW(c.volume, TBM_SETPOS, TRUE, 100);
    set_seek_enabled(false);
    EnableWindow(c.subtitles, FALSE);
    return true;
}

void MediaToolbar::set_seek_enabled(bool enabled) const noexcept {
    EnableWindow(controls_.timeline, enabled);
    EnableWindow(controls_.time, enabled);
    EnableWindow(controls_.forward, enabled);
    EnableWindow(controls_.back, enabled);
}

void MediaToolbar::update_theme() const noexcept {
    const auto& c = controls_;
    ui_->set_font(c.time, Type::caption);
    if (overlay_) InvalidateRect(overlay_, nullptr, FALSE);
    for (HWND control : {c.open, c.volume, c.forward, c.play, c.back, c.timeline, c.time, c.subtitles, c.playlist,
                         c.fullscreen, c.settings})
        InvalidateRect(control, nullptr, FALSE);
}

void MediaToolbar::show(bool visible) const noexcept {
    const auto& c = controls_;
    for (HWND control : {c.open, c.volume, c.forward, c.play, c.back, c.timeline, c.time, c.subtitles, c.playlist,
                         c.fullscreen, c.settings})
        ShowWindow(control, visible ? SW_SHOWNA : SW_HIDE);
}

bool MediaToolbar::show_overlay(HWND video, bool visible) noexcept {
    if (!visible) {
        if (overlay_) ShowWindow(overlay_, SW_HIDE);
        show(false);
        return true;
    }
    if (!overlay_) {
        const HWND owner = GetParent(video);
        const HWND backdrop = CreateWindowExW(0, WC_STATICW, nullptr, WS_CHILD | WS_CLIPSIBLINGS,
            0, 0, 0, 0, owner, nullptr, nullptr, nullptr);
        if (!backdrop) return false;
        if (!SetWindowSubclass(backdrop, overlay_proc, 1, reinterpret_cast<DWORD_PTR>(this))) {
            DestroyWindow(backdrop);
            return false;
        }
        constexpr UINT reorder = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
        SetWindowPos(backdrop, HWND_BOTTOM, 0, 0, 0, 0, reorder);
        SetWindowPos(video, HWND_BOTTOM, 0, 0, 0, 0, reorder);
        overlay_ = backdrop;
    }
    place(overlay_, bounds_);
    ShowWindow(overlay_, SW_SHOWNA);
    show(true);
    return true;
}

bool MediaToolbar::contains(POINT clientPoint) const noexcept {
    return PtInRect(&bounds_, clientPoint) != FALSE;
}

LRESULT CALLBACK MediaToolbar::overlay_proc(HWND window, UINT message, WPARAM wp, LPARAM lp,
                                             UINT_PTR id, DWORD_PTR data) noexcept {
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT) {
        const auto& bar = *reinterpret_cast<const MediaToolbar*>(data);
        PAINTSTRUCT ps{};
        const HDC dc = BeginPaint(window, &ps);
        SetViewportOrgEx(dc, -bar.bounds_.left, -bar.bounds_.top, nullptr);
        bar.paint(dc);
        EndPaint(window, &ps);
        return 0;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, overlay_proc, id);
    return DefSubclassProc(window, message, wp, lp);
}

void MediaToolbar::set_playing(bool playing) noexcept {
    if (playing_ == playing) return;
    playing_ = playing;
    const wchar_t* name = playing ? pauseLabel : playLabel;
    SetWindowTextW(controls_.play, name);
    (void)style_tool_button(controls_.play, *ui_, playing ? ToolIcon::pause : ToolIcon::play, ToolLabel::iconOnly);
}

void MediaToolbar::set_fullscreen(bool fullscreen) noexcept {
    const auto label = fullscreen ? L"전체 화면 종료 (F / F11 / Esc)" : L"전체 화면 (F / F11)";
    SetWindowTextW(controls_.fullscreen, label);
    update_tooltip(controls_.fullscreen, label);
    (void)style_tool_button(controls_.fullscreen, *ui_,
                            fullscreen ? ToolIcon::exitFullscreen : ToolIcon::fullscreen, ToolLabel::iconOnly);
}

void MediaToolbar::set_subtitle_status(bool loaded, bool visible, long long delayMs) noexcept {
    const auto delay = loaded ? std::optional{delayMs} : std::nullopt;
    visible = loaded && visible;
    if (subtitleDelay_ == delay && subtitleVisible_ == visible) return;
    subtitleDelay_ = delay;
    subtitleVisible_ = visible;
    set_tool_button_active(controls_.subtitles, visible);
    if (!delay) {
        update_tooltip(controls_.subtitles, L"선택된 자막 없음 · 자막 열기 및 트랙 선택");
        return;
    }
    swprintf_s(subtitleTip_, L"%ls · 싱크 %+.1f초 · 표시 전환 (V)",
               visible ? L"자막 표시 중" : L"자막 숨김", static_cast<double>(delayMs) / 1000.0);
    update_tooltip(controls_.subtitles, subtitleTip_);
}

bool MediaToolbar::is_button(HWND control) const noexcept {
    const auto& c = controls_;
    return control && (control == c.open || control == c.play || control == c.fullscreen ||
                       control == c.settings || control == c.subtitles || control == c.time ||
                       control == c.playlist || control == c.forward || control == c.back);
}

const wchar_t* MediaToolbar::volume_tooltip() noexcept {
    swprintf_s(volumeTip_, L"볼륨 %d%% · M으로 음소거 · 우클릭으로 음성 메뉴",
               volumePercent_);
    return volumeTip_;
}

void MediaToolbar::set_volume(int percent) noexcept {
    percent = std::clamp(percent, 0, 100);
    if (percent == volumePercent_) return;
    volumePercent_ = percent;
    update_tooltip(controls_.volume, volume_tooltip());
}

LONG MediaToolbar::layout(RECT client) noexcept {
    clear_hover();
    const auto px = [&](int dip) { return ui_->px(dip); };
    const LONG width = client.right - client.left;
    const LONG margin = px(8);
    const LONG gap = px(3);
    const LONG compact = px(metrics::compactToolbarControl);
    const LONG action = compact + MulDiv(std::clamp<LONG>(width - px(500), 0, px(160)),
                                         px(metrics::toolbarButton) - compact, px(160));
    const LONG clock = px(118);
    const LONG slider = std::clamp<LONG>(width / 9, px(54), px(94));
    const LONG height = px(metrics::toolbarRow + 2);
    const LONG top = client.bottom - height;
    const LONG controlTop = top + (height - action) / 2;
    const LONG right = client.right - margin;
    LONG x = client.left + margin;
    const auto slot = [&](LONG controlWidth) {
        const RECT area{x, controlTop, x + controlWidth, controlTop + action};
        x += controlWidth + gap;
        return area;
    };

    const auto& c = controls_;
    bounds_ = {client.left, top, client.right, client.bottom};
    const bool overlayVisible = overlay_ && IsWindowVisible(overlay_);
    const struct { HWND window; RECT area; } placements[] = {
        {c.open, slot(action)},
        {c.volume, slot(slider)},
        {c.forward, slot(action)},
        {c.play, slot(action)},
        {c.back, slot(action)},
        {c.timeline, slot(std::max(0L, right - x - clock - 4 * action - 5 * gap))},
        {c.time, slot(clock)},
        {c.subtitles, slot(action)},
        {c.playlist, slot(action)},
        {c.fullscreen, slot(action)},
        {c.settings, slot(action)},
        {overlayVisible ? overlay_ : nullptr, bounds_},
    };
    auto batch = BeginDeferWindowPos(ARRAYSIZE(placements));
    for (const auto& [window, area] : placements) {
        if (!batch) break;
        if (!window) continue;
        batch = DeferWindowPos(batch, window, nullptr, area.left, area.top,
                               area.right - area.left, area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (!batch || !EndDeferWindowPos(batch)) {
        for (const auto& [window, area] : placements) {
            if (window) place(window, area);
        }
    }
    if (overlayVisible) InvalidateRect(overlay_, nullptr, FALSE);
    return bounds_.top;
}

void MediaToolbar::paint(HDC dc) const noexcept {
    paint_toolbar(dc, bounds_, *ui_, {}, true);
}

bool MediaToolbar::draw_button(const DRAWITEMSTRUCT& item) const noexcept {
    if (item.CtlType != ODT_BUTTON || item.hwndItem != controls_.time) return false;
    const auto& colors = ui_->colors();
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool focused = (item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS;
    DWORD_PTR hot{};
    GetWindowSubclass(item.hwndItem, button_mouse, 1, &hot);
    fill(item.hDC, item.rcItem, colors.subtle);
    RECT inset = item.rcItem;
    InflateRect(&inset, -ui_->px(2), -ui_->px(2));
    if (!disabled) {
        pill(item.hDC, inset, pressed ? colors.pressed : hot ? colors.hover : colors.surface);
        if (focused) frame(item.hDC, inset, colors.focus, ui_->px(1));
    }
    wchar_t text[60]{};
    GetWindowTextW(item.hwndItem, text, ARRAYSIZE(text));
    InflateRect(&inset, -ui_->px(5), 0);
    ui_->text(item.hDC, inset, text, Type::caption, disabled ? colors.muted : colors.text,
              DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_END_ELLIPSIS);
    return true;
}

LRESULT MediaToolbar::customize(const NMHDR& item) const noexcept {
    if (item.code != NM_CUSTOMDRAW || (item.hwndFrom != controls_.timeline && item.hwndFrom != controls_.volume))
        return CDRF_DODEFAULT;
    const auto& draw = reinterpret_cast<const NMCUSTOMDRAW&>(item);
    if (draw.dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
    RECT area{}, thumb{}, channel{};
    GetClientRect(item.hwndFrom, &area);
    SendMessageW(item.hwndFrom, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
    SendMessageW(item.hwndFrom, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&channel));
    const auto& colors = ui_->colors();
    fill(draw.hdc, area, colors.subtle);
    const bool enabled = IsWindowEnabled(item.hwndFrom);
    const LONG y = (area.top + area.bottom) / 2;
    const LONG x = (thumb.left + thumb.right) / 2;
    const bool timeline = item.hwndFrom == controls_.timeline;
    const LONG thickness = ui_->px(timeline ? 4 : 3);
    RECT rail{channel.left, y - thickness / 2, channel.right, y - thickness / 2 + thickness};
    pill(draw.hdc, rail, colors.line);
    if (enabled) {
        rail.right = std::clamp(x, rail.left, rail.right);
        if (!IsRectEmpty(&rail)) pill(draw.hdc, rail, colors.accent);
        if (timeline && channel.right > channel.left) {
            LONG last = channel.left;
            const LONG markTop = y - ui_->px(6);
            const LONG markWidth = ui_->px(1);
            for (const auto& chapter : chapterMarks_) {
                const LONG mark = channel.left + MulDiv(chapter.step, channel.right - channel.left, seekSteps_);
                if (mark - last < markWidth || mark >= channel.right) continue;
                fill(draw.hdc, {mark, markTop, mark + markWidth, markTop + ui_->px(3)}, colors.muted);
                last = mark;
            }
        }
        if (timeline && hoverX_ >= 0) {
            const LONG mark = std::clamp(hoverX_, channel.left, channel.right);
            fill(draw.hdc, {mark, y - ui_->px(5), mark + ui_->px(1), y + ui_->px(5)}, colors.muted);
        }
        const LONG radius = ui_->px(GetCapture() == item.hwndFrom ? 6 : 5);
        pill(draw.hdc, {x - radius, y - radius, x + radius, y + radius}, colors.accent);
        if (timeline && loopStartStep_ >= 0 && channel.right > channel.left) {
            const auto mark_x = [&](int step) {
                return channel.left + MulDiv(step, channel.right - channel.left, seekSteps_);
            };
            const LONG first = mark_x(loopStartStep_);
            const LONG width = ui_->px(2);
            const LONG top = y + ui_->px(4), bottom = y + ui_->px(9);
            fill(draw.hdc, {first, top, first + width, bottom}, colors.positive);
            if (loopEndStep_ >= 0) {
                const LONG last = mark_x(loopEndStep_);
                fill(draw.hdc, {last, top, last + width, bottom}, colors.positive);
                fill(draw.hdc, {first, bottom - width, last + width, bottom}, colors.positive);
            }
        }
    }
    if (GetFocus() == item.hwndFrom && !(SendMessageW(item.hwndFrom, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        InflateRect(&area, -ui_->px(1), -ui_->px(2));
        frame(draw.hdc, area, colors.focus, ui_->px(1));
    }
    return CDRF_SKIPDEFAULT;
}

} // namespace fw3::ui
