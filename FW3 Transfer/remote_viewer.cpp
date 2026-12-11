#include "remote_viewer.hpp"
#include "remote_link_quality.hpp"
#include "remote_games.hpp"
#include "remote_clipboard.hpp"

#include "remote_audio.hpp"
#include "remote_capture.hpp"
#include "remote_decoder.hpp"
#include "remote_fps_meter.hpp"
#include "remote_gamepad_win.hpp"
#include "remote_input.hpp"
#include "remote_incoming_frames.hpp"
#include "remote_playout.hpp"
#include "remote_presenter.hpp"
#include "remote_tls.hpp"
#include "transfer.hpp"
#include "wait_stop.hpp"

#include <windowsx.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <imm.h>
#include <propkey.h>
#include <propsys.h>
#include <shellapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>

namespace fw3::transfer::remote {
namespace {

using namespace std::chrono_literals;
constexpr wchar_t viewerClass[] = L"FW3TransferRemoteViewer";
constexpr wchar_t toolbarClass[] = L"FW3TransferRemoteToolbar";
constexpr UINT finished = WM_APP + 1;
constexpr UINT cursorChanged = WM_APP + 3;
constexpr UINT videoRateInitialized = WM_APP + 4;
constexpr UINT videoRateChanged = WM_APP + 5;
constexpr UINT videoInitialized = WM_APP + 6;
constexpr UINT inputStatusChanged = WM_APP + 7;
constexpr UINT reconnecting = WM_APP + 8;
constexpr UINT linkQualityChanged = WM_APP + 9;
constexpr UINT sourceFpsChanged = WM_APP + 10;
constexpr UINT refreshFps = WM_APP + 11;
constexpr UINT appPointerChanged = WM_APP + 12;
constexpr UINT appMenuReady = WM_APP + 13;
constexpr std::array reconnectDelays{750ms, 1500ms, 3000ms, 6000ms, 8000ms, 10000ms};
constexpr UINT_PTR toolbarTimer = 1;
constexpr int toolbarRow = (ui::metrics::toolbarRow * 4 + 2) / 5;
constexpr int viewWidth = 92;
constexpr int positionScale = 10000;
constexpr int slideDuration = 150;
constexpr ULONGLONG hideDelay = 550;
constexpr DWORD windowedStyle = WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX;
constexpr DWORD fullscreenStyle = WS_POPUP | WS_MINIMIZEBOX;
struct ViewerIcon {
    int resource;
    const wchar_t* appId;
};
constexpr ViewerIcon windowsIcon{121, L"FW3.Transfer.Remote.Windows"};
constexpr ViewerIcon linuxIcon{122, L"FW3.Transfer.Remote.Linux"};
constexpr ViewerIcon androidIcon{123, L"FW3.Transfer.Remote.Android"};

void set_taskbar_group(HWND window, const wchar_t* appId) {
    const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(apartment) || apartment == RPC_E_CHANGED_MODE) {
        Microsoft::WRL::ComPtr<IPropertyStore> properties;
        if (SUCCEEDED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(&properties)))) {
            PROPVARIANT unpinnable{};
            unpinnable.vt = VT_BOOL;
            unpinnable.boolVal = VARIANT_TRUE;
            properties->SetValue(PKEY_AppUserModel_PreventPinning, unpinnable);
            PROPVARIANT value{};
            value.vt = VT_LPWSTR;
            value.pwszVal = const_cast<wchar_t*>(appId);
            properties->SetValue(PKEY_AppUserModel_ID, value);
        }
    }
    if (SUCCEEDED(apartment)) CoUninitialize();
}
enum Command { showViews = 100, showCurrent, showExtended, showGuestDisplay, toggleFullscreen, disconnect, toggleRemoteShortcuts,
               toggleFps, toggleAudio, rateLowest, rateHighest = rateLowest + videoRates.size() - 1,
               minimizeViewer, bufferLowest, bufferHighest = bufferLowest + 4, connectionStatus, toggleInterpolation,
               toggleEnhancement, source30, source60, resolution1080, resolution1440, resolution2160,
               toggleRelativePointer };

const wchar_t* viewer_connection_label(std::optional<ConnectionPath> connection) {
    if (!connection) return L"접속 확인 중";
    switch (*connection) {
    case ConnectionPath::lan: return L"일반 접속";
    case ConnectionPath::ethernet:
    case ConnectionPath::wifiDirect: return connection_path_label(*connection);
    case ConnectionPath::relay: return L"외부 접속 (중계)";
    case ConnectionPath::externalDirect: return L"외부 접속 (직접)";
    }
    return L"접속 확인 중";
}

void append_connection_menu(HMENU menu, std::optional<ConnectionPath> connection) {
    const auto label = std::wstring(L"접속 모드 · ") + viewer_connection_label(connection);
    AppendMenuW(menu, MF_STRING | MF_GRAYED, connectionStatus, label.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
}

struct ViewerPreferences {
    View view{View::current};
    bool shortcuts{}, fps{}, audio{true}, fullscreen{true}, interpolation{}, enhancement{};
    unsigned bufferMs{50};
    unsigned sourceFps{60};
    unsigned streamHeight{};

    static ViewerPreferences load(const std::filesystem::path& file) {
        std::ifstream input(file);
        unsigned version{};
        std::string view;
        ViewerPreferences saved;
        if (!(input >> version >> view >> saved.shortcuts >> saved.fps >> saved.audio >> saved.fullscreen) ||
            version != 2 || (view != "current" && view != "extended"))
            return {};
        saved.view = view == "extended" ? View::extended : View::current;
        unsigned delay{};
        if ((input >> delay) && delay <= 100 && delay % 25 == 0) saved.bufferMs = delay;
        input >> saved.interpolation >> saved.enhancement;
        unsigned fps{}, height{};
        if ((input >> fps) && (fps == 30 || fps == 60)) saved.sourceFps = fps;
        if ((input >> height) && std::ranges::find(streamResolutions, height, &StreamResolution::height) != streamResolutions.end())
            saved.streamHeight = height;
        return saved;
    }
};

struct Outgoing {
    Message type;
    std::array<char, 4> payload{};
    std::size_t size{};
    bool paste{};
    std::uint64_t inputGeneration{};
};

bool enqueue_viewer_message(std::deque<Outgoing>& pending, const Outgoing& message) {
    constexpr size_t limit = 256;
    if (message.type == Message::pointer && !pending.empty() && pending.back().type == Message::pointer) {
        pending.back() = message;
        return true;
    }
    if (message.type == Message::relativePointer && !pending.empty() &&
        pending.back().type == Message::relativePointer) {
        const auto delta = [](const Outgoing& event, unsigned offset) {
            return static_cast<SHORT>(static_cast<unsigned char>(event.payload[offset]) |
                (static_cast<unsigned>(static_cast<unsigned char>(event.payload[offset + 1])) << 8));
        };
        auto& last = pending.back();
        const auto x = delta(last, 0) + delta(message, 0);
        const auto y = delta(last, 2) + delta(message, 2);
        if (x >= SHRT_MIN && x <= SHRT_MAX && y >= SHRT_MIN && y <= SHRT_MAX) {
            last.payload = pointer_event(static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y));
            return true;
        }
    }
    if (message.type == Message::release) {
        // Focus loss supersedes input that has not reached the wire yet.
        std::erase_if(pending, [](const Outgoing& entry) { return is_consent_input(entry.type); });
        if (pending.size() >= limit) return false;
        pending.push_front(message);
        return true;
    }
    if (pending.size() >= limit) return false;
    pending.push_back(message);
    return true;
}

void write_viewer_message(Channel& channel, Clipboard* clipboard, const Outgoing& message,
                          bool sendClipboard, std::stop_token stop, const std::atomic_uint64_t& inputGeneration) {
    const auto input = std::span(message.payload).first(message.size);
    const bool userInput = is_consent_input(message.type);
    const auto maySend = [&] {
        return !stop.stop_requested() && (!userInput || message.inputGeneration == inputGeneration.load());
    };
    if (clipboard && message.paste) {
        if (!maySend() || !clipboard->prepare_paste()) return;
        bool allowReplacement = true;
        while (maySend()) {
            const auto packet = clipboard->next(allowReplacement);
            if (!packet.empty()) {
                channel.send(Message::clipboard, packet);
                if (packet.front() == 'x') return;
            }
            if (packet.empty() || packet.front() == 'e') {
                if (maySend()) channel.send(message.type, input);
                return;
            }
            allowReplacement = false;
        }
        return;
    }
    if (!maySend()) return;
    if (message.type != Message::keepAlive || !sendClipboard) channel.send(message.type, input);
    if (clipboard && sendClipboard && !stop.stop_requested()) {
        const auto packet = clipboard->next();
        if (!packet.empty()) channel.send(Message::clipboard, packet);
    }
}

std::wstring bitrate_label(unsigned rate, DisplaySize encoded) {
    const auto tenths = (video_bitrate(rate, encoded.width, encoded.height) + 50'000) / 100'000;
    auto label = std::to_wstring(tenths / 10);
    if (tenths % 10) label += L"." + std::to_wstring(tenths % 10);
    return label + L" Mbps";
}

} // namespace

struct Viewer::State {
    HWND window{}, owner{};
    ViewerIcon icon{windowsIcon};
    HICON largeIcon{}, smallIcon{};

    ~State() {
        stop_fps();
        if (largeIcon) DestroyIcon(largeIcon);
        if (smallIcon) DestroyIcon(smallIcon);
    }

    void update_icon(UINT dpi) {
        const auto module = GetModuleHandleW(nullptr);
        const auto replace = [&](HICON& current, WPARAM role, int width, int height) {
            const auto loaded = static_cast<HICON>(LoadImageW(module, MAKEINTRESOURCEW(icon.resource),
                IMAGE_ICON, GetSystemMetricsForDpi(width, dpi), GetSystemMetricsForDpi(height, dpi), LR_DEFAULTCOLOR));
            if (!loaded) return;
            SendMessageW(window, WM_SETICON, role, reinterpret_cast<LPARAM>(loaded));
            if (const auto previous = std::exchange(current, loaded)) DestroyIcon(previous);
        };
        replace(largeIcon, ICON_BIG, SM_CXICON, SM_CYICON);
        replace(smallIcon, ICON_SMALL, SM_CXSMICON, SM_CYSMICON);
    }
    HWND toolbar{}, viewButton{}, fullscreenButton{}, minimizeButton{}, closeButton{};
    HWND fpsWindow{}, inputNotice{}, qualityWindow{};
    const wchar_t* inputNoticeText{};
    std::atomic<unsigned> preparationTimeouts{}, presentationTimeouts{}, nvidiaRepeatedFrames{};
    std::atomic_bool recordFps{}, fpsRefreshPending{};
    std::mutex fpsLock;
    FpsMeter fpsMeter;
    std::jthread fpsWorker;
    std::wstring fpsLabel;
    std::wstring qualityLabel;
    ui::Context appearance;
    ui::Theme theme{ui::Theme::light};
    Mode mode{};
    DisplaySize monitorSize{};
    std::optional<ConnectionPath> connection;
    std::wstring name, address, lanFallback;
    std::optional<WifiDirectEndpoint> directEndpoint;
    bool androidHost{}, localApps{};
    std::function<void()> closed;
    std::string id;
    std::string game;
    std::filesystem::path identity;
    std::filesystem::path preferencesPath;
    ViewerPreferences preferences;
    std::jthread worker;
    std::mutex lock;
    std::condition_variable_any changed;
    std::deque<Outgoing> outgoing;
    std::atomic_uint64_t inputGeneration{};
    std::wstring error;
    bool disconnectedWithError{};
    bool closing{};
    bool fullscreen{true};
    bool rememberConnectedMode{};
    std::optional<Mode> requestedMode;
    unsigned requestedSourceFps{};
    DisplaySize rateResolution{};
    bool lowerRatesAvailable{};
    unsigned activeRate{defaultVideoRate};
    unsigned pendingRate{};
    std::atomic<bool> videoReady{};
    std::atomic<bool> switchToLan{};
    std::atomic<bool> minimized{};
    AudioRequest audioRequest;
    std::atomic<bool> audioSupported{};
    std::atomic<AudioState> playbackState{AudioState::starting};
    std::atomic<AudioState> hostAudioState{AudioState::starting};
    std::atomic<bool> sourceFpsSwitchAvailable{};
    std::atomic<bool> gamepadAvailable{};
    std::atomic<bool> timedPlaybackAvailable{};
    std::atomic<unsigned> bufferMs{50};
    std::atomic<bool> interpolateFrames{}, interpolationUnavailable{};
    std::atomic<bool> enhanceVideo{}, videoEnhanced{};
    POINT toolbarPosition{positionScale, 0};
    struct ToolbarDrag { POINT offset, origin; };
    std::optional<ToolbarDrag> toolbarDrag;
    bool toolbarMenuOpen{};
    bool animations{true};
    int revealAmount{};
    SIZE capsuleRegion{};
    UINT timerPeriod{};
    ULONGLONG animationTick{}, hideAfter{};
    HHOOK keyboardHook{};
    unsigned shortcutModifiers{};
    unsigned consumedShortcut{};
    std::bitset<5> capturedButtons;
    CursorShape cursorShape{CursorShape::arrow};
    bool relativePointer{}, nativeRelativeAvailable{}, runnerRelativeAvailable{}, nativeAppMenu{}, pointerClipped{}, inMenuLoop{};
    POINT appMenuAnchor{};
    std::string pendingAppMenu;
    static inline thread_local State* keyboardOwner{};

    static bool is_modifier(DWORD key) {
        return key == VK_SHIFT || key == VK_CONTROL || key == VK_MENU || (key >= VK_LSHIFT && key <= VK_RMENU);
    }
    static bool is_shift(DWORD key) {
        return key == VK_SHIFT || key == VK_LSHIFT || key == VK_RSHIFT;
    }

    static LRESULT CALLBACK keyboard_proc(int code, WPARAM message, LPARAM data) {
        auto* state = keyboardOwner;
        if (code != HC_ACTION || !state || GetForegroundWindow() != state->window || state->toolbarMenuOpen)
            return CallNextHookEx(nullptr, code, message, data);
        const auto& key = *reinterpret_cast<const KBDLLHOOKSTRUCT*>(data);
        if (key.dwExtraInfo == forwardedInput)
            return CallNextHookEx(nullptr, code, message, data);
        const bool down = (key.flags & LLKHF_UP) == 0;
        if (const auto ime = korean_ime_scan(key.vkCode, static_cast<unsigned char>(key.scanCode), GetKeyboardLayout(0))) {
            if (down) state->queue(Message::key, key_event(ime, true, true));
            return 1;
        }
        if (is_shift(key.vkCode)) {
            const auto event = shift_event(key.vkCode, static_cast<unsigned char>(key.scanCode), down);
            const auto modifier = event[0] == 0x36 ? 8u : 4u;
            if (down) state->shortcutModifiers |= modifier;
            else state->shortcutModifiers &= ~modifier;
            state->queue(Message::key, event);
            return CallNextHookEx(nullptr, code, message, data);
        }
        const auto mapped = key.scanCode ? key.scanCode : MapVirtualKeyW(key.vkCode, MAPVK_VK_TO_VSC_EX);
        if (!(mapped & 0xff) || (mapped > 0xff && (mapped & 0xff00) != 0xe000))
            return CallNextHookEx(nullptr, code, message, data);
        const bool extended = (key.flags & LLKHF_EXTENDED) != 0 || (mapped & 0xff00) == 0xe000;
        const auto scan = static_cast<unsigned char>(mapped & 0xff);
        unsigned modifier{};
        if (key.vkCode == VK_CONTROL || key.vkCode == VK_LCONTROL || key.vkCode == VK_RCONTROL)
            modifier = extended || key.vkCode == VK_RCONTROL ? 2 : 1;
        if (is_modifier(key.vkCode)) {
            if (down) state->shortcutModifiers |= modifier;
            else state->shortcutModifiers &= ~modifier;
            state->queue(Message::key, key_event(scan, extended, down));
            return CallNextHookEx(nullptr, code, message, data);
        }
        if (state->consumedShortcut == key.vkCode) {
            if (!down) state->consumedShortcut = 0;
            return 1;
        }
        if (down && (state->shortcutModifiers & 3) && (state->shortcutModifiers & 12)) {
            if (key.vkCode == VK_F12 || key.vkCode == VK_F10) {
                state->consumedShortcut = key.vkCode;
                state->queue(Message::release);
                state->shortcutModifiers = 0;
                PostMessageW(state->window, key.vkCode == VK_F12 ? WM_CLOSE : WM_COMMAND, showViews, 0);
                return 1;
            }
        }
        const bool paste = down && ((key.vkCode == 'V' && (state->shortcutModifiers & 3)) ||
                                    (key.vkCode == VK_INSERT && (state->shortcutModifiers & 12)));
        state->queue(Message::key, key_event(scan, extended, down), paste);
        return 1;
    }

    void install_keyboard_hook(HINSTANCE instance) {
        if (keyboardOwner) return;
        keyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, keyboard_proc, instance, 0);
        if (keyboardHook) keyboardOwner = this;
    }

    void uninstall_keyboard_hook() {
        if (!keyboardHook) return;
        UnhookWindowsHookEx(keyboardHook);
        keyboardHook = nullptr;
        keyboardOwner = nullptr;
        shortcutModifiers = 0;
        consumedShortcut = 0;
    }

    void start() {
        {
            std::lock_guard hold(lock);
            outgoing.clear();
            error.clear();
        }
        {
            std::lock_guard hold(fpsLock);
            fpsMeter.reset(FpsMeter::Clock::now());
        }
        preparationTimeouts.store(0, std::memory_order_relaxed);
        presentationTimeouts.store(0, std::memory_order_relaxed);
        nvidiaRepeatedFrames.store(0, std::memory_order_relaxed);
        interpolationUnavailable.store(false);
        videoEnhanced.store(false);
        videoReady.store(false);
        connection.reset();
        audioSupported.store(false);
        playbackState.store(AudioState::starting);
        hostAudioState.store(AudioState::starting);
        sourceFpsSwitchAvailable.store(false);
        gamepadAvailable.store(false);
        requestedSourceFps = 0;
        rateResolution = {};
        lowerRatesAvailable = false;
        activeRate = defaultVideoRate;
        pendingRate = 0;
        cursorShape = CursorShape::arrow;
        worker = std::jthread([this, target = window, initialMode = mode](auto stop) { run(target, initialMode, stop); });
    }

    std::filesystem::path rate_file(DisplaySize encoded) const {
        return identity / (L"remote-rate-" + wide(id) + L"-" + std::to_wstring(encoded.width) +
                           L"x" + std::to_wstring(encoded.height) + L".txt");
    }

    void save_preferences() const {
        const auto view = preferences.view == View::current ? "current" : "extended";
        try {
            write_durable_setting(preferencesPath, std::string("2 ") + view + ' ' +
                std::to_string(preferences.shortcuts) + ' ' + std::to_string(preferences.fps) + ' ' +
                std::to_string(preferences.audio) + ' ' + std::to_string(preferences.fullscreen) + ' ' +
                std::to_string(preferences.bufferMs) + ' ' + std::to_string(preferences.interpolation) + ' ' +
                std::to_string(preferences.enhancement) + ' ' +
                std::to_string(preferences.sourceFps) + ' ' +
                std::to_string(preferences.streamHeight) + '\n');
        } catch (...) {
            MessageBoxW(window, L"원격 화면 설정을 저장하지 못했습니다.", L"FW3 Transfer 원격 제어", MB_OK | MB_ICONWARNING);
        }
    }

    bool save_rate(unsigned rate) const {
        const auto path = rate_file(rateResolution);
        auto temporary = path;
        temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
        std::ofstream output(temporary, std::ios::trunc);
        output << rate << '\n';
        output.close();
        return output && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }

    void update_toolbar() {
        if (!toolbar) return;
        (void)appearance.update_resources(GetDpiForWindow(window), theme);
        const auto caption = mode.view == View::game ? L"게임" : mode.view == View::current ? L"현재 화면" :
            mode.view == View::guestDisplay ? L"단독 가상 화면" : L"확장 화면";
        const auto fullLabel = fullscreen ? L"창으로 보기" : L"전체 화면";
        SetWindowTextW(viewButton, caption);
        SetWindowTextW(fullscreenButton, fullLabel);
        (void)ui::style_tool_button(viewButton, appearance, ui::ToolIcon::none, ui::ToolLabel::menu);
        (void)ui::style_tool_button(fullscreenButton, appearance,
               fullscreen ? ui::ToolIcon::exitFullscreen : ui::ToolIcon::fullscreen, ui::ToolLabel::iconOnly);
        (void)ui::style_tool_button(minimizeButton, appearance, ui::ToolIcon::minimize, ui::ToolLabel::iconOnly);
        (void)ui::style_tool_button(closeButton, appearance, ui::ToolIcon::close, ui::ToolLabel::iconOnly);
        ui::update_tooltip(fullscreenButton, fullLabel);
        ui::update_tooltip(viewButton, L"H.264 4:2:0 · 화면 및 단축키 설정");
        appearance.release_previous_fonts();
        layout_toolbar();
        layout_fps();
        layout_input_notice();
        InvalidateRect(toolbar, nullptr, FALSE);
    }

    void layout_fps() {
        layout_corner_label(fpsWindow, interpolateFrames.load() ? 248 : 96, false);
        layout_corner_label(qualityWindow, 108, true);
    }

    void layout_corner_label(HWND label, int widthDip, bool right) {
        if (!label) return;
        if (!IsWindowVisible(window) || IsIconic(window)) { ShowWindow(label, SW_HIDE); return; }
        RECT client{};
        GetClientRect(window, &client);
        const auto edge = appearance.px(ui::space::sm);
        const auto height = appearance.px(ui::metrics::compactToolbarControl);
        const auto width = appearance.px(widthDip);
        POINT location{right ? std::max(0L, client.right - width - edge) : edge,
                       std::max(0L, client.bottom - height - edge)};
        ClientToScreen(window, &location);
        SetWindowPos(label, nullptr, location.x, location.y, width, height,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }

    void show_quality(std::wstring label) {
        if (label.empty()) {
            if (qualityWindow) DestroyWindow(qualityWindow);
            qualityLabel.clear();
            return;
        }
        if (qualityWindow && label == qualityLabel) return;
        qualityLabel = std::move(label);
        if (!qualityWindow) {
            qualityWindow = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT,
                toolbarClass, L"Wi-Fi Direct 연결 품질", WS_POPUP, 0, 0, 0, 0, window, nullptr, GetModuleHandleW(nullptr), this);
            if (!qualityWindow) return;
            SetLayeredWindowAttributes(qualityWindow, 0, 178, LWA_ALPHA);
        }
        layout_corner_label(qualityWindow, 108, true);
        InvalidateRect(qualityWindow, nullptr, FALSE);
    }

    void layout_input_notice() {
        if (!inputNotice) return;
        if (!inputNoticeText || !IsWindowVisible(window) || IsIconic(window)) {
            ShowWindow(inputNotice, SW_HIDE);
            return;
        }
        RECT client{};
        GetClientRect(window, &client);
        const auto edge = appearance.px(ui::space::sm);
        const auto height = appearance.px(ui::metrics::toolbarRow);
        const auto width = std::min(client.right - 2 * edge, static_cast<LONG>(appearance.px(560)));
        POINT position{(client.right - width) / 2, edge + height};
        ClientToScreen(window, &position);
        SetWindowPos(inputNotice, nullptr, position.x, position.y, width, height,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }

    void show_input_status(InputStatus status) {
        const wchar_t* notice{};
        switch (status) {
        case InputStatus::available: break;
        case InputStatus::desktopUnavailable:
            notice = mode.view == View::game ? L"원격 입력 대기 중 · 게임 창을 연결하고 있습니다." :
                L"원격 입력 대기 중 · 호스트에서 잠금을 풀거나 Windows 승인을 마치세요.";
            break;
        case InputStatus::hostNeedsElevation:
            notice = L"원격 입력 제한 · 호스트에서 관리자 원격 제어를 켜세요.";
            break;
        case InputStatus::rejected:
            notice = androidHost ? L"폰의 접근성 설정에서 FW3 Transfer 원격 입력을 켜세요." :
                                   L"호스트의 Windows가 원격 입력을 제한했습니다.";
            break;
        }
        show_notice(notice);
    }

    void show_notice(const wchar_t* notice) {
        inputNoticeText = notice;
        if (inputNoticeText && !inputNotice) {
            inputNotice = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT,
                toolbarClass, inputNoticeText, WS_POPUP, 0, 0, 0, 0, window, nullptr, GetModuleHandleW(nullptr), this);
            if (inputNotice) SetLayeredWindowAttributes(inputNotice, 0, 230, LWA_ALPHA);
        }
        if (inputNotice) {
            if (inputNoticeText) SetWindowTextW(inputNotice, inputNoticeText);
            layout_input_notice();
            InvalidateRect(inputNotice, nullptr, FALSE);
        }
    }

    void sample_fps() {
        std::optional<FpsMeter::Rates> rates;
        {
            std::lock_guard hold(fpsLock);
            rates = fpsMeter.sample(FpsMeter::Clock::now());
        }
        std::wstring label = L"— FPS";
        if (rates && videoReady.load()) {
            const auto output = rates->output ? std::to_wstring(*rates->output) : L"—";
            label = interpolateFrames.load() && !interpolationUnavailable.load()
                ? L"원본 " + std::to_wstring(rates->original) + L" · 제출 " + std::to_wstring(rates->submitted) +
                    L" · 출력 " + output + L" FPS"
                : L"출력 " + output + L" FPS";
        }
        if (label != fpsLabel) {
            fpsLabel = label;
            InvalidateRect(fpsWindow, nullptr, FALSE);
        }
    }

    void stop_fps() {
        recordFps.store(false, std::memory_order_relaxed);
        fpsWorker = {};
        fpsRefreshPending.store(false, std::memory_order_relaxed);
    }

    void refresh_fps_at_60_hz(HWND target, std::stop_token stop) {
        using Clock = FpsMeter::Clock;
        using Ticks = FpsMeter::RefreshTicks;
        using TimerUnits = std::chrono::duration<LONGLONG, std::ratio<1, 10'000'000>>;
        const StopEvent stopped(stop);
        const std::unique_ptr<void, decltype(&CloseHandle)> timer(
            CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                   TIMER_MODIFY_STATE | SYNCHRONIZE), CloseHandle);
        Microsoft::WRL::ComPtr<IDXGIOutput> output;
        HMONITOR monitor{};
        auto retryOutput = Clock::time_point{};
        auto previousRefresh = Clock::time_point{};
        const auto start = Clock::now();
        Ticks tick(1);
        while (!stop.stop_requested()) {
            const auto active = videoReady.load() && !minimized.load(std::memory_order_relaxed);
            const auto nextMonitor = active ? MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST) : nullptr;
            if (monitor != nextMonitor) {
                monitor = nextMonitor;
                output.Reset();
                retryOutput = {};
                previousRefresh = {};
                std::lock_guard hold(fpsLock);
                fpsMeter.reset_output();
            }
            if (monitor && !output && Clock::now() >= retryOutput) {
                Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
                if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
                    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
                    for (UINT a = 0; !output && factory->EnumAdapters1(a, &adapter) == S_OK; ++a) {
                        Microsoft::WRL::ComPtr<IDXGIOutput> candidate;
                        for (UINT i = 0; adapter->EnumOutputs(i, &candidate) == S_OK; ++i) {
                            DXGI_OUTPUT_DESC desc{};
                            if (SUCCEEDED(candidate->GetDesc(&desc)) && desc.Monitor == monitor) {
                                output = std::move(candidate);
                                break;
                            }
                            candidate.Reset();
                        }
                        adapter.Reset();
                    }
                }
                retryOutput = Clock::now() + 1s;
            }
            const auto due = start + std::chrono::duration_cast<Clock::duration>(tick);
            while (output && !stop.stop_requested() && Clock::now() < due) {
                // Scanout keeps refreshing the last image between swap-chain submissions.
                if (output->WaitForVBlank() != S_OK) {
                    output.Reset();
                    retryOutput = Clock::now() + 1s;
                    break;
                }
                const auto at = Clock::now();
                if (at - previousRefresh < 1ms) break;
                previousRefresh = at;
                std::lock_guard hold(fpsLock);
                fpsMeter.output_refresh(at);
            }
            const auto remaining = std::chrono::ceil<TimerUnits>(due - Clock::now());
            if (remaining.count() > 0) {
                LARGE_INTEGER delay{};
                delay.QuadPart = -remaining.count();
                if (timer && stopped && SetWaitableTimerEx(timer.get(), &delay, 0, nullptr, nullptr, nullptr, 0)) {
                    const HANDLE handles[]{stopped.get(), timer.get()};
                    if (WaitForMultipleObjects(2, handles, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) break;
                } else {
                    std::this_thread::sleep_until(due);
                }
            }
            if (stop.stop_requested()) break;
            if (!fpsRefreshPending.exchange(true, std::memory_order_relaxed) &&
                !PostMessageW(target, refreshFps, 0, 0))
                fpsRefreshPending.store(false, std::memory_order_relaxed);
            tick = std::max(tick, std::chrono::floor<Ticks>(Clock::now() - start)) + Ticks(1);
        }
    }

    void toggle_fps() {
        if (fpsWindow) {
            stop_fps();
            DestroyWindow(fpsWindow);
            return;
        }
        const auto popup = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT,
            toolbarClass, L"프레임률", WS_POPUP, 0, 0, 0, 0, window, nullptr, GetModuleHandleW(nullptr), this);
        if (!popup) return;
        fpsWindow = popup;
        SetLayeredWindowAttributes(popup, 0, 178, LWA_ALPHA);
        {
            std::lock_guard hold(fpsLock);
            fpsMeter.reset(FpsMeter::Clock::now());
        }
        recordFps.store(true, std::memory_order_relaxed);
        fpsLabel = L"— FPS";
        fpsWorker = std::jthread([this, target = window](std::stop_token stop) { refresh_fps_at_60_hz(target, stop); });
        layout_fps();
    }

    SIZE toolbar_size() const noexcept {
        return {ui::ToolbarLayout::grip_width(appearance) + appearance.px(viewWidth) +
                    3 * appearance.px(ui::metrics::compactToolbarControl) + 3 * appearance.px(ui::metrics::floatingToolbarGap),
                appearance.px(toolbarRow)};
    }

    RECT toolbar_travel() const noexcept {
        RECT client{};
        GetClientRect(window, &client);
        POINT origin{client.left, client.top};
        ClientToScreen(window, &origin);
        const auto size = toolbar_size();
        const auto gap = appearance.px(ui::space::sm);
        const auto width = std::max(0L, client.right - size.cx);
        const auto height = std::max(0L, client.bottom - size.cy);
        const auto left = std::min<LONG>(gap, width / 2);
        const auto top = std::min<LONG>(gap, height / 2);
        return {origin.x + left, origin.y + top, origin.x + width - left, origin.y + height - top};
    }

    void set_toolbar_timer(UINT period) {
        if (period == timerPeriod) return;
        if (period) {
            if (SetTimer(toolbar, toolbarTimer, period, nullptr)) timerPeriod = period;
        } else {
            KillTimer(toolbar, toolbarTimer);
            timerPeriod = 0;
            animationTick = 0;
        }
    }

    void layout_toolbar() {
        if (!toolbar || !window) return;
        if (IsIconic(window) || !IsWindowVisible(window)) {
            ShowWindow(toolbar, SW_HIDE);
            set_toolbar_timer(0);
            revealAmount = 0;
            return;
        }
        const auto travel = toolbar_travel();
        const auto size = toolbar_size();
        const POINT origin = toolbarDrag ? toolbarDrag->origin : POINT{
            travel.left + MulDiv(travel.right - travel.left, toolbarPosition.x, positionScale),
            travel.top + MulDiv(travel.bottom - travel.top, toolbarPosition.y, positionScale)};
        const auto tab = appearance.px(ui::space::xs);
        const auto visible = tab + MulDiv(size.cy - tab, revealAmount, positionScale);
        const bool collapsed = revealAmount == 0;
        const auto width = collapsed ? appearance.px(ui::metrics::floatingToolbarHeader) : size.cx;
        const auto button = appearance.px(ui::metrics::compactToolbarControl);
        const auto gap = appearance.px(ui::metrics::floatingToolbarGap);
        const auto view = appearance.px(viewWidth);
        const auto grip = ui::ToolbarLayout::grip_width(appearance);
        const auto top = (size.cy - button) / 2 + visible - size.cy;
        const auto controls = SWP_NOZORDER | SWP_NOACTIVATE | (collapsed ? SWP_HIDEWINDOW : SWP_SHOWWINDOW);
        SetWindowPos(viewButton, nullptr, grip, top, view, button, controls);
        SetWindowPos(fullscreenButton, nullptr, grip + view + gap, top, button, button, controls);
        SetWindowPos(minimizeButton, nullptr, grip + view + 2 * gap + button, top, button, button, controls);
        SetWindowPos(closeButton, nullptr, grip + view + 3 * gap + 2 * button, top, button, button, controls);
        if (collapsed && (capsuleRegion.cx != width || capsuleRegion.cy != visible)) {
            if (const auto region = CreateRoundRectRgn(0, 0, width + 1, visible + 1, visible, visible)) {
                if (SetWindowRgn(toolbar, region, FALSE)) capsuleRegion = {width, visible};
                else DeleteObject(region);
            }
        } else if (!collapsed && capsuleRegion.cx) {
            if (SetWindowRgn(toolbar, nullptr, FALSE)) capsuleRegion = {};
        }
        SetWindowPos(toolbar, nullptr, std::clamp(origin.x, travel.left, travel.right) + (size.cx - width) / 2,
                     std::clamp(origin.y, travel.top, travel.bottom), width, visible,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        InvalidateRect(toolbar, nullptr, FALSE);
    }

    void reveal_toolbar(bool immediate = false) {
        if (!toolbar) return;
        const auto now = GetTickCount64();
        hideAfter = now + hideDelay;
        if (!timerPeriod) animationTick = now;
        if (immediate || !animations) {
            revealAmount = positionScale;
            layout_toolbar();
        }
        set_toolbar_timer(revealAmount == positionScale ? 72 : 16);
    }

    void animate_toolbar() {
        const auto now = GetTickCount64();
        POINT cursor{};
        RECT frame{};
        if (toolbarDrag || toolbarMenuOpen ||
            (GetCursorPos(&cursor) && GetWindowRect(toolbar, &frame) && PtInRect(&frame, cursor)))
            hideAfter = now + hideDelay;
        const auto show = now < hideAfter;
        const auto previous = revealAmount;
        const auto delta = animations
            ? MulDiv(static_cast<int>(std::min<ULONGLONG>(now - animationTick, slideDuration)), positionScale, slideDuration)
            : positionScale;
        animationTick = now;
        revealAmount = std::clamp(revealAmount + (show ? delta : -delta), 0, positionScale);
        if (revealAmount != previous) layout_toolbar();
        set_toolbar_timer(revealAmount == positionScale ? 72 : (revealAmount || show ? 16 : 0));
    }

    void move_toolbar(POINT cursor) {
        if (!toolbarDrag) return;
        toolbarDrag->origin = {cursor.x - toolbarDrag->offset.x, cursor.y - toolbarDrag->offset.y};
        layout_toolbar();
    }

    void finish_toolbar_drag(bool save) {
        if (!toolbarDrag) return;
        if (save) {
            const auto travel = toolbar_travel();
            const auto normalized = [](LONG value, LONG begin, LONG end, LONG previous) -> LONG {
                return begin == end ? previous : MulDiv(std::clamp(value, begin, end) - begin, positionScale, end - begin);
            };
            const POINT position{normalized(toolbarDrag->origin.x, travel.left, travel.right, toolbarPosition.x),
                                 normalized(toolbarDrag->origin.y, travel.top, travel.bottom, toolbarPosition.y)};
            if (position.x != toolbarPosition.x || position.y != toolbarPosition.y) {
                toolbarPosition = position;
                const auto path = identity / L"remote-toolbar.txt";
                const auto temporary = identity / (L"remote-toolbar-" + std::to_wstring(GetCurrentProcessId()) + L".tmp");
                std::ofstream output(temporary, std::ios::trunc);
                output << position.x << ' ' << position.y << '\n';
                output.close();
                if (!output || !MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
                    DeleteFileW(temporary.c_str());
            }
        }
        toolbarDrag.reset();
        if (GetCapture() == toolbar) ReleaseCapture();
        reveal_toolbar(true);
    }

    void append_buffer_menu(HMENU menu) const {
        if (!androidHost && mode.view != View::game) {
            if (const auto resolutions = CreatePopupMenu()) {
                constexpr std::array labels{L"1080p", L"1440p", L"4K"};
                for (UINT index = 0; index < labels.size(); ++index)
                    AppendMenuW(resolutions, MF_STRING, resolution1080 + index, labels[index]);
                const auto choice = std::ranges::find(streamResolutions, StreamResolution{mode.width, mode.height});
                if (choice != streamResolutions.end()) {
                    CheckMenuRadioItem(resolutions, resolution1080, resolution2160,
                        resolution1080 + static_cast<UINT>(choice - streamResolutions.begin()), MF_BYCOMMAND);
                }
                const auto width = rateResolution.width ? rateResolution.width : mode.width;
                const auto height = rateResolution.height ? rateResolution.height : mode.height;
                const auto label = L"송신 해상도 · " + std::to_wstring(width) + L" × " + std::to_wstring(height);
                if (!AppendMenuW(menu, MF_POPUP | (videoReady.load() ? 0 : MF_GRAYED),
                                 reinterpret_cast<UINT_PTR>(resolutions), label.c_str())) DestroyMenu(resolutions);
            }
        }
        if (const auto rates = CreatePopupMenu()) {
            AppendMenuW(rates, MF_STRING, source30, L"30 FPS");
            AppendMenuW(rates, MF_STRING, source60, L"60 FPS");
            CheckMenuRadioItem(rates, source30, source60, mode.framesPerSecond == 30 ? source30 : source60, MF_BYCOMMAND);
            const auto label = L"원본 프레임률 · " + std::to_wstring(mode.framesPerSecond) + L" FPS";
            const bool canChange = !requestedSourceFps && (!mode.remoteLogin || sourceFpsSwitchAvailable.load());
            if (!AppendMenuW(menu, MF_POPUP | (canChange ? 0 : MF_GRAYED),
                             reinterpret_cast<UINT_PTR>(rates), label.c_str())) DestroyMenu(rates);
        }
        AppendMenuW(menu, MF_STRING | (interpolateFrames.load() ? MF_CHECKED : 0) |
            (interpolationUnavailable.load() ? MF_GRAYED : 0), toggleInterpolation,
            interpolationUnavailable.load() ? L"프레임 보간 · 사용할 수 없음" :
            L"프레임 보간 · 2배 (NVIDIA)");
        if (interpolateFrames.load() && !interpolationUnavailable.load()) {
            const auto counts = L"세션 누계 · 준비 지연 " + std::to_wstring(preparationTimeouts.load()) +
                                L" · 표시 지연 " + std::to_wstring(presentationTimeouts.load()) +
                                L" · NVIDIA 반복 " + std::to_wstring(nvidiaRepeatedFrames.load());
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, counts.c_str());
        }
        AppendMenuW(menu, MF_STRING | (enhanceVideo.load() ? MF_CHECKED : 0), toggleEnhancement,
            enhanceVideo.load() && videoReady.load() && !videoEnhanced.load()
                ? L"NVIDIA 화질 개선 · 미적용" : L"NVIDIA 화질 개선");
        const auto buffers = CreatePopupMenu();
        if (!buffers) return;
        for (unsigned i = 0; i <= bufferHighest - bufferLowest; ++i) {
            const auto label = std::to_wstring(i * 25) + L" ms";
            AppendMenuW(buffers, MF_STRING, bufferLowest + i, label.c_str());
        }
        CheckMenuRadioItem(buffers, bufferLowest, bufferHighest, bufferLowest + bufferMs.load() / 25, MF_BYCOMMAND);
        if (!AppendMenuW(menu, MF_POPUP | (timedPlaybackAvailable.load() ? 0 : MF_GRAYED),
                         reinterpret_cast<UINT_PTR>(buffers), L"화면 버퍼")) DestroyMenu(buffers);
    }

    void show_view_menu() {
        HMENU menu = CreatePopupMenu();
        if (!menu) return;
        toolbarMenuOpen = true;
        reveal_toolbar(true);
        append_connection_menu(menu, connection);
        if (mode.view == View::game) {
            if (nativeRelativeAvailable || runnerRelativeAvailable)
                AppendMenuW(menu, MF_STRING | (relativePointer ? MF_CHECKED : 0),
                            toggleRelativePointer, L"상대 마우스 입력");
            append_buffer_menu(menu);
            AppendMenuW(menu, MF_STRING | (fpsWindow ? MF_CHECKED : 0), toggleFps, L"프레임률 표시");
            RECT anchor{};
            GetWindowRect(viewButton, &anchor);
            const auto choice = ui::track_popup_menu(appearance, menu, TPM_RETURNCMD, anchor.left, anchor.bottom, window);
            DestroyMenu(menu);
            toolbarMenuOpen = false;
            reveal_toolbar();
            if (choice) SendMessageW(toolbar, WM_COMMAND, choice, 0);
            return;
        }
        AppendMenuW(menu, MF_STRING, showCurrent, L"현재 화면");
        if (!androidHost && !mode.remoteLogin) {
            AppendMenuW(menu, MF_STRING, showExtended, L"확장 화면");
            AppendMenuW(menu, MF_STRING, showGuestDisplay, L"게스트 해상도 단독 가상 화면");
        }
        CheckMenuRadioItem(menu, showCurrent, showGuestDisplay,
                           mode.view == View::current ? showCurrent :
                           mode.view == View::guestDisplay ? showGuestDisplay : showExtended, MF_BYCOMMAND);
        append_buffer_menu(menu);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        if (rateResolution.width) {
            if (const auto rates = CreatePopupMenu()) {
                const auto options = video_rate_options(lowerRatesAvailable);
                const auto start = static_cast<unsigned>(options.data() - videoRates.data());
                for (unsigned i = start; i < videoRates.size(); ++i) {
                    const auto label = bitrate_label(videoRates[i], rateResolution);
                    AppendMenuW(rates, MF_STRING, rateLowest + i, label.c_str());
                }
                const auto selectedRate = std::ranges::find(videoRates, activeRate);
                if (selectedRate != videoRates.end())
                    CheckMenuRadioItem(rates, rateLowest + start, rateHighest,
                                       rateLowest + static_cast<unsigned>(selectedRate - videoRates.begin()), MF_BYCOMMAND);
                if (!AppendMenuW(menu, MF_POPUP | (pendingRate ? MF_GRAYED : 0),
                                 reinterpret_cast<UINT_PTR>(rates), L"영상 비트레이트")) DestroyMenu(rates);
            }
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        if (!androidHost)
            AppendMenuW(menu, MF_STRING | (keyboardHook ? MF_CHECKED : 0),
                        toggleRemoteShortcuts, L"시스템 단축키를 원격으로 보내기");
        AppendMenuW(menu, MF_STRING | (fpsWindow ? MF_CHECKED : 0), toggleFps, L"프레임률 표시");
        const auto soundUnavailable = playbackState.load() == AudioState::unavailable ||
                                      hostAudioState.load() == AudioState::unavailable;
        if (!androidHost)
            AppendMenuW(menu, MF_STRING | (audioRequest.enabled() ? MF_CHECKED : 0) |
                        (audioSupported.load() ? 0 : MF_GRAYED), toggleAudio,
                        soundUnavailable && audioRequest.enabled() ? L"원격 소리 듣기 (장치 오류)" : L"원격 소리 듣기");
        RECT anchor{};
        GetWindowRect(viewButton, &anchor);
        const auto choice = ui::track_popup_menu(appearance, menu, TPM_RETURNCMD, anchor.left, anchor.bottom, window);
        DestroyMenu(menu);
        toolbarMenuOpen = false;
        reveal_toolbar();
        if (choice) SendMessageW(toolbar, WM_COMMAND, choice, 0);
    }

    void apply_view_command(UINT choice) {
        if (choice == toggleRelativePointer && (nativeRelativeAvailable || runnerRelativeAvailable)) {
            queue(Message::release);
            capturedButtons.reset();
            if (GetCapture() == window) ReleaseCapture();
            if (runnerRelativeAvailable) {
                const char requested = relativePointer ? appAbsolute : appRelative;
                queue(Message::appInputMode, {&requested, 1});
            } else set_relative_pointer(!relativePointer);
            return;
        }
        if (choice == toggleInterpolation) {
            preferences.interpolation = !preferences.interpolation;
            interpolateFrames.store(preferences.interpolation);
            layout_fps();
            save_preferences();
            return;
        }
        if (choice == toggleEnhancement) {
            preferences.enhancement = !preferences.enhancement;
            enhanceVideo.store(preferences.enhancement);
            videoEnhanced.store(false);
            save_preferences();
            return;
        }
        if (choice >= bufferLowest && choice <= bufferHighest) {
            preferences.bufferMs = (choice - bufferLowest) * 25;
            bufferMs.store(preferences.bufferMs);
            save_preferences();
            return;
        }
        if (choice >= rateLowest && choice <= rateHighest) {
            if (!rateResolution.width || pendingRate || !videoReady.load()) return;
            const auto selected = videoRates[choice - rateLowest];
            if (!valid_video_rate(selected, lowerRatesAvailable)) return;
            if (!save_rate(selected))
                MessageBoxW(window, L"영상 비트레이트를 저장하지 못했습니다.", L"FW3 Transfer 원격 제어", MB_OK | MB_ICONWARNING);
            if (selected == activeRate) return;
            pendingRate = selected;
            const char parameter = static_cast<char>(selected);
            queue(Message::videoRate, {&parameter, 1});
            return;
        }
        if (choice == toggleAudio) {
            preferences.audio = !audioRequest.enabled();
            {
                std::lock_guard hold(lock);
                audioRequest.set(preferences.audio);
                changed.notify_one();
            }
            save_preferences();
            return;
        }
        if (choice == toggleFps) {
            toggle_fps();
            preferences.fps = fpsWindow != nullptr;
            save_preferences();
            return;
        }
        if (choice == toggleRemoteShortcuts) {
            queue(Message::release);
            if (keyboardHook) uninstall_keyboard_hook();
            else {
                install_keyboard_hook(GetModuleHandleW(nullptr));
                if (!keyboardHook) {
                    MessageBoxW(window, L"시스템 단축키 전달을 켤 수 없습니다.", L"FW3 Transfer 원격 제어", MB_OK | MB_ICONWARNING);
                    return;
                }
            }
            preferences.shortcuts = keyboardHook != nullptr;
            save_preferences();
            return;
        }
        auto selected = mode;
        switch (choice) {
        case showCurrent: selected.view = View::current; break;
        case showExtended: selected.view = View::extended; break;
        case showGuestDisplay: selected.view = View::guestDisplay; break;
        case source30: selected.framesPerSecond = 30; break;
        case source60: selected.framesPerSecond = 60; break;
        case resolution1080: case resolution1440: case resolution2160: {
            if (androidHost || mode.view == View::game || !videoReady.load()) return;
            const auto resolution = streamResolutions[choice - resolution1080];
            selected.width = resolution.width;
            selected.height = resolution.height;
            break;
        }
        default: return;
        }
        if (selected == mode) return;
        if (mode.remoteLogin && selected.framesPerSecond != mode.framesPerSecond) {
            if (!videoReady.load() || !sourceFpsSwitchAvailable.load() || requestedSourceFps) return;
            requestedSourceFps = selected.framesPerSecond;
            const char fps = static_cast<char>(requestedSourceFps);
            queue(Message::sourceFps, {&fps, 1});
            return;
        }
        requestedMode = selected;
        rememberConnectedMode = true;
        worker.request_stop();
    }

    bool apply_window_layout() {
        MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
        if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) return false;
        RECT placement = monitor.rcMonitor;
        if (!fullscreen) {
            const auto work = monitor.rcWork;
            const auto available = DisplaySize{static_cast<std::uint32_t>((work.right - work.left) * 3 / 4),
                                               static_cast<std::uint32_t>((work.bottom - work.top) * 3 / 4)};
            const auto target = fit_picture({mode.width, mode.height}, available);
            const auto dpi = GetDpiForWindow(window);
            RECT frame{0, 0, static_cast<LONG>(target.width), static_cast<LONG>(target.height)};
            AdjustWindowRectExForDpi(&frame, windowedStyle, FALSE, WS_EX_APPWINDOW, dpi);
            const auto width = frame.right - frame.left, height = frame.bottom - frame.top;
            placement.left = work.left + (work.right - work.left - width) / 2;
            placement.top = work.top + (work.bottom - work.top - height) / 2;
            placement.right = placement.left + width;
            placement.bottom = placement.top + height;
        }
        SetWindowLongPtrW(window, GWL_STYLE, (fullscreen ? fullscreenStyle : windowedStyle) |
                          (IsWindowVisible(window) ? WS_VISIBLE : 0));
        SetWindowPos(window, nullptr, placement.left, placement.top, placement.right - placement.left,
                     placement.bottom - placement.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        update_toolbar();
        return true;
    }

    void switch_fullscreen() {
        fullscreen = !fullscreen;
        if (!apply_window_layout()) {
            fullscreen = !fullscreen;
            return;
        }
        preferences.fullscreen = fullscreen;
        save_preferences();
    }

    void preserve_window_ratio(WPARAM edge, RECT& proposed) const {
        RECT frame{};
        AdjustWindowRectExForDpi(&frame, windowedStyle, FALSE, WS_EX_APPWINDOW, GetDpiForWindow(window));
        const auto borderWidth = frame.right - frame.left;
        const auto borderHeight = frame.bottom - frame.top;
        if (edge == WMSZ_TOP || edge == WMSZ_BOTTOM) {
            const auto height = (std::max)(1L, proposed.bottom - proposed.top - borderHeight);
            proposed.right = proposed.left + MulDiv(height, mode.width, mode.height) + borderWidth;
        } else {
            const auto width = (std::max)(1L, proposed.right - proposed.left - borderWidth);
            const auto height = MulDiv(width, mode.height, mode.width) + borderHeight;
            if (edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT) proposed.top = proposed.bottom - height;
            else proposed.bottom = proposed.top + height;
        }
    }

    static LRESULT CALLBACK toolbar_proc(HWND overlay, UINT message, WPARAM w, LPARAM l) {
        if (message == WM_NCCREATE) {
            const auto create = reinterpret_cast<CREATESTRUCTW*>(l);
            SetWindowLongPtrW(overlay, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* state = reinterpret_cast<State*>(GetWindowLongPtrW(overlay, GWLP_USERDATA));
        if (!state) return DefWindowProcW(overlay, message, w, l);
        if (overlay == state->fpsWindow || overlay == state->inputNotice || overlay == state->qualityWindow) {
            switch (message) {
            case WM_NCHITTEST: return HTTRANSPARENT;
            case WM_ERASEBKGND: return 1;
            case WM_PAINT: {
                PAINTSTRUCT paint{};
                const auto dc = BeginPaint(overlay, &paint);
                RECT area{};
                GetClientRect(overlay, &area);
                ui::paint_toolbar(dc, area, state->appearance, {});
                const auto label = overlay == state->fpsWindow ? state->fpsLabel.c_str() :
                    overlay == state->qualityWindow ? state->qualityLabel.c_str() : state->inputNoticeText;
                if (label) state->appearance.text(dc, area, label, ui::Type::body,
                    state->appearance.colors().text, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
                EndPaint(overlay, &paint);
                return 0;
            }
            case WM_NCDESTROY:
                if (overlay == state->fpsWindow) state->fpsWindow = nullptr;
                else if (overlay == state->qualityWindow) state->qualityWindow = nullptr;
                else state->inputNotice = nullptr;
                break;
            }
            return DefWindowProcW(overlay, message, w, l);
        }
        switch (message) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_SETCURSOR: {
            POINT point{};
            if (state->toolbarDrag || (state->revealAmount == positionScale && GetCursorPos(&point) &&
                ScreenToClient(overlay, &point) && point.x >= 0 && point.x < ui::ToolbarLayout::grip_width(state->appearance))) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                return TRUE;
            }
            break;
        }
        case WM_MOUSEMOVE:
            if (state->toolbarDrag) {
                POINT cursor{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                ClientToScreen(overlay, &cursor);
                state->move_toolbar(cursor);
            } else if (!state->timerPeriod || state->revealAmount < positionScale) {
                state->reveal_toolbar();
            }
            return 0;
        case WM_LBUTTONDOWN:
            if (state->revealAmount == positionScale && GET_X_LPARAM(l) >= 0 &&
                GET_X_LPARAM(l) < ui::ToolbarLayout::grip_width(state->appearance)) {
                RECT frame{};
                GetWindowRect(overlay, &frame);
                SetCapture(overlay);
                if (GetCapture() == overlay)
                    state->toolbarDrag = ToolbarDrag{{GET_X_LPARAM(l), GET_Y_LPARAM(l)}, {frame.left, frame.top}};
            }
            return 0;
        case WM_LBUTTONUP:
            if (state->toolbarDrag) {
                POINT cursor{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                ClientToScreen(overlay, &cursor);
                state->move_toolbar(cursor);
                state->finish_toolbar_drag(true);
            }
            return 0;
        case WM_CAPTURECHANGED: case WM_CANCELMODE:
            if (state->toolbarDrag) state->finish_toolbar_drag(false);
            return 0;
        case WM_TIMER:
            if (w == toolbarTimer) { state->animate_toolbar(); return 0; }
            break;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            const auto dc = BeginPaint(overlay, &paint);
            RECT area{};
            GetClientRect(overlay, &area);
            const auto height = state->toolbar_size().cy;
            const RECT body{0, area.bottom - height, area.right, area.bottom};
            if (state->revealAmount == 0) {
                const auto color = state->appearance.colors().muted;
                const auto previous = SetDCBrushColor(dc, color);
                FillRect(dc, &area, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
                SetDCBrushColor(dc, previous);
            } else {
                ui::paint_toolbar(dc, body, state->appearance, {});
                const RECT grip{0, body.top, ui::ToolbarLayout::grip_width(state->appearance), body.bottom};
                ui::ToolbarLayout::paint_grip(dc, grip, state->appearance, state->appearance.colors().muted);
            }
            EndPaint(overlay, &paint);
            return 0;
        }
        case WM_COMMAND:
            switch (LOWORD(w)) {
            case showViews: state->show_view_menu(); return 0;
            case toggleFullscreen: state->switch_fullscreen(); return 0;
            case minimizeViewer: ShowWindow(state->window, SW_MINIMIZE); return 0;
            case disconnect: PostMessageW(state->window, WM_CLOSE, 0, 0); return 0;
            case showCurrent: case showExtended: case showGuestDisplay: case toggleRemoteShortcuts: case toggleFps:
            case toggleAudio: case toggleInterpolation: case toggleEnhancement: case toggleRelativePointer:
            case source30: case source60:
            case resolution1080: case resolution1440: case resolution2160:
                state->apply_view_command(LOWORD(w));
                return 0;
            }
            if ((LOWORD(w) >= rateLowest && LOWORD(w) <= rateHighest) ||
                (LOWORD(w) >= bufferLowest && LOWORD(w) <= bufferHighest)) {
                state->apply_view_command(LOWORD(w));
                return 0;
            }
            break;
        case WM_NCDESTROY: state->toolbar = nullptr; break;
        }
        return DefWindowProcW(overlay, message, w, l);
    }

    void create_toolbar(HINSTANCE instance) {
        WNDCLASSW klass{};
        klass.hInstance = instance;
        klass.lpszClassName = toolbarClass;
        klass.lpfnWndProc = toolbar_proc;
        klass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassW(&klass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw Error{L"원격 제어 툴바를 등록할 수 없습니다."};
        toolbar = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, toolbarClass, L"원격 화면 제어",
                  WS_POPUP, 0, 0, 0, 0, window, nullptr, instance, this);
        if (!toolbar) throw Error{L"원격 제어 툴바를 열 수 없습니다."};
        const auto button = [&](int command, const wchar_t* label) {
            const auto control = CreateWindowExW(0, L"Button", label, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                0, 0, 0, 0, toolbar, reinterpret_cast<HMENU>(static_cast<INT_PTR>(command)), instance, nullptr);
            if (!control) throw Error{L"원격 제어 버튼을 만들 수 없습니다."};
            ui::add_tooltip(control, label);
            return control;
        };
        viewButton = button(showViews, L"보는 화면과 시스템 단축키 설정");
        fullscreenButton = button(toggleFullscreen, L"창으로 보기");
        minimizeButton = button(minimizeViewer, L"최소화");
        closeButton = button(disconnect, L"연결 끊기 (Ctrl+Shift+F12)");
        update_toolbar();
    }

    struct Attempt {
        ConnectionPath path{ConnectionPath::lan};
        std::chrono::steady_clock::time_point firstFrame{};
        std::atomic<bool> sendInterrupted{};
    };

    [[nodiscard]] bool wants_audio() const {
        return audioSupported.load() && audioRequest.enabled() && playbackState.load() == AudioState::ready;
    }

    void update_audio_request(Channel& channel, bool& requested) const {
        const auto wanted = wants_audio();
        if (wanted == requested) return;
        const char value = wanted ? 1 : 0;
        channel.send(Message::audioControl, {&value, 1});
        requested = wanted;
    }

    void write_input(Channel& channel, HWND target, View view, Clipboard* clipboard, std::stop_token stop) {
        using Clock = std::chrono::steady_clock;
        std::optional<GamepadSource> gamepad;
        std::optional<GamepadReport> previousPad;
        bool requestedAudio{};
        auto padRefresh = Clock::now(), nextPad = padRefresh, keepAlive = padRefresh + 2s;
        while (!stop.stop_requested()) {
            update_audio_request(channel, requestedAudio);
            const bool padEnabled = view == View::game && gamepadAvailable.load();
            const auto now = Clock::now();
            if (padEnabled && now >= nextPad) {
                if (!gamepad) gamepad.emplace();
                const bool focused = GetForegroundWindow() == target;
                const GamepadReport report = focused ? gamepad->read() : GamepadReport{};
                nextPad = now + (focused ? 10ms : 50ms);
                if (previousPad != report || now >= padRefresh) {
                    channel.send(Message::gamepad, report);
                    previousPad = report;
                    padRefresh = now + 250ms;
                    keepAlive = now + 2s;
                }
            }
            Outgoing message{Message::keepAlive};
            bool sendClipboard{};
            {
                std::unique_lock hold(lock);
                changed.wait_until(hold, stop, padEnabled ? std::min(keepAlive, nextPad) : keepAlive, [&] {
                    return switchToLan.load() || !outgoing.empty() || (clipboard && clipboard->ready()) ||
                           (view == View::game && gamepadAvailable.load() != padEnabled) || wants_audio() != requestedAudio;
                });
                if (stop.stop_requested()) break;
                if (switchToLan.load()) { channel.stop(); break; }
                sendClipboard = clipboard && clipboard->ready();
                if (!outgoing.empty()) {
                    message = outgoing.front();
                    outgoing.pop_front();
                } else if (!sendClipboard && (wants_audio() != requestedAudio || Clock::now() < keepAlive)) continue;
            }
            write_viewer_message(channel, clipboard, message, sendClipboard, stop, inputGeneration);
            keepAlive = Clock::now() + 2s;
        }
    }

    void run_session(HWND target, Mode& initialMode, std::stop_token stop, Attempt& attempt, bool previouslyConnected) {
        std::unique_ptr<Channel> channel;
        try {
            channel = remote::connect(address, id, identity, initialMode, stop, localApps, directEndpoint);
        } catch (const Error& failure) {
            if (previouslyConnected || !failure.unavailable || lanFallback.empty() || stop.stop_requested()) throw;
            address = std::exchange(lanFallback, {});
            directEndpoint.reset();
            channel = remote::connect(address, id, identity, initialMode, stop, localApps);
        }
        attempt.path = channel->connection_path();
        const bool wifiDirect = attempt.path == ConnectionPath::wifiDirect;
        LinkQuality linkQuality;
        auto nextQuality = std::chrono::steady_clock::now();
        std::vector<char> payload;
        if (initialMode.view == View::game) {
            const auto available = read_game_catalog(*channel);
            if (std::ranges::find(available, game, &AvailableGame::id) == available.end())
                throw Error{L"선택한 게임이 호스트 목록에서 삭제됐습니다."};
            channel->send(Message::gameSelect, game);
        }
        const auto encodedMode = channel->receive_ready(initialMode);
        const bool lowerRates = supports_4k_low_rates(encodedMode.width, encodedMode.height);
        {
            unsigned saved{};
            std::ifstream preference(rate_file({encodedMode.width, encodedMode.height}));
            const auto wanted = (preference >> saved) && valid_video_rate(saved, lowerRates) ? saved : defaultVideoRate;
            const char parameter = static_cast<char>(wanted);
            channel->send(Message::videoRate, {&parameter, 1});
            const auto response = channel->receive(payload);
            if (response == Message::status) throw Error{wide({payload.data(), payload.size()})};
            if (response != Message::videoRate || payload.size() != 1 || payload[0] != parameter)
                throw Error{L"상대 PC에서 초기 영상 비트레이트를 적용하지 못했습니다."};
            PostMessageW(target, videoRateInitialized, MAKEWPARAM(encodedMode.width, encodedMode.height),
                         MAKELPARAM(wanted, lowerRates));
        }
        if (initialMode.view == View::game) channel->send(Message::appInputMode);
        const DisplaySize output{initialMode.width, initialMode.height};
        DisplayPresenter player(target, output, stop);
        VideoDecoder decoder(player.device(), encodedMode.width, encodedMode.height);
        auto presenter = std::make_unique<FramePresenter>(player.device(), decoder.planes(), output);
        if (interpolateFrames.load()) presenter->initialize_interpolation();
        if (enhanceVideo.load()) presenter->initialize_enhancement();
        // The Linux host shares a transport with software-encoded video. Keep 100 ms
        // of audio ready before starting or recovering from an underrun.
        AudioBuffer playback(initialMode.remoteLogin ? 5 : 0);
        std::jthread audioWorker;
        const bool streamAudio = channel->can_stream_audio();
        audioSupported.store(streamAudio);
        if (streamAudio) {
            audioWorker = std::jthread([&](std::stop_token audioStop) {
                play_remote_audio(audioStop, playback, audioRequest, playbackState, [&] {
                    std::lock_guard hold(lock);
                    changed.notify_one();
                });
            });
        }
        sourceFpsSwitchAvailable.store(channel->can_switch_source_fps());
        std::unique_ptr<Clipboard> clipboard;
        if (channel->shares_clipboard()) {
            clipboard = std::make_unique<Clipboard>(identity / L"Clipboard", [&] {
                std::lock_guard hold(lock);
                changed.notify_one();
            });
        }
        std::jthread writer([&](std::stop_token token) {
            try {
                write_input(*channel, target, initialMode.view, clipboard.get(), token);
            } catch (const Error& failure) {
                attempt.sendInterrupted.store(failure.interrupted || failure.unavailable);
                channel->stop();
            } catch (const TlsPeerClosed&) {
                attempt.sendInterrupted.store(true);
                channel->stop();
            } catch (...) { channel->stop(); }
        });
        struct StopWriter {
            Channel& channel;
            std::jthread& writer;
            ~StopWriter() { writer.request_stop(); channel.stop(); }
        } close{*channel, writer};
        using Clock = std::chrono::steady_clock;
        timedPlaybackAvailable.store(true);
        RemotePlayout playout(initialMode.framesPerSecond);
        IncomingFrames incoming;
        const auto playAudio = [&](std::span<const char> samples) {
            if (!streamAudio || samples.empty() || samples.size() % audioFrameBytes)
                throw Error{L"상대 PC가 올바르지 않은 오디오 데이터를 보냈습니다."};
            if (audioRequest.enabled() && playbackState.load() == AudioState::ready) playback.write(samples);
        };
        std::jthread videoReceiver([&](std::stop_token readStop) {
            std::vector<char> data, video;
            try {
                const auto buffer = incoming.buffer_selector(data, video);
                while (!readStop.stop_requested()) {
                    const auto type = channel->receive(data, nullptr, buffer);
                    if (type == Message::audioSamples) {
                        playAudio(data);
                        continue;
                    }
                    const auto received = Clock::now();
                    auto& message = type == Message::timedFrame ? video : data;
                    if (!incoming.push({type, received, std::move(message)}, readStop)) return;
                }
            } catch (...) {
                incoming.fail(std::current_exception(), true);
            }
        });
        std::jthread datagramReceiver;
        if (channel->uses_video_datagrams()) {
            datagramReceiver = std::jthread([&](std::stop_token readStop) {
                try {
                    channel->receive_video_datagrams(readStop, [&](std::vector<char>&& frame) {
                        return incoming.push({Message::timedFrame, Clock::now(), std::move(frame)}, readStop);
                    });
                } catch (...) {
                    incoming.fail(std::current_exception(), true);
                }
                if (!readStop.stop_requested()) channel->stop();
            });
        }
        struct StopReceiver {
            Channel& channel;
            std::jthread& reader;
            std::jthread& datagrams;
            ~StopReceiver() { reader.request_stop(); datagrams.request_stop(); channel.stop(); }
        } stopReceiver{*channel, videoReceiver, datagramReceiver};
        auto previousType = Message::ready;
        while (!stop.stop_requested()) {
            auto next = incoming.take(payload, previousType, stop);
            if (!next) break;
            payload = std::move(next->data);
            const auto received = next->received;
            const auto message = next->type;
            previousType = message;
            if (wifiDirect && attempt.firstFrame != std::chrono::steady_clock::time_point{} &&
                std::chrono::steady_clock::now() >= nextQuality) {
                nextQuality = std::chrono::steady_clock::now() + 2s;
                const auto rtt = channel->round_trip_millis();
                const bool warn = linkQuality.sample(rtt) && !lanFallback.empty();
                PostMessageW(target, linkQualityChanged, static_cast<WPARAM>(static_cast<intptr_t>(rtt)), warn);
            }
            switch (message) {
            case Message::appInputMode:
                if (initialMode.view != View::game || payload.size() != 1 ||
                    static_cast<unsigned char>(payload[0]) < appRelative ||
                    static_cast<unsigned char>(payload[0]) > appWindowGameUnavailable)
                    throw Error{L"상대 PC가 올바르지 않은 게임 입력 상태를 보냈습니다."};
                PostMessageW(target, appPointerChanged, payload[0], 0);
                break;
            case Message::appMenu:
                if (initialMode.view != View::game || payload.empty()) break;
                {
                    std::lock_guard guard(lock);
                    pendingAppMenu.assign(payload.begin(), payload.end());
                }
                PostMessageW(target, appMenuReady, 0, 0);
                break;
            case Message::gamepadStatus:
                if (initialMode.view != View::game || payload.size() != 1 || (payload[0] != 0 && payload[0] != 1))
                    throw Error{L"상대 PC가 올바르지 않은 게임패드 상태를 보냈습니다."};
                gamepadAvailable.store(payload[0] == 1);
                changed.notify_one();
                break;
            case Message::timedFrame: {
                const auto timing = read_timed_frame_header(payload.data());
                if (!timing.valid()) throw Error{L"원격 영상 시각이 올바르지 않습니다."};
                const auto due = playout.presentation_time(timing.capture_time(), received, 1000ll * bufferMs.load());
                const auto frame = std::span<const char>(payload).subspan(sizeof(timing));
                // Keep decoding references when a frame is already too late to show.
                const bool first = attempt.firstFrame == Clock::time_point{};
                const bool interpolate = interpolateFrames.load() && !interpolationUnavailable.load();
                auto displayDeadline = first ? Clock::time_point{} :
                    player.frame_deadline(due, received, timing.capture_time(), interpolate);
                const bool hidden = minimized.load(std::memory_order_relaxed);
                if (hidden) player.discard_history();
                const bool late = !RemotePlayout::fresh(displayDeadline, Clock::now());
                const bool prepareOutput = !hidden && (!late || !incoming.has_newer_video());
                if (late && prepareOutput) displayDeadline = {};
                if (!decoder.decode(std::as_bytes(frame), prepareOutput) || !prepareOutput) break;
                if (minimized.load(std::memory_order_relaxed)) {
                    player.discard_history();
                    break;
                }
                const auto presentation = player.show_frame(*presenter, displayDeadline, timing.capture_time(),
                                                            interpolate, enhanceVideo.load());
                if (presentation.interpolationUnavailable) interpolationUnavailable.store(true);
                if (presentation.preparationTimedOut)
                    preparationTimeouts.fetch_add(1, std::memory_order_relaxed);
                if (presentation.presentationTimedOut)
                    presentationTimeouts.fetch_add(1, std::memory_order_relaxed);
                if (presentation.nvidiaRepeated)
                    nvidiaRepeatedFrames.fetch_add(1, std::memory_order_relaxed);
                if (recordFps.load(std::memory_order_relaxed)) {
                    std::lock_guard hold(fpsLock);
                    fpsMeter.presented(presentation.intermediateAt, false);
                    fpsMeter.presented(presentation.originalAt, true);
                }
                if (!presentation.original) break;
                videoEnhanced.store(presentation.enhanced);
                if (first) {
                    attempt.firstFrame = Clock::now();
                    videoReady.store(true);
                    PostMessageW(target, videoInitialized, static_cast<WPARAM>(attempt.path), 0);
                }
                break;
            }
            case Message::clipboard:
                if (clipboard) clipboard->accept(payload);
                break;
            case Message::inputStatus:
                if (payload.size() != 1 || static_cast<unsigned char>(payload[0]) >
                        static_cast<unsigned char>(InputStatus::rejected))
                    throw Error{L"상대 PC가 올바르지 않은 입력 상태를 보냈습니다."};
                PostMessageW(target, inputStatusChanged, static_cast<unsigned char>(payload[0]), 0);
                break;
            case Message::keepAlive: break;
            case Message::videoRate:
                if (payload.size() != 1 ||
                    !valid_video_rate(static_cast<unsigned char>(payload[0]), lowerRates))
                    throw Error{L"상대 PC가 올바르지 않은 영상 비트레이트를 보냈습니다."};
                PostMessageW(target, videoRateChanged, static_cast<unsigned char>(payload[0]), 0);
                break;
            case Message::sourceFps: {
                if (payload.size() != 1 || (payload[0] != 30 && payload[0] != 60))
                    throw Error{L"상대 PC가 올바르지 않은 원본 프레임률을 보냈습니다."};
                const auto fps = static_cast<unsigned char>(payload[0]);
                if (fps != initialMode.framesPerSecond) {
                    initialMode.framesPerSecond = fps;
                    playout = RemotePlayout(fps);
                    player.discard_history();
                }
                PostMessageW(target, sourceFpsChanged, fps, 0);
                break;
            }
            case Message::audioStatus:
                if (!streamAudio || payload.size() != 1 ||
                    static_cast<unsigned char>(payload[0]) > static_cast<unsigned char>(AudioState::unavailable))
                    throw Error{L"상대 PC가 올바르지 않은 오디오 상태를 보냈습니다."};
                hostAudioState.store(static_cast<AudioState>(payload[0]));
                break;
            case Message::cursorShape:
                if (!channel->can_receive_cursor() || payload.size() != 1 ||
                    static_cast<unsigned char>(payload[0]) > static_cast<unsigned char>(CursorShape::hidden))
                    throw Error{L"상대 PC가 올바르지 않은 포인터 모양을 보냈습니다."};
                PostMessageW(target, cursorChanged, static_cast<unsigned char>(payload[0]), 0);
                break;
            case Message::status: throw Error{wide({payload.data(), payload.size()})};
            default: throw Error{L"상대 PC가 올바르지 않은 원격 화면 메시지를 보냈습니다."};
            }
        }
    }

    void run(HWND target, Mode initialMode, std::stop_token stop) {
        bool canReconnect = false;
        size_t retried = 0;
        while (!stop.stop_requested()) {
            Attempt attempt{};
            std::wstring failureText;
            bool interrupted = false;
            try {
                run_session(target, initialMode, stop, attempt, canReconnect);
                break;
            } catch (const Error& failure) {
                failureText = failure.message;
                interrupted = failure.interrupted || failure.unavailable || attempt.sendInterrupted.load();
            } catch (const TlsPeerClosed&) {
                failureText = L"상대 기기가 원격 연결을 닫았습니다.";
                interrupted = true;
            } catch (const std::exception& failure) {
                failureText = wide(failure.what());
            }
            videoReady.store(false);
            if (stop.stop_requested()) break;
            if (switchToLan.exchange(false) && !lanFallback.empty()) {
                address = std::exchange(lanFallback, {});
                directEndpoint.reset();
                canReconnect = false;
                retried = 0;
                std::lock_guard hold(lock);
                outgoing.clear();
                PostMessageW(target, reconnecting, 0, 0);
                continue;
            }
            if (attempt.firstFrame != std::chrono::steady_clock::time_point{}) {
                canReconnect = attempt.path != ConnectionPath::lan && attempt.path != ConnectionPath::ethernet;
                if (std::chrono::steady_clock::now() - attempt.firstFrame >= 10s) retried = 0;
            }
            std::unique_lock hold(lock);
            outgoing.clear();
            if (!canReconnect || !interrupted || retried == reconnectDelays.size()) {
                error = std::move(failureText);
                break;
            }
            audioSupported.store(false);
            playbackState.store(AudioState::starting);
            hostAudioState.store(AudioState::starting);
            sourceFpsSwitchAvailable.store(false);
            PostMessageW(target, reconnecting, 0, 0);
            changed.wait_for(hold, stop, reconnectDelays[retried++], [] { return false; });
        }
        videoReady.store(false);
        PostMessageW(target, finished, 0, 0);
    }

    void queue(Message type, std::span<const char> payload = {}, bool paste = false) {
        if (!worker.joinable() || worker.get_stop_token().stop_requested()) return;
        Outgoing message{type, {}, payload.size(), paste};
        std::ranges::copy(payload, message.payload.begin());
        bool accepted;
        {
            std::lock_guard hold(lock);
            if (!videoReady.load()) return;
            if (type == Message::release) ++inputGeneration;
            message.inputGeneration = inputGeneration.load();
            accepted = enqueue_viewer_message(outgoing, message);
        }
        if (accepted) changed.notify_one();
        else worker.request_stop();
    }

    void point(LPARAM value) {
        if (relativePointer) return;
        RECT client{};
        if (!GetClientRect(window, &client) || !client.right || !client.bottom) return;
        const auto x = std::clamp(MulDiv(GET_X_LPARAM(value), mode.width, client.right), 0, static_cast<int>(mode.width) - 1);
        const auto y = std::clamp(MulDiv(GET_Y_LPARAM(value), mode.height, client.bottom), 0, static_cast<int>(mode.height) - 1);
        queue(Message::pointer, pointer_event(static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y)));
    }

    void release_relative_pointer() {
        if (pointerClipped) ClipCursor(nullptr);
        pointerClipped = false;
    }

    void set_relative_pointer(bool enabled) {
        if (enabled) {
            static const bool registered = [] {
                const RAWINPUTDEVICE mouse{1, 2, 0, nullptr};
                return RegisterRawInputDevices(&mouse, 1, sizeof(mouse)) != FALSE;
            }();
            relativePointer = registered;
        } else relativePointer = false;
        clip_relative_pointer();
        POINT point{};
        if (GetForegroundWindow() == window && GetCursorPos(&point) && WindowFromPoint(point) == window) {
            SetCursor(relativePointer ? nullptr : cursor_handle(cursorShape));
            if (!relativePointer && ScreenToClient(window, &point)) this->point(MAKELPARAM(point.x, point.y));
        }
    }

    void prepare_mouse_event(LPARAM coordinates) {
        if (relativePointer && nativeRelativeAvailable)
            queue(Message::relativePointer, pointer_event(0, 0));
        else point(coordinates);
    }

    void clip_relative_pointer() {
        if (!relativePointer || !videoReady.load() || inMenuLoop || closing || IsIconic(window) || GetFocus() != window ||
            GetForegroundWindow() != window) {
            release_relative_pointer();
            return;
        }
        RECT client{};
        if (GetClientRect(window, &client) && client.right && client.bottom) {
            MapWindowPoints(window, nullptr, reinterpret_cast<POINT*>(&client), 2);
            if (ClipCursor(&client)) pointerClipped = true;
        }
    }

    void read_relative_pointer(HRAWINPUT input) {
        if (!relativePointer || inMenuLoop || GetForegroundWindow() != window) return;
        RAWINPUT raw{};
        UINT bytes = sizeof(raw);
        if (GetRawInputData(input, RID_INPUT, &raw, &bytes, sizeof(RAWINPUTHEADER)) == UINT(-1) ||
            raw.header.dwType != RIM_TYPEMOUSE || (raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) return;
        const auto x = std::clamp(raw.data.mouse.lLastX, static_cast<LONG>(SHRT_MIN), static_cast<LONG>(SHRT_MAX));
        const auto y = std::clamp(raw.data.mouse.lLastY, static_cast<LONG>(SHRT_MIN), static_cast<LONG>(SHRT_MAX));
        if (x || y) queue(Message::relativePointer,
                          pointer_event(static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y)));
    }

    void show_app_menu() {
        std::string packet;
        {
            std::lock_guard guard(lock);
            packet.swap(pendingAppMenu);
        }
        if (packet.empty() || inMenuLoop || GetForegroundWindow() != window || !videoReady.load()) return;
        const HMENU root = CreatePopupMenu();
        if (!root) return;
        const std::unique_ptr<std::remove_pointer_t<HMENU>, decltype(&DestroyMenu)> menu(root, DestroyMenu);
        std::array<HMENU, 8> levels{root};
        const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(packet[i]); };
        for (std::size_t offset = 0; offset < packet.size();) {
            if (packet.size() - offset < 8) return;
            const auto depth = byte(offset);
            const auto flags = byte(offset + 1);
            const auto token = std::uint32_t{byte(offset + 2)} | (std::uint32_t{byte(offset + 3)} << 8) |
                               (std::uint32_t{byte(offset + 4)} << 16) | (std::uint32_t{byte(offset + 5)} << 24);
            const std::size_t length = byte(offset + 6) | (static_cast<unsigned>(byte(offset + 7)) << 8);
            offset += 8;
            if (depth >= levels.size() || !levels[depth] || length > packet.size() - offset) return;
            const auto parent = levels[depth];
            std::fill(levels.begin() + depth + 1, levels.end(), nullptr);
            if (flags & menuSeparator) AppendMenuW(parent, MF_SEPARATOR, 0, nullptr);
            else {
                const auto label = wide(std::string_view(packet).substr(offset, length));
                UINT style = (flags & menuDisabled ? MF_GRAYED : 0) | (flags & menuChecked ? MF_CHECKED : 0);
                if ((flags & menuParent) && depth + 1u < levels.size()) {
                    if (const auto submenu = CreatePopupMenu()) {
                        if (AppendMenuW(parent, style | MF_POPUP, reinterpret_cast<UINT_PTR>(submenu), label.c_str()))
                            levels[depth + 1] = submenu;
                        else DestroyMenu(submenu);
                    }
                } else AppendMenuW(parent, style | (token ? 0 : MF_GRAYED), token, label.c_str());
            }
            offset += length;
        }
        release_pointer();
        if (GetCapture() == window) ReleaseCapture();
        const auto selected = ui::track_popup_menu(appearance, root, TPM_RETURNCMD | TPM_NONOTIFY,
                                                    appMenuAnchor.x, appMenuAnchor.y, window);
        if (selected) queue(Message::appMenuSelect, pointer_event(static_cast<std::uint16_t>(selected),
                                                                  static_cast<std::uint16_t>(selected >> 16)));
    }

    void release_pointer() {
        for (unsigned button = 0; button < capturedButtons.size(); ++button) {
            if (capturedButtons[button]) queue(Message::button, button_event(static_cast<MouseButton>(button), false));
        }
        capturedButtons.reset();
    }

    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM w, LPARAM l) {
        if (message == WM_NCCREATE) {
            const auto create = reinterpret_cast<CREATESTRUCTW*>(l);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* state = reinterpret_cast<State*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!state) return DefWindowProcW(window, message, w, l);
        switch (message) {
        case WM_SETCURSOR:
            if (reinterpret_cast<HWND>(w) == window && LOWORD(l) == HTCLIENT) {
                SetCursor(state->relativePointer ? nullptr : cursor_handle(state->cursorShape));
                return TRUE;
            }
            break;
        case cursorChanged: {
            state->cursorShape = static_cast<CursorShape>(w);
            POINT point{};
            if (GetCapture() == window ||
                (GetCursorPos(&point) && WindowFromPoint(point) == window && GetForegroundWindow() == window))
                SetCursor(state->relativePointer ? nullptr : cursor_handle(state->cursorShape));
            return 0;
        }
        case appPointerChanged:
            state->runnerRelativeAvailable = w == appWindowGame || w == appWindowGameRelative || w == appWindowGameUnavailable;
            state->nativeAppMenu = w == appWindowGame || w == appWindowGameUnavailable;
            state->nativeRelativeAvailable = w == appNativeGame;
            state->set_relative_pointer(w == appRelative || w == appWindowGameRelative);
            if (w == appWindowGameUnavailable)
                MessageBoxW(window, L"이 게임 창에서 상대 마우스 입력을 연결할 수 없습니다.",
                            L"FW3 Transfer 게임 실행", MB_OK | MB_ICONINFORMATION);
            return 0;
        case appMenuReady:
            state->show_app_menu();
            return 0;
        case WM_INPUT:
            state->read_relative_pointer(reinterpret_cast<HRAWINPUT>(l));
            break; // DefWindowProc frees the foreground raw input packet.
        case WM_SETFOCUS:
            state->clip_relative_pointer();
            break;
        case WM_ENTERMENULOOP:
            state->inMenuLoop = true;
            state->release_relative_pointer();
            break;
        case WM_EXITMENULOOP:
            state->inMenuLoop = false;
            state->clip_relative_pointer();
            break;
        case WM_SIZE:
            state->minimized.store(w == SIZE_MINIMIZED, std::memory_order_relaxed);
            [[fallthrough]];
        case WM_MOVE: case WM_SHOWWINDOW:
            if (message == WM_SHOWWINDOW && !w) state->release_relative_pointer();
            else state->clip_relative_pointer();
            state->layout_toolbar();
            state->layout_fps();
            state->layout_input_notice();
            break;
        case refreshFps:
            state->fpsRefreshPending.store(false, std::memory_order_relaxed);
            if (state->fpsWindow) state->sample_fps();
            return 0;
        case WM_SIZING:
            if (!state->fullscreen) state->preserve_window_ratio(w, *reinterpret_cast<RECT*>(l));
            return TRUE;
        case WM_DPICHANGED:
            if (!state->fullscreen) ui::apply_dpi_rect(window, *reinterpret_cast<const RECT*>(l));
            state->update_icon(LOWORD(w));
            state->update_toolbar();
            return 0;
        case WM_MOUSEMOVE: state->point(l); return 0;
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_XBUTTONDOWN:
        case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP: case WM_XBUTTONUP: {
            if (!state->videoReady.load()) return 0;
            const bool down = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN ||
                              message == WM_MBUTTONDOWN || message == WM_XBUTTONDOWN;
            MouseButton button = MouseButton::left;
            if (message == WM_RBUTTONDOWN || message == WM_RBUTTONUP) button = MouseButton::right;
            if (message == WM_MBUTTONDOWN || message == WM_MBUTTONUP) button = MouseButton::middle;
            if (message == WM_XBUTTONDOWN || message == WM_XBUTTONUP)
                button = GET_XBUTTON_WPARAM(w) == XBUTTON1 ? MouseButton::back : MouseButton::forward;
            state->prepare_mouse_event(l);
            if (down && button == MouseButton::left && state->nativeAppMenu) {
                state->appMenuAnchor = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                ClientToScreen(window, &state->appMenuAnchor);
                state->queue(Message::appMenuPress);
            } else state->queue(Message::button, button_event(button, down));
            state->capturedButtons.set(static_cast<unsigned>(button), down);
            if (down) SetCapture(window);
            else if (state->capturedButtons.none() && GetCapture() == window)
                ReleaseCapture();
            return message == WM_XBUTTONDOWN || message == WM_XBUTTONUP ? TRUE : 0;
        }
        case WM_CAPTURECHANGED:
            state->release_pointer();
            return 0;
        case WM_CANCELMODE:
            state->release_pointer();
            if (GetCapture() == window) ReleaseCapture();
            return 0;
        case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: {
            POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(window, &point);
            state->prepare_mouse_event(MAKELPARAM(point.x, point.y));
            state->queue(Message::wheel, wheel_event(GET_WHEEL_DELTA_WPARAM(w), message == WM_MOUSEHWHEEL));
            return 0;
        }
        case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP: {
            if (GetMessageExtraInfo() == static_cast<LPARAM>(forwardedInput) ||
                (state->keyboardHook && is_modifier(static_cast<DWORD>(w)))) return 0;
            const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
            if (down && w == VK_F12 && (GetKeyState(VK_CONTROL) & 0x8000) && (GetKeyState(VK_SHIFT) & 0x8000)) {
                PostMessageW(window, WM_CLOSE, 0, 0);
                return 0;
            }
            if (down && w == VK_F10 && (GetKeyState(VK_CONTROL) & 0x8000) && (GetKeyState(VK_SHIFT) & 0x8000)) {
                state->show_view_menu();
                return 0;
            }
            const auto scan = static_cast<unsigned char>((static_cast<ULONG_PTR>(l) >> 16) & 0xff);
            if (const auto ime = korean_ime_scan(static_cast<DWORD>(w), scan, GetKeyboardLayout(0))) {
                if (down && !(l & (1LL << 30))) state->queue(Message::key, key_event(ime, true, true));
                return 0;
            }
            if (is_shift(static_cast<DWORD>(w))) state->queue(Message::key, shift_event(static_cast<DWORD>(w), scan, down));
            else if (scan) {
                const bool paste = down && ((w == 'V' && (GetKeyState(VK_CONTROL) & 0x8000)) ||
                                            (w == VK_INSERT && (GetKeyState(VK_SHIFT) & 0x8000)));
                state->queue(Message::key, key_event(scan, (l & (1 << 24)) != 0, down), paste);
            }
            return 0;
        }
        case WM_KILLFOCUS:
            state->release_relative_pointer();
            state->shortcutModifiers = 0;
            state->consumedShortcut = 0;
            state->capturedButtons.reset();
            state->queue(Message::release);
            return 0;
        case WM_COMMAND:
            if (LOWORD(w) == showViews) { state->show_view_menu(); return 0; }
            break;
        case WM_DISPLAYCHANGE: {
            MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
            if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONULL), &monitor) &&
                monitor.rcMonitor.right - monitor.rcMonitor.left == static_cast<LONG>(state->monitorSize.width) &&
                monitor.rcMonitor.bottom - monitor.rcMonitor.top == static_cast<LONG>(state->monitorSize.height)) return 0;
            state->worker.request_stop();
            return 0;
        }
        case WM_CLOSE:
            state->closing = true;
            state->release_relative_pointer();
            state->requestedMode.reset();
            state->worker.request_stop();
            return 0;
        case inputStatusChanged:
            state->show_input_status(static_cast<InputStatus>(w));
            return 0;
        case reconnecting:
            if (!state->closing && !state->worker.get_stop_token().stop_requested()) {
                state->connection.reset();
                state->show_quality({});
                state->capturedButtons.reset();
                if (GetCapture() == window) ReleaseCapture();
                state->cursorShape = CursorShape::arrow;
                state->relativePointer = false;
                state->nativeRelativeAvailable = false;
                state->runnerRelativeAvailable = false;
                state->nativeAppMenu = false;
                state->release_relative_pointer();
                state->rateResolution = {};
                state->pendingRate = 0;
                state->requestedSourceFps = 0;
                SetWindowTextW(window, (state->name + L" · 다시 연결 중 | FW3 Transfer").c_str());
                state->show_notice(L"원격 화면에 다시 연결하고 있습니다…");
            }
            return 0;
        case linkQualityChanged: {
            const auto rtt = static_cast<int>(static_cast<intptr_t>(w));
            if (state->closing || !state->videoReady.load()) return 0;
            const wchar_t* bars = rtt < 0 ? L"—" : rtt >= weakRoundTripMs ? L"▂··" : rtt >= 40 ? L"▂▄·" : L"▂▄▆";
            const auto label = rtt < 0 ? std::wstring(bars) : std::wstring(bars) + L" " + std::to_wstring(rtt) + L" ms";
            state->show_quality(label);
            SetWindowTextW(window, (state->name + L" · Wi-Fi Direct " + label + L" | FW3 Transfer (Ctrl+Shift+F12)").c_str());
            if (l && MessageBoxW(window, L"Wi-Fi Direct 응답이 느립니다. 일반 연결로 전환할까요?",
                                 L"Wi-Fi Direct 연결 품질", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES &&
                !state->closing) {
                state->switchToLan.store(true);
                state->changed.notify_all();
            }
            return 0;
        }
        case videoInitialized:
            state->connection = static_cast<ConnectionPath>(w);
            state->clip_relative_pointer();
            SetWindowTextW(window, (state->name + L" · " + viewer_connection_label(state->connection) +
                                      L" | FW3 Transfer (Ctrl+Shift+F12)").c_str());
            state->show_input_status(InputStatus::available);
            if (state->rememberConnectedMode && !state->requestedMode &&
                !state->worker.get_stop_token().stop_requested()) {
                state->rememberConnectedMode = false;
                const auto preferredView = state->mode.view == View::guestDisplay
                    ? state->preferences.view : state->mode.view;
                const auto resolution = std::ranges::find(streamResolutions,
                    StreamResolution{state->mode.width, state->mode.height});
                const unsigned preferredHeight = !state->androidHost && state->mode.view != View::game &&
                    resolution != streamResolutions.end() ? resolution->height : state->preferences.streamHeight;
                if (state->preferences.view != preferredView ||
                    state->preferences.sourceFps != state->mode.framesPerSecond ||
                    state->preferences.streamHeight != preferredHeight) {
                    state->preferences.view = preferredView;
                    state->preferences.sourceFps = state->mode.framesPerSecond;
                    state->preferences.streamHeight = preferredHeight;
                    state->save_preferences();
                }
            }
            return 0;
        case videoRateInitialized:
            state->rateResolution = {LOWORD(w), HIWORD(w)};
            state->activeRate = LOWORD(l);
            state->lowerRatesAvailable = HIWORD(l) != 0;
            return 0;
        case videoRateChanged: {
            const auto requested = std::exchange(state->pendingRate, 0u);
            state->activeRate = static_cast<unsigned>(w);
            if (requested && requested != state->activeRate && !state->worker.get_stop_token().stop_requested())
                MessageBoxW(window, L"인코더가 비트레이트 변경을 적용하지 못했습니다. 저장된 값은 다음 연결에서 다시 적용합니다.",
                            L"FW3 Transfer 원격 제어", MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        case sourceFpsChanged: {
            const auto requested = std::exchange(state->requestedSourceFps, 0u);
            state->mode.framesPerSecond = static_cast<unsigned>(w);
            if (state->preferences.sourceFps != w) {
                state->preferences.sourceFps = static_cast<unsigned>(w);
                state->save_preferences();
            }
            if (requested && requested != w)
                state->show_notice(L"상대 PC가 기존 프레임률을 유지했습니다.");
            return 0;
        }
        case finished: {
            if (state->worker.joinable()) state->worker.join();
            if (const auto selected = state->requestedMode) {
                state->requestedMode.reset();
                state->mode = *selected;
                if (!state->fullscreen) state->apply_window_layout();
                state->update_toolbar();
                try { state->start(); return 0; }
                catch (const std::exception& failure) { state->error = wide(failure.what()); }
            }
            std::wstring failure;
            {
                std::lock_guard hold(state->lock);
                if (!state->closing) failure = state->error;
            }
            const auto owner = state->owner;
            state->disconnectedWithError = !failure.empty();
            DestroyWindow(window);
            if (!failure.empty()) MessageBoxW(owner, failure.c_str(), L"FW3 Transfer 원격 제어", MB_OK | MB_ICONWARNING);
            if (!owner) PostQuitMessage(state->disconnectedWithError ? 1 : 0);
            return 0;
        }
        case WM_NCDESTROY:
            state->release_relative_pointer();
            state->stop_fps();
            state->uninstall_keyboard_hook();
            if (state->toolbar) DestroyWindow(state->toolbar);
            if (state->fpsWindow) DestroyWindow(state->fpsWindow);
            if (state->qualityWindow) DestroyWindow(state->qualityWindow);
            if (state->inputNotice) DestroyWindow(state->inputNotice);
            state->window = nullptr;
            SetWindowLongPtrW(window, GWLP_USERDATA, 0);
            if (state->closed) state->closed();
            break;
        }
        return DefWindowProcW(window, message, w, l);
    }
};

Viewer::Viewer(HWND owner, std::wstring name, std::wstring address, std::string id, std::filesystem::path identity,
               std::optional<View> view, ui::Theme theme, bool android, std::string game,
               std::wstring lanFallback, bool localApps, std::function<void()> closed,
               std::optional<WifiDirectEndpoint> directEndpoint, bool remoteLogin, bool linuxHost)
    : state_(std::make_unique<State>()) {
    auto& state = *state_;
    state.owner = owner;
    state.name = std::move(name);
    state.androidHost = android;
    state.icon = android ? androidIcon : (remoteLogin || linuxHost) ? linuxIcon : windowsIcon;
    state.localApps = localApps;
    state.closed = std::move(closed);
    state.address = std::move(address);
    state.lanFallback = std::move(lanFallback);
    state.directEndpoint = std::move(directEndpoint);
    state.id = std::move(id);
    state.game = std::move(game);
    state.identity = std::move(identity);
    state.theme = theme;
    if (!valid_device_id(state.id)) throw Error{L"접속할 PC의 인증 키가 필요합니다."};
    if (view == View::game && !valid_game_id(state.game)) throw Error{L"등록된 게임 ID를 입력하세요."};
    state.preferencesPath = state.identity / (L"remote-view-" + wide(state.id) + L".txt");
    state.preferences = ViewerPreferences::load(state.preferencesPath);
    state.fullscreen = state.preferences.fullscreen;
    state.audioRequest.set(state.preferences.audio);
    state.bufferMs.store(state.preferences.bufferMs);
    state.interpolateFrames.store(state.preferences.interpolation);
    state.enhanceVideo.store(state.preferences.enhancement);
    state.rememberConnectedMode = owner != nullptr;
    std::ifstream position(state.identity / L"remote-toolbar.txt");
    POINT saved{};
    if (position >> saved.x >> saved.y; position && saved.x >= 0 && saved.x <= positionScale &&
        saved.y >= 0 && saved.y <= positionScale) state.toolbarPosition = saved;
    BOOL animations = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
    state.animations = animations != FALSE;
    POINT cursor{};
    GetCursorPos(&cursor);
    const auto monitor = owner ? MonitorFromWindow(owner, MONITOR_DEFAULTTOPRIMARY)
                               : MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    const auto size = active_display_size(monitor);
    state.monitorSize = size;
    if (size.width > 3840 || size.height > 2160) throw Error{L"원격 제어는 최대 3840 × 2160 화면을 지원합니다."};
    state.mode = {static_cast<std::uint16_t>(size.width), static_cast<std::uint16_t>(size.height),
                  view.value_or(state.preferences.view)};
    if (state.mode.view == View::game) state.mode = windowsAppMode;
    state.mode.remoteLogin = remoteLogin;
    if (!android && state.mode.view != View::game) {
        const auto resolution = std::ranges::find(streamResolutions, state.preferences.streamHeight,
                                                  &StreamResolution::height);
        if (resolution != streamResolutions.end()) {
            state.mode.width = resolution->width;
            state.mode.height = resolution->height;
        }
    }
    state.mode.framesPerSecond = state.preferences.sourceFps;
    if (!state.mode.valid()) throw Error{L"이 모니터의 해상도를 원격 제어에서 지원하지 않습니다."};
    MONITORINFO monitorInfo{sizeof(monitorInfo), {}, {}, 0};
    if (!GetMonitorInfoW(monitor, &monitorInfo)) throw Error{L"원격 화면을 표시할 모니터를 확인할 수 없습니다."};
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW klass{};
    klass.hInstance = instance;
    klass.lpszClassName = viewerClass;
    klass.lpfnWndProc = State::proc;
    klass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    klass.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    if (!RegisterClassW(&klass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        throw Error{L"원격 제어 창을 등록할 수 없습니다."};
    const auto caption = state.name + L" | FW3 Transfer (Ctrl+Shift+F12)";
    const auto& rect = monitorInfo.rcMonitor;
    const auto window = CreateWindowExW(WS_EX_APPWINDOW, viewerClass, caption.c_str(), fullscreenStyle,
        rect.left, rect.top, static_cast<int>(size.width), static_cast<int>(size.height), nullptr, nullptr, instance, &state);
    if (!window) throw Error{L"원격 제어 창을 열 수 없습니다."};
    state.window = window;
    state.update_icon(GetDpiForWindow(window));
    set_taskbar_group(window, state.icon.appId);
    ImmAssociateContextEx(window, nullptr, 0);
    try {
        if (!state.fullscreen && !state.apply_window_layout()) state.fullscreen = true;
        state.create_toolbar(instance);
        if (state.preferences.fps) state.toggle_fps();
        if (state.preferences.shortcuts && state.mode.view != View::game) state.install_keyboard_hook(instance);
        state.start();
    }
    catch (...) { DestroyWindow(window); throw; }
    ShowWindow(window, SW_SHOW);
    state.layout_toolbar();
    state.layout_fps();
    SetForegroundWindow(window);
}

Viewer::~Viewer() {
    state_->worker.request_stop();
    if (state_->worker.joinable()) state_->worker.join();
    if (state_->window) DestroyWindow(state_->window);
}

bool Viewer::open() const noexcept { return state_->window != nullptr; }
bool Viewer::failed() const noexcept { return state_->disconnectedWithError; }
void Viewer::activate() const {
    if (!state_->window) return;
    if (IsIconic(state_->window)) ShowWindow(state_->window, SW_RESTORE);
    SetForegroundWindow(state_->window);
}

} // namespace fw3::transfer::remote
