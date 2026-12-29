#include "classic_clock.hpp"
#include "dashboard_clock.hpp"
#include "Fw3Ui.hpp"
#include "desktop.hpp"
#include "settings.hpp"
#include "profiles.hpp"

#include <shellapi.h>
#include <wtsapi32.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>
#include <span>
#include <utility>
#include <string_view>

namespace {
constexpr UINT64 minuteTicks = 600000000;
constexpr UINT sessionFlags = NOTIFY_FOR_THIS_SESSION;
constexpr UINT surfaceDestroyed = WM_APP + 72;
constexpr UINT coverageChanged = WM_APP + 73;
thread_local HWND eventReceiver{};
thread_local bool coveragePending{};
void CALLBACK coverage_event(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (event == EVENT_OBJECT_LOCATIONCHANGE &&
        (object != OBJID_WINDOW || child != CHILDID_SELF || window != GetForegroundWindow())) return;
    if (eventReceiver && !coveragePending) coveragePending = PostMessageW(eventReceiver, coverageChanged, 0, 0) != FALSE;
}
constexpr UINT_PTR widgetTimer = 1;
using AnimationClock = std::chrono::steady_clock;
enum class DisplayMode { stopped, wallpaper, fullscreen };

struct ClockTime {
    unsigned hour{}, minute{};
    bool operator==(const ClockTime&) const = default;
};

struct TimeSample {
    ClockTime local{};
    ClockDate date{};
    UINT64 utc{};
};
TimeSample sample_time() {
    FILETIME time{};
    GetSystemTimePreciseAsFileTime(&time);
    SYSTEMTIME utc{}, local{};
    FileTimeToSystemTime(&time, &utc);
    if (!SystemTimeToTzSpecificLocalTimeEx(nullptr, &utc, &local)) GetLocalTime(&local);
    return {{local.wHour, local.wMinute}, {local.wYear, local.wMonth, local.wDay, local.wDayOfWeek},
        (static_cast<UINT64>(time.dwHighDateTime) << 32) | time.dwLowDateTime};
}

class App {
public:
    explicit App(HINSTANCE instance) : instance_(instance) {}
    ~App() {
        if (frameTimer_) CloseHandle(frameTimer_);
        if (timer_) CloseHandle(timer_);
    }
    int run(bool background, bool restore = false);

private:
    static LRESULT CALLBACK controller_proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK surface_proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT message(UINT, WPARAM, LPARAM);
    LRESULT command(Command operation, unsigned argument = 0);
    HRESULT show_clock(DisplayMode mode, unsigned monitor);
    unsigned upgrade_state() const;
    void register_restart() const;
    void exit_fullscreen();
    HRESULT attach(std::span<const DisplayMonitor> monitors = {});
    void detach();
    HRESULT start(std::span<const DisplayMonitor> monitors);
    void stop();
    void resync(bool repaint);
    void schedule_clock(UINT64 utc);
    void schedule_frame();
    void tick();
    void tick_frame();
    unsigned refresh_widget_feeds();
    void paint_board(HWND window, HDC dc, RECT clip, bool countFrame = true);
    void draw(float phase, unsigned changes = ~0u);

    HINSTANCE instance_{};
    HWND controller_{}, surface_{};
    HWINEVENTHOOK foregroundHook_{}, boundsHook_{};
    DWORD watchedThread_{};
    RECT outputBounds_{};
    bool covered_{}, suspended_{};
    float boardPhase_{1};
    bool update_coverage();
    void stop_watching();
    HANDLE timer_{}, frameTimer_{};
    Preferences preferences_;
    WidgetFeeds widgetFeeds_;
    SystemUsage previousSystem_{};
    bool paintingMeters_{}, paintingClassicStep_{}, classicStepValid_{};
    SettingsWindow settings_;
    TimeSample current_{};
    ClockTime previous_{};
    AnimationClock::time_point flipStart_{}, nextFrame_{};
    std::chrono::nanoseconds flipLength_{};
    unsigned frameIntervals_{};
    unsigned transitions_{}, presents_{}, displayed_{};
    unsigned attachedMonitor_{};
    DisplayMode mode_ = DisplayMode::stopped;
    std::wstring fullscreenMonitorId_;
    bool resumeWallpaper_{}, animating_{}, locked_{}, registeredSession_{};
    HRESULT lastError_ = S_OK, lastPresent_ = S_OK;
    UINT taskbarCreated_{};
};

HRESULT App::attach(std::span<const DisplayMonitor> monitors) {
    const bool fullscreen = mode_ == DisplayMode::fullscreen;
    const auto layer = fullscreen ? DesktopLayer{nullptr, HWND_TOP, false} : find_desktop_layer();
    if (!fullscreen && !layer.parent) return HRESULT_FROM_WIN32(ERROR_NOT_READY);
    std::vector<DisplayMonitor> detected;
    if (monitors.empty()) {
        detected = desktop_monitors();
        monitors = detected;
    }
    if (monitors.empty()) return HRESULT_FROM_WIN32(ERROR_NOT_READY);
    const auto& monitorId = fullscreen && !fullscreenMonitorId_.empty() ? fullscreenMonitorId_ : preferences_.monitorId;
    auto selected = std::find_if(monitors.begin(), monitors.end(), [&](const DisplayMonitor& monitor) {
        return monitor.id == monitorId;
    });
    if (selected == monitors.end()) selected = monitors.begin();
    const auto& bounds = selected->bounds;

    // A child must share the Explorer window's DPI-awareness context.
    const auto oldDpi = layer.parent ? SetThreadDpiAwarenessContext(GetWindowDpiAwarenessContext(layer.parent)) : nullptr;
    POINT position{bounds.left, bounds.top};
    if (layer.parent) MapWindowPoints(HWND_DESKTOP, layer.parent, &position, 1);
    const auto width = bounds.right - bounds.left;
    const auto height = bounds.bottom - bounds.top;
    const DWORD exStyle = fullscreen ? WS_EX_APPWINDOW : WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW |
        WS_EX_TRANSPARENT | (layer.raised ? WS_EX_LAYERED : 0);
    surface_ = CreateWindowExW(exStyle, surfaceClass, fullscreen ? L"FW3 Wallpaper · 플립 시계" : L"FW3 Wallpaper",
        WS_POPUP | WS_CLIPSIBLINGS, position.x, position.y,
        width, height, nullptr, nullptr, instance_, this);
    const DWORD createError = GetLastError();
    HRESULT parentResult = S_OK;
    if (surface_ && layer.parent) {
        SetWindowLongPtrW(surface_, GWL_STYLE, WS_CHILD | WS_CLIPSIBLINGS);
        SetLastError(ERROR_SUCCESS);
        if (!SetParent(surface_, layer.parent) && GetLastError())
            parentResult = HRESULT_FROM_WIN32(GetLastError());
    }
    if (oldDpi) SetThreadDpiAwarenessContext(oldDpi);
    if (!surface_) return createError ? HRESULT_FROM_WIN32(createError) : E_HANDLE;
    if (FAILED(parentResult)) { detach(); return parentResult; }
    if (layer.raised && !SetLayeredWindowAttributes(surface_, 0, 255, LWA_ALPHA)) {
        const auto error = HRESULT_FROM_WIN32(GetLastError());
        detach();
        return error;
    }
    if (!clock_art_ready()) { detach(); return E_FAIL; }
    if (!SetWindowPos(surface_, layer.after, position.x, position.y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW)) {
        const auto error = HRESULT_FROM_WIN32(GetLastError());
        detach();
        return error;
    }
    outputBounds_ = bounds;
    attachedMonitor_ = static_cast<unsigned>(selected - monitors.begin()) + 1;
    return S_OK;
}

void App::stop_watching() {
    if (boundsHook_) UnhookWinEvent(std::exchange(boundsHook_, nullptr));
    if (foregroundHook_) UnhookWinEvent(std::exchange(foregroundHook_, nullptr));
    watchedThread_ = 0;
    eventReceiver = nullptr;
    coveragePending = false;
    covered_ = false;
}

bool App::update_coverage() {
    if (mode_ != DisplayMode::wallpaper || !surface_) return false;
    eventReceiver = controller_;
    if (!foregroundHook_) foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
        nullptr, coverage_event, 0, 0, WINEVENT_OUTOFCONTEXT);
    HWND foreground = GetForegroundWindow();
    DWORD pid{};
    DWORD thread = foreground ? GetWindowThreadProcessId(foreground, &pid) : 0;
    if (pid == GetCurrentProcessId()) thread = 0;
    if (thread != watchedThread_) {
        if (boundsHook_) UnhookWinEvent(std::exchange(boundsHook_, nullptr));
        watchedThread_ = thread;
        if (thread) boundsHook_ = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE,
            nullptr, coverage_event, pid, thread, WINEVENT_OUTOFCONTEXT);
    }
    RECT rect{};
    wchar_t cls[64]{};
    if (foreground) GetClassNameW(foreground, cls, ARRAYSIZE(cls));
    const std::wstring_view type(cls);
    const bool candidate = thread && foreground != GetShellWindow() && type != L"Progman" && type != L"WorkerW" &&
        type != L"Shell_TrayWnd" && type != L"Shell_SecondaryTrayWnd" && IsWindowVisible(foreground) &&
        !IsIconic(foreground) && GetClientRect(foreground, &rect);
    if (candidate) MapWindowPoints(foreground, nullptr, reinterpret_cast<POINT*>(&rect), 2);
    const bool covered = candidate && rect.left <= outputBounds_.left && rect.top <= outputBounds_.top &&
        rect.right >= outputBounds_.right && rect.bottom >= outputBounds_.bottom;
    if (covered && !covered_) {
        animating_ = false;
        CancelWaitableTimer(timer_);
        CancelWaitableTimer(frameTimer_);
        KillTimer(controller_, widgetTimer);
        widgetFeeds_.pause();
    }
    covered_ = covered;
    return covered;
}

void App::detach() {
    stop_watching();
    attachedMonitor_ = 0;
    if (const HWND window = std::exchange(surface_, nullptr)) DestroyWindow(window);
}

HRESULT App::start(std::span<const DisplayMonitor> monitors) {
    if (surface_) return S_OK;
    lastError_ = attach(monitors);
    if (FAILED(lastError_)) return lastError_;
    resync(true);
    return lastError_;
}

void App::stop() {
    mode_ = DisplayMode::stopped;
    resumeWallpaper_ = false;
    fullscreenMonitorId_.clear();
    animating_ = false;
    CancelWaitableTimer(timer_);
    CancelWaitableTimer(frameTimer_);
    KillTimer(controller_, widgetTimer);
    widgetFeeds_.pause();
    detach();
}

void App::schedule_clock(UINT64 utc) {
    CancelWaitableTimer(frameTimer_);
    LARGE_INTEGER due{};
    due.QuadPart = static_cast<LONGLONG>((utc / minuteTicks + 1) * minuteTicks);
    const auto& layout = preferences_.widgets;
    if (surface_ && !layout.shows(Widget::clock) && !layout.minute_board()) {
        UINT64 boundary = UINT64_MAX;
        const auto minute = utc / minuteTicks;
        if (layout.shows(Widget::meeting)) boundary = (minute / 60 + 1) * 60 * minuteTicks;
        if (layout.shows(Widget::sun)) {
            const auto delay = widgetFeeds_.data().weather.next_sun_minutes(minute);
            if (delay) boundary = std::min(boundary, (minute + delay) * minuteTicks);
        }
        if (layout.date_board()) {
            using namespace std::chrono;
            SYSTEMTIME local{}, midnight{}, nextUtc{};
            GetLocalTime(&local);
            const year_month_day next{sys_days(year(local.wYear) / month(local.wMonth) / day(local.wDay)) + days(1)};
            midnight.wYear = static_cast<WORD>(static_cast<int>(next.year()));
            midnight.wMonth = static_cast<WORD>(static_cast<unsigned>(next.month()));
            midnight.wDay = static_cast<WORD>(static_cast<unsigned>(next.day()));
            FILETIME file{};
            UINT64 nextDate = static_cast<UINT64>(due.QuadPart);
            if (TzSpecificLocalTimeToSystemTimeEx(nullptr, &midnight, &nextUtc) && SystemTimeToFileTime(&nextUtc, &file)) {
                const auto ticks = (static_cast<UINT64>(file.dwHighDateTime) << 32) | file.dwLowDateTime;
                if (ticks > utc) nextDate = ticks;
            }
            boundary = std::min(boundary, nextDate);
        }
        if (boundary == UINT64_MAX) { CancelWaitableTimer(timer_); return; }
        due.QuadPart = static_cast<LONGLONG>(boundary);
    }
    if (!SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE))
        lastError_ = HRESULT_FROM_WIN32(GetLastError());
}

void App::schedule_frame() {
    using namespace std::chrono;
    const auto now = AnimationClock::now();
    const auto elapsed = duration_cast<nanoseconds>(now - flipStart_);
    // Divide the requested duration into equal intervals. Late wakeups skip
    // expired slots and the last slot always lands at the requested end time.
    const auto slot = std::min<nanoseconds::rep>(frameIntervals_, elapsed * frameIntervals_ / flipLength_ + 1);
    nextFrame_ = flipStart_ + ceil<AnimationClock::duration>(
        nanoseconds((flipLength_.count() * slot + frameIntervals_ - 1) / frameIntervals_));
    using TimerTick = duration<LONGLONG, std::ratio<1, 10000000>>;
    LARGE_INTEGER relative{};
    relative.QuadPart = -std::max<LONGLONG>(1, ceil<TimerTick>(nextFrame_ - now).count());
    if (!SetWaitableTimer(frameTimer_, &relative, 0, nullptr, nullptr, FALSE)) {
        lastError_ = HRESULT_FROM_WIN32(GetLastError());
        animating_ = false;
        draw(1.0f);
        schedule_clock(sample_time().utc);
    }
}

void App::paint_board(HWND window, HDC dc, RECT clip, bool countFrame) {
    RECT client{};
    if (!GetClientRect(window, &client) || IsRectEmpty(&client) || !current_.date.year) return;
    const auto& layout = preferences_.widgets;
    if (IsRectEmpty(&clip)) return;
    if (!layout.grid) {
        lastPresent_ = paint_classic_clock(dc, client, clip, previous_.hour * 60 + previous_.minute,
            current_.local.hour * 60 + current_.local.minute, boardPhase_, preferences_.clock.flags, current_.date, preferences_.clock.frameRate)
            ? S_OK : E_FAIL;
        classicStepValid_ = paintingClassicStep_ && SUCCEEDED(lastPresent_);
        ++presents_;
        if (SUCCEEDED(lastPresent_)) ++displayed_;
        return;
    }
    lastPresent_ = S_OK;
    const float renderScale = std::min(1.f, 1920.f / static_cast<float>(std::max(client.right, client.bottom)));
    for (unsigned i = 0; i < layout.visible_count(); ++i) {
        const auto tile = widget_tile(client, i, layout.focus != Widget::empty);
        RECT region{};
        if (!IntersectRect(&region, &clip, &tile) || !RectVisible(dc, &region)) continue;
        if (layout.visible_widget(i) == Widget::clock) {
            const auto face = dashboard_clock_face(client, i, layout, preferences_.clock.flags);
            RECT faceClip{};
            IntersectRect(&faceClip, &region, &face);
            if (EqualRect(&region, &faceClip)) continue;
        }
        const int targetWidth = region.right - region.left, targetHeight = region.bottom - region.top;
        const int w = static_cast<int>(std::ceil(renderScale * targetWidth));
        const int h = static_cast<int>(std::ceil(renderScale * targetHeight));
        // Rasterize in system memory. GDI+ drawing directly onto a redirected desktop DC
        // can repeatedly read back the window surface for antialiasing and blending.
        const auto bytes = static_cast<size_t>(w) * h * sizeof(DWORD);
        auto* pixels = static_cast<BYTE*>(VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!pixels) { lastPresent_ = E_OUTOFMEMORY; break; }
        {
            Gdiplus::Bitmap image(w, h, w * 4, PixelFormat32bppRGB, pixels);
            Gdiplus::Graphics graphics(&image);
            graphics.ScaleTransform(static_cast<float>(w) / targetWidth, static_cast<float>(h) / targetHeight);
            graphics.TranslateTransform(-static_cast<float>(region.left), -static_cast<float>(region.top));
            paint_widget_board(graphics, client.right, client.bottom, layout, widgetFeeds_.data(), current_.date,
                               current_.local.hour * 60 + current_.local.minute, preferences_.clock.flags, 1u << i);
            graphics.Flush(Gdiplus::FlushIntentionSync);
            if (graphics.GetLastStatus() != Gdiplus::Ok) lastPresent_ = E_FAIL;
        }
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
        const int copied = StretchDIBits(dc, region.left, region.top, targetWidth, targetHeight, 0, 0, w, h,
                                         pixels, &info, DIB_RGB_COLORS, SRCCOPY);
        VirtualFree(pixels, 0, MEM_RELEASE);
        if (copied == -1) lastPresent_ = E_FAIL;
    }
    for (unsigned i = 0; i < layout.visible_count(); ++i) {
        if (layout.visible_widget(i) != Widget::clock) continue;
        const auto face = dashboard_clock_face(client, i, layout, preferences_.clock.flags);
        if (RectVisible(dc, &face) && !paint_dashboard_clock(dc, face, clip, previous_.hour * 60 + previous_.minute,
                current_.local.hour * 60 + current_.local.minute, boardPhase_, preferences_.clock.flags))
            lastPresent_ = E_FAIL;
    }
    if (countFrame) {
        ++presents_;
        if (SUCCEEDED(lastPresent_)) ++displayed_;
    }
}

void App::draw(float phase, unsigned changes) {
    if (!surface_) return;
    const float previousPhase = std::exchange(boardPhase_, phase);
    RECT board{};
    GetClientRect(surface_, &board);
    const auto& layout = preferences_.widgets;
    if (!layout.grid) {
        if (changes == widget_bit(Widget::clock)) {
            paintingClassicStep_ = !GetUpdateRect(surface_, nullptr, FALSE);
            board = classic_clock_step(board, previous_.hour * 60 + previous_.minute,
                current_.local.hour * 60 + current_.local.minute, preferences_.clock.flags,
                paintingClassicStep_ && classicStepValid_ ? previousPhase : 1.f, phase);
        }
        InvalidateRect(surface_, &board, FALSE);
    } else {
        for (unsigned i = 0; i < layout.visible_count(); ++i) {
            if (!(changes & widget_bit(layout.visible_widget(i)))) continue;
            auto tile = widget_tile(board, i, layout.focus != Widget::empty);
            if (changes == widget_bit(Widget::system) && tile.right > tile.left && tile.bottom > tile.top) {
                const auto scale = std::min(1.f, 1920.f / std::max(board.right, board.bottom));
                invalidate_system_meters(surface_, tile, widget_card(i, static_cast<float>(board.right), static_cast<float>(board.bottom),
                    layout.focus != Widget::empty), scale, previousSystem_, widgetFeeds_.data().system);
                paintingMeters_ = true;
                continue;
            }
            if (changes == widget_bit(Widget::clock)) {
                const auto face = dashboard_clock_face(board, i, layout, preferences_.clock.flags);
                tile = dashboard_clock_change(face, previous_.hour * 60 + previous_.minute,
                                              current_.local.hour * 60 + current_.local.minute, preferences_.clock.flags, previousPhase, phase);
            }
            InvalidateRect(surface_, &tile, FALSE);
        }
    }
    UpdateWindow(surface_);
    paintingMeters_ = paintingClassicStep_ = false;
}

unsigned App::refresh_widget_feeds() {
    previousSystem_ = widgetFeeds_.data().system;
    const unsigned changed = widgetFeeds_.refresh(preferences_.widgets, preferences_.weatherCity);
    const auto delay = widgetFeeds_.next_update_ms(preferences_.widgets);
    if (delay) SetCoalescableTimer(controller_, widgetTimer, delay, nullptr, 100);
    else KillTimer(controller_, widgetTimer);
    if (changed) settings_.refresh_widget_preview(changed);
    return changed;
}

void App::resync(bool repaint) {
    if (mode_ == DisplayMode::stopped || locked_ || suspended_) return;
    if (!surface_) {
        lastError_ = attach();
        if (FAILED(lastError_)) {
            schedule_clock(sample_time().utc);
            return;
        }
        repaint = true;
    }
    if (update_coverage()) return;
    const auto now = sample_time();
    const bool changed = now.local != current_.local ||
        (((preferences_.clock.flags & calendarOptions) || preferences_.widgets.date_board()) &&
            now.date != current_.date);
    current_ = now;
    previous_ = current_.local;
    const bool interrupted = std::exchange(animating_, false);
    const unsigned widgetsChanged = refresh_widget_feeds();
    if (repaint || changed || interrupted) draw(1.0f);
    else if (widgetsChanged) draw(1.0f, widgetsChanged);
    schedule_clock(now.utc);
}

void App::tick() {
    if (mode_ == DisplayMode::stopped || locked_ || suspended_) return;
    if (covered_) return;
    if (!surface_) { resync(true); return; }

    const auto now = sample_time();
    // A fall-back transition can repeat the same wall-clock hour while the UTC meeting strip changes.
    if (now.utc / minuteTicks == current_.utc / minuteTicks && now.local == current_.local && now.date == current_.date) {
        schedule_clock(now.utc);
        return;
    }
    const bool dateChanged = now.date != current_.date;
    const bool meetingChanged = now.utc / (60 * minuteTicks) != current_.utc / (60 * minuteTicks);
    const auto& weather = widgetFeeds_.data().weather;
    const bool sunChanged = preferences_.widgets.shows(Widget::sun) &&
        weather.sun_marker(now.utc / minuteTicks) != weather.sun_marker(current_.utc / minuteTicks);
    const auto changed = preferences_.widgets.visible_mask() & (WidgetLayout::minuteWidgets |
        (sunChanged ? widget_bit(Widget::sun) : 0u) |
        (dateChanged ? WidgetLayout::dateWidgets : 0u) | (meetingChanged ? widget_bit(Widget::meeting) : 0u));
    settings_.refresh_widget_preview(changed | widget_bit(Widget::clock));
    if (!preferences_.widgets.shows(Widget::clock)) {
        current_ = now;
        if (changed) draw(1.0f, changed);
        schedule_clock(now.utc);
        return;
    }
    const bool adjacent = now.utc / minuteTicks == current_.utc / minuteTicks + 1;
    const unsigned former = current_.local.hour * 60 + current_.local.minute;
    const unsigned newer = now.local.hour * 60 + now.local.minute;
    previous_ = current_.local;
    current_ = now;
    if (!adjacent || (former + 1) % 1440 != newer) {
        draw(1.0f);
        schedule_clock(now.utc);
        return;
    }

    ++transitions_;
    animating_ = true;
    flipStart_ = AnimationClock::now();
    const auto& clock = preferences_.clock;
    flipLength_ = std::chrono::milliseconds(clock.flipMs);
    frameIntervals_ = std::max(1u, clock.flipMs * clock.frameRate / 1000);
    draw(0.0f, dateChanged ? ~0u : widget_bit(Widget::clock) | changed);
    if (surface_) schedule_frame();
    else schedule_clock(now.utc);
}

void App::tick_frame() {
    if (locked_ || !animating_ || !surface_) return;
    const auto now = AnimationClock::now();
    if (now < nextFrame_) { schedule_frame(); return; }
    const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - flipStart_);
    const bool finished = elapsed >= flipLength_;
    draw(std::min(1.0f, static_cast<float>(elapsed.count()) / static_cast<float>(flipLength_.count())), widget_bit(Widget::clock));
    if (finished || !surface_) {
        animating_ = false;
        schedule_clock(sample_time().utc);
    } else {
        schedule_frame();
    }
}

HRESULT App::show_clock(DisplayMode mode, unsigned monitor) {
    if (locked_) return HRESULT_FROM_WIN32(ERROR_LOCK_VIOLATION);
    const auto previousMode = mode_;
    const bool fullscreen = mode == DisplayMode::fullscreen;
    auto& monitorId = fullscreen ? fullscreenMonitorId_ : preferences_.monitorId;
    auto previousMonitor = monitorId;
    std::vector<DisplayMonitor> displays;
    if (monitor) {
        displays = desktop_monitors();
        if (monitor > displays.size()) return E_INVALIDARG;
        monitorId = displays[monitor - 1].id;
    }
    if (mode != previousMode || monitorId != previousMonitor) detach();
    mode_ = mode;
    const auto hr = start(displays);
    if (FAILED(hr)) {
        monitorId = std::move(previousMonitor);
        if (previousMode == DisplayMode::stopped) {
            stop();
        } else {
            detach();
            mode_ = previousMode;
            resync(true);
            if (previousMode == DisplayMode::fullscreen && surface_) SetForegroundWindow(surface_);
        }
    } else if (fullscreen) {
        if (previousMode != mode) resumeWallpaper_ = previousMode == DisplayMode::wallpaper;
        SetForegroundWindow(surface_);
    } else {
        resumeWallpaper_ = false;
        fullscreenMonitorId_.clear();
        if (previousMonitor != monitorId) preferences_.save();
    }
    settings_.refresh_monitors();
    settings_.refresh();
    register_restart();
    return hr;
}

unsigned App::upgrade_state() const {
    const bool wallpaper = mode_ == DisplayMode::wallpaper || resumeWallpaper_;
    const bool settings = settings_.visible() || mode_ == DisplayMode::fullscreen;
    return (wallpaper ? restoreWallpaper : 0) | (settings ? restoreSettings : 0);
}

void App::register_restart() const {
    const auto state = upgrade_state();
    const wchar_t* args = state & restoreWallpaper
        ? (state & restoreSettings ? L"--resume-with-settings" : L"--resume-background") : L"";
    RegisterApplicationRestart(args, RESTART_NO_CRASH | RESTART_NO_HANG);
}

void App::exit_fullscreen() {
    if (mode_ != DisplayMode::fullscreen) return;
    const bool resume = resumeWallpaper_;
    stop();
    if (resume) {
        mode_ = DisplayMode::wallpaper;
        resync(true);
    }
    settings_.refresh_monitors();
    settings_.refresh();
    command(Command::exitIfIdle);
}

LRESULT App::command(Command operation, unsigned argument) {
    switch (operation) {
    case Command::start: return show_clock(DisplayMode::wallpaper, argument);
    case Command::fullscreen: return show_clock(DisplayMode::fullscreen, argument);
    case Command::exitFullscreen: exit_fullscreen(); return S_OK;
    case Command::fullscreenActive: return mode_ == DisplayMode::fullscreen;
    case Command::stop:
        stop();
        settings_.refresh();
        command(Command::exitIfIdle);
        return S_OK;
    case Command::show: {
        const bool shown = settings_.show(instance_, controller_, preferences_, widgetFeeds_.data());
        if (shown) register_restart();
        return shown ? S_OK : E_FAIL;
    }
    case Command::quit:
        PostMessageW(controller_, WM_CLOSE, 0, 0);
        return S_OK;
    case Command::covered: return covered_;
    case Command::active: return mode_ != DisplayMode::stopped;
    case Command::presents: return presents_;
    case Command::displayed: return displayed_;
    case Command::transitions: return transitions_;
    case Command::animating: return animating_;
    case Command::surface: return reinterpret_cast<LRESULT>(surface_);
    case Command::lastError: return lastError_;
    case Command::lastPresent: return lastPresent_;
    case Command::minuteKey: {
        const auto time = mode_ != DisplayMode::stopped && !preferences_.widgets.shows(Widget::clock) &&
            !preferences_.widgets.minute_board() ? sample_time().local : current_.local;
        return time.hour * 60 + time.minute;
    }
    case Command::monitor: return attachedMonitor_;
    case Command::clockOptions: return preferences_.clock.packed();
    case Command::upgradeState: return upgrade_state();
    case Command::widgetLayout: return preferences_.widgets.packed();
    case Command::setWidgetLayout: {
        WidgetLayout layout;
        if (!WidgetLayout::unpack(argument, layout)) return E_INVALIDARG;
        const auto previous = preferences_.widgets;
        preferences_.widgets = layout;
        const bool saved = previous == layout || preferences_.save();
        if (!saved) preferences_.widgets = previous;
        settings_.refresh_widgets();
        if (saved) resync(true);
        return saved ? S_OK : E_FAIL;
    }
    case Command::exitIfIdle:
        if (mode_ == DisplayMode::stopped && !settings_.visible()) PostMessageW(controller_, WM_CLOSE, 0, 0);
        else register_restart();
        return S_OK;
    case Command::setClockOptions: {
        const unsigned mask = (argument >> 8) & clockFlags;
        const unsigned flipMs = argument >> 16;
        const unsigned rateCode = (argument >> frameRateShift) & 0xfu;
        const unsigned frameRate = frame_rate_from_code(rateCode);
        if ((argument & 0xf000u) || ((argument & clockFlags) & ~mask) || (rateCode && !frameRate) ||
            (flipMs && (flipMs < minimumFlipMs || flipMs > maximumFlipMs))) return E_INVALIDARG;
        const auto previous = preferences_.clock;
        preferences_.clock.flags = (previous.flags & ~mask) | (argument & mask);
        if (flipMs) preferences_.clock.flipMs = flipMs;
        if (frameRate) preferences_.clock.frameRate = frameRate;
        if (preferences_.clock.packed() != previous.packed() && !preferences_.save()) {
            preferences_.clock = previous;
            settings_.refresh_clock_options();
            return E_FAIL;
        }
        if (preferences_.clock.flags != previous.flags) resync(true);
        settings_.refresh_clock_options();
        return S_OK;
    }
    default: return E_INVALIDARG;
    }
}

LRESULT App::message(UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == controlMessage) return command(static_cast<Command>(wp), static_cast<unsigned>(lp));
    if (msg == taskbarCreated_ && taskbarCreated_ && mode_ == DisplayMode::wallpaper && !locked_) {
        if (!surface_ || !IsWindow(surface_)) { detach(); resync(true); }
        return 0;
    }
    switch (msg) {
    case coverageChanged: {
        coveragePending = false;
        const bool wasCovered = covered_;
        if (!update_coverage() && wasCovered) resync(true);
        return 0;
    }
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION:
        if (wp) SendMessageW(controller_, WM_CLOSE, 0, 0);
        return 0;
    case WM_COPYDATA: {
        const auto* request = reinterpret_cast<const COPYDATASTRUCT*>(lp);
        if (request && request->dwData == profiles::message) {
            if (!request->lpData || request->cbData != sizeof(profiles::Request)) return 1 + ERROR_INVALID_DATA;
            profiles::Request profile;
            memcpy(&profile, request->lpData, sizeof(profile));
            auto layout = preferences_.widgets;
            auto monitor = preferences_.monitorId;
            if (profile.action == profiles::Action::save && monitor.empty()) {
                const auto monitors = desktop_monitors();
                if (!monitors.empty()) monitor = monitors.front().id;
            }
            const auto error = profiles::execute(profile, layout, monitor);
            if (error || profile.action != profiles::Action::load) return 1 + error;
            const bool move = monitor != preferences_.monitorId;
            std::swap(preferences_.monitorId, monitor);
            std::swap(preferences_.widgets, layout);
            if (!preferences_.save()) {
                std::swap(preferences_.monitorId, monitor);
                std::swap(preferences_.widgets, layout);
                return 1 + ERROR_WRITE_FAULT;
            }
            if (move && mode_ == DisplayMode::wallpaper) detach();
            resync(true);
            settings_.refresh_monitors();
            settings_.refresh_widgets();
            return 1;
        }
        if (!request || request->dwData != weatherCityCopyData || !request->lpData ||
            request->cbData < sizeof(wchar_t) || request->cbData > (maxWeatherCity + 1) * sizeof(wchar_t) ||
            request->cbData % sizeof(wchar_t)) return FALSE;
        const auto* chars = static_cast<const wchar_t*>(request->lpData);
        auto city = std::wstring_view(chars, request->cbData / sizeof(wchar_t) - 1);
        if (chars[city.size()] != L'\0') return FALSE;
        while (!city.empty() && city.front() == L' ') city.remove_prefix(1);
        while (!city.empty() && city.back() == L' ') city.remove_suffix(1);
        if (!valid_weather_city(city)) return FALSE;
        auto previous = preferences_.weatherCity;
        if (city == previous) return TRUE;
        preferences_.weatherCity = city;
        if (!preferences_.save()) {
            preferences_.weatherCity = std::move(previous);
            return FALSE;
        }
        settings_.refresh_weather_city();
        resync(true);
        return TRUE;
    }
    case WM_TIMER:
        if (wp == widgetTimer && !locked_ && !covered_ && !suspended_ && mode_ != DisplayMode::stopped) {
            const unsigned changed = refresh_widget_feeds();
            if (changed) draw(animating_ ? boardPhase_ : 1.0f, changed);
            return 0;
        }
        break;
    case WM_TIMECHANGE: resync(true); return 0;
    case WM_DISPLAYCHANGE: {
        if (mode_ != DisplayMode::stopped && !locked_) {
            const bool focused = mode_ == DisplayMode::fullscreen && GetForegroundWindow() == surface_;
            detach();
            resync(true);
            if (focused && surface_) SetForegroundWindow(surface_);
        }
        settings_.refresh_monitors();
        return 0;
    }
    case WM_POWERBROADCAST:
        if (wp == PBT_APMSUSPEND) {
            suspended_ = true;
            animating_ = false;
            CancelWaitableTimer(timer_);
            CancelWaitableTimer(frameTimer_);
            KillTimer(controller_, widgetTimer);
            widgetFeeds_.pause();
        }
        if (wp == PBT_APMRESUMEAUTOMATIC) { suspended_ = false; resync(true); }
        return TRUE;
    case WM_WTSSESSION_CHANGE:
        if (wp == WTS_SESSION_LOCK) {
            locked_ = true;
            animating_ = false;
            CancelWaitableTimer(timer_);
            CancelWaitableTimer(frameTimer_);
            KillTimer(controller_, widgetTimer);
            widgetFeeds_.pause();
        } else if (wp == WTS_SESSION_UNLOCK) {
            locked_ = false;
            resync(true);
        }
        return 0;
    case surfaceDestroyed:
        if (mode_ != DisplayMode::stopped && !locked_ && !surface_) { detach(); resync(true); }
        return 0;
    case WM_CLOSE:
        stop();
        if (registeredSession_) WTSUnRegisterSessionNotification(controller_);
        DestroyWindow(controller_);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(controller_, msg, wp, lp);
}

LRESULT CALLBACK App::controller_proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        app->controller_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    return app ? app->message(msg, wp, lp) : DefWindowProcW(window, msg, wp, lp);
}

LRESULT CALLBACK App::surface_proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (app && app->mode_ == DisplayMode::fullscreen) {
        if (msg == WM_CLOSE || (msg == WM_KEYDOWN && wp == VK_ESCAPE)) {
            app->exit_fullscreen();
            return 0;
        }
    } else {
        if (msg == WM_NCHITTEST) return HTTRANSPARENT;
        if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        struct Damage { RGNDATAHEADER header; RECT boxes[80]; } damage{};
        if (app && app->paintingMeters_) {
            const HRGN region = CreateRectRgn(0, 0, 0, 0);
            if (region && GetUpdateRgn(window, region, FALSE) == COMPLEXREGION &&
                !GetRegionData(region, sizeof(damage), reinterpret_cast<RGNDATA*>(&damage))) damage.header.nCount = 0;
            if (region) DeleteObject(region);
        }
        PAINTSTRUCT ps{};
        const HDC dc = BeginPaint(window, &ps);
        if (app && !app->covered_ && !app->locked_ && !app->suspended_) {
            if (!damage.header.nCount || damage.header.nCount > std::size(damage.boxes)) app->paint_board(window, dc, ps.rcPaint);
            else {
                HRESULT result = S_OK;
                for (DWORD i = 0; i < damage.header.nCount; ++i) {
                    app->paint_board(window, dc, damage.boxes[i], false);
                    if (FAILED(app->lastPresent_)) result = app->lastPresent_;
                }
                app->lastPresent_ = result;
                ++app->presents_;
                if (SUCCEEDED(result)) ++app->displayed_;
            }
        }
        EndPaint(window, &ps);
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        if (app && app->surface_ == window) {
            app->surface_ = nullptr;
            PostMessageW(app->controller_, surfaceDestroyed, 0, 0);
        }
    }
    return DefWindowProcW(window, msg, wp, lp);
}

int App::run(bool background, bool restore) {
    timer_ = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    if (!timer_) return 1;
    frameTimer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                        TIMER_MODIFY_STATE | SYNCHRONIZE);
    if (!frameTimer_) frameTimer_ = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    if (!frameTimer_) return 1;
    WNDCLASSW wc{};
    wc.hInstance = instance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = surfaceClass;
    wc.lpfnWndProc = surface_proc;
    if (!RegisterClassW(&wc)) return 1;
    wc.lpszClassName = controlClass;
    wc.lpfnWndProc = controller_proc;
    if (!RegisterClassW(&wc)) return 1;
    preferences_.load();
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    controller_ = CreateWindowExW(WS_EX_TOOLWINDOW, controlClass, L"", WS_POPUP,
        0, 0, 0, 0, nullptr, nullptr, instance_, this);
    if (!controller_) return 1;
    fw3::ui::prepare_window(controller_, nullptr, SW_HIDE);
    registeredSession_ = WTSRegisterSessionNotification(controller_, sessionFlags) != FALSE;
    if (restore && FAILED(show_clock(DisplayMode::wallpaper, 0)) && background) {
        SendMessageW(controller_, WM_CLOSE, 0, 0);
        return 1;
    }
    if (!background && FAILED(static_cast<HRESULT>(command(Command::show)))) {
        SendMessageW(controller_, WM_CLOSE, 0, 0);
        return 1;
    }

    int result = 0;
    bool running = true;
    const HANDLE timers[]{timer_, frameTimer_};
    while (running) {
        const DWORD status = MsgWaitForMultipleObjects(ARRAYSIZE(timers), timers, FALSE, INFINITE, QS_ALLINPUT);
        if (status == WAIT_OBJECT_0) tick();
        else if (status == WAIT_OBJECT_0 + 1) tick_frame();
        else if (status != WAIT_OBJECT_0 + ARRAYSIZE(timers)) { result = 1; break; }
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { running = false; break; }
            const HWND root = GetAncestor(msg.hwnd, GA_ROOT);
            if (root && root != controller_ && root != surface_ && IsDialogMessageW(root, &msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    stop();
    return result;
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int) {
    // WinMain receives the raw tail. The shared launcher quotes even a single switch.
    std::wstring_view commandLine(args);
    if (commandLine.size() >= 2 && commandLine.front() == L'"' && commandLine.back() == L'"')
        commandLine = commandLine.substr(1, commandLine.size() - 2);
    const bool background = commandLine == L"--controller" || commandLine == L"--resume-background";
    const bool restore = commandLine == L"--resume-background" || commandLine == L"--resume-with-settings";
    const HANDLE instanceMutex = CreateMutexW(nullptr, FALSE, L"Local\\FW3.Wallpaper.Instance.v1");
    if (!instanceMutex) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        const HWND existing = FindWindowW(controlClass, nullptr);
        if (existing && !background) {
            DWORD_PTR ignored{};
            SendMessageTimeoutW(existing, controlMessage, static_cast<WPARAM>(Command::show),
                0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 3000, &ignored);
        }
        CloseHandle(instanceMutex);
        return existing ? 0 : 1;
    }
    App app(instance);
    const int result = app.run(background, restore);
    CloseHandle(instanceMutex);
    return result;
}
