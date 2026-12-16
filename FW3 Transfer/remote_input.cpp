#include "remote_input.hpp"

#include <dwmapi.h>

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace fw3::transfer::remote {
namespace {

constexpr WORD at(std::span<const char> bytes, unsigned index) {
    return static_cast<unsigned char>(bytes[index]) |
        static_cast<WORD>(static_cast<unsigned char>(bytes[index + 1]) << 8);
}

constexpr DWORD press[]{MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_MIDDLEDOWN,
                         MOUSEEVENTF_XDOWN, MOUSEEVENTF_XDOWN};
constexpr DWORD lift[]{MOUSEEVENTF_LEFTUP, MOUSEEVENTF_RIGHTUP, MOUSEEVENTF_MIDDLEUP,
                        MOUSEEVENTF_XUP, MOUSEEVENTF_XUP};
constexpr unsigned char hanjaScan = 0xf1, hangulScan = 0xf2;
constexpr unsigned char leftShiftScan = 0x2a, rightShiftScan = 0x36;

const auto& standard_cursors() {
    static const auto cursors = [] {
        const std::array ids{IDC_ARROW, IDC_IBEAM, IDC_WAIT, IDC_CROSS, IDC_UPARROW, IDC_SIZENWSE, IDC_SIZENESW,
                             IDC_SIZEWE, IDC_SIZENS, IDC_SIZEALL, IDC_NO, IDC_HAND, IDC_APPSTARTING, IDC_HELP};
        std::array<HCURSOR, ids.size()> handles{};
        std::ranges::transform(ids, handles.begin(), [](auto id) { return LoadCursor(nullptr, id); });
        return handles;
    }();
    return cursors;
}

HKL foreground_layout() {
    return GetKeyboardLayout(GetWindowThreadProcessId(GetForegroundWindow(), nullptr));
}

bool is_korean(HKL layout) {
    return PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(layout))) == LANG_KOREAN;
}

INPUT mouse_button(unsigned button, bool down) {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = down ? press[button] : lift[button];
    if (button >= 3) input.mi.mouseData = button == 3 ? XBUTTON1 : XBUTTON2;
    return input;
}

INPUT keyboard(unsigned id, bool down) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wScan = static_cast<WORD>(id & 0xff);
    input.ki.dwExtraInfo = forwardedInput;
    input.ki.dwFlags = KEYEVENTF_SCANCODE | ((id >> 8) ? KEYEVENTF_EXTENDEDKEY : 0) |
        (down ? 0 : KEYEVENTF_KEYUP);
    switch (id) {
    case 0x1d: input.ki.wVk = VK_LCONTROL; break;
    case 0x11d: input.ki.wVk = VK_RCONTROL; break;
    case 0x38: input.ki.wVk = VK_LMENU; break;
    case 0x138: input.ki.wVk = VK_RMENU; break;
    }
    if (input.ki.wVk) input.ki.dwFlags &= ~KEYEVENTF_SCANCODE;
    return input;
}

unsigned ime_key(unsigned id, HKL layout) {
    switch (id & 0xff) {
    case hangulScan: return VK_HANGUL;
    case hanjaScan: return VK_HANJA;
    }
    if ((id == 0x138 || id == 0x11d) && is_korean(layout)) {
        const auto mapped = MapVirtualKeyExW(0xe000 | (id & 0xff), MAPVK_VSC_TO_VK_EX, layout);
        if (mapped == VK_HANGUL || mapped == VK_HANJA) return mapped;
    }
    return 0;
}

std::array<INPUT, 2> ime_events(unsigned key, HKL layout) {
    std::array<INPUT, 2> events{};
    for (auto& event : events) {
        event.type = INPUT_KEYBOARD;
        event.ki.dwExtraInfo = forwardedInput;
        if (is_korean(layout)) {
            // SendInput uses the make code and the extended flag for the dedicated key.
            event.ki.wScan = (key == VK_HANGUL ? hangulScan : hanjaScan) & 0x7f;
            event.ki.dwFlags = KEYEVENTF_SCANCODE | KEYEVENTF_EXTENDEDKEY;
        } else {
            event.ki.wVk = static_cast<WORD>(key);
        }
    }
    // Dedicated Korean keys may report only a press. Always deliver a complete tap.
    events[1].ki.dwFlags |= KEYEVENTF_KEYUP;
    return events;
}

LONG normalize(LONG position, LONG offset, LONG size) {
    // Use the center of the target pixel in Win32's 0–65535 virtual-desktop coordinates.
    const auto scaled = (2LL * (position - offset) + 1) * 65536 / (2LL * size);
    return static_cast<LONG>(std::clamp(scaled, 0LL, 65535LL));
}

bool on_input_desktop() noexcept {
    const auto desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desktop) return false;
    wchar_t active[256]{}, thread[256]{};
    const auto matches = GetUserObjectInformationW(desktop, UOI_NAME, active, sizeof(active), nullptr) &&
        GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, thread, sizeof(thread), nullptr) &&
        _wcsicmp(active, thread) == 0;
    CloseDesktop(desktop);
    return matches;
}

void position_mouse(INPUT& input, POINT position) {
    // Let Windows coalesce motion for native move/size loops that redraw on each input.
    input.mi.dwFlags |= MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    input.mi.dx = position.x;
    input.mi.dy = position.y;
}

} // namespace

bool process_is_elevated() noexcept {
    HANDLE token{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation{};
    DWORD size{};
    const bool elevated = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) &&
                          elevation.TokenIsElevated;
    CloseHandle(token);
    return elevated;
}

void apply_media_key(std::span<const char> payload) {
    constexpr WORD keys[]{VK_MEDIA_PREV_TRACK, VK_MEDIA_PLAY_PAUSE, VK_MEDIA_NEXT_TRACK, VK_MEDIA_STOP,
                          VK_VOLUME_DOWN, VK_VOLUME_MUTE, VK_VOLUME_UP};
    if (payload.size() != 1 || static_cast<unsigned char>(payload.front()) >= std::size(keys))
        throw std::runtime_error("Invalid remote media key");
    INPUT events[2]{};
    events[0].type = INPUT_KEYBOARD;
    events[0].ki.wVk = keys[static_cast<unsigned char>(payload.front())];
    events[0].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
    events[0].ki.dwExtraInfo = forwardedInput;
    events[1] = events[0];
    events[1].ki.dwFlags |= KEYEVENTF_KEYUP;
    if (SendInput(2, events, sizeof(INPUT)) != 2)
        throw std::runtime_error("Windows did not accept the media key");
}

std::array<char, 4> pointer_event(std::uint16_t x, std::uint16_t y) {
    return {static_cast<char>(x & 0xff), static_cast<char>(x >> 8),
            static_cast<char>(y & 0xff), static_cast<char>(y >> 8)};
}

std::array<char, 2> button_event(MouseButton button, bool down) {
    return {static_cast<char>(button), static_cast<char>(down)};
}

std::array<char, 3> wheel_event(std::int16_t delta, bool horizontal) {
    const auto bits = static_cast<std::uint16_t>(delta);
    return {static_cast<char>(bits & 0xff), static_cast<char>(bits >> 8), static_cast<char>(horizontal)};
}

std::array<char, 3> key_event(unsigned char scan, bool extended, bool down) {
    return {static_cast<char>(scan), static_cast<char>(extended), static_cast<char>(down)};
}

std::array<char, 3> shift_event(DWORD key, unsigned char scan, bool down) {
    return key_event(key == VK_RSHIFT || scan == rightShiftScan ? rightShiftScan : leftShiftScan, false, down);
}

unsigned char korean_ime_scan(DWORD key, unsigned char scan, HKL layout) {
    if (scan == hangulScan || scan == hanjaScan) return scan;
    if (is_korean(layout)) {
        if (key == VK_HANGUL) return hangulScan;
        if (key == VK_HANJA) return hanjaScan;
    }
    return 0;
}

CursorShape current_cursor_shape() {
    CURSORINFO state{sizeof(state), 0, nullptr, {}};
    if (!GetCursorInfo(&state)) return CursorShape::arrow;
    if (!(state.flags & CURSOR_SHOWING)) return CursorShape::hidden;
    const auto& cursors = standard_cursors();
    const auto match = std::ranges::find(cursors, state.hCursor);
    return match == cursors.end() ? CursorShape::arrow : static_cast<CursorShape>(match - cursors.begin());
}

HCURSOR cursor_handle(CursorShape shape) {
    const auto index = static_cast<unsigned char>(shape);
    const auto& cursors = standard_cursors();
    return index < cursors.size() ? cursors[index] : nullptr;
}

InputTarget::InputTarget(HMONITOR monitor, Mode mode, FrameBounds picture, bool secureDesktop)
    : monitor_(monitor), mode_(mode), picture_(picture), secureDesktop_(secureDesktop) {
    MONITORINFO info{sizeof(info), {}, {}, 0};
    if (!GetMonitorInfoW(monitor, &info)) throw std::runtime_error("Cannot find the controlled display");
    area_ = info.rcMonitor;
}

InputTarget::~InputTarget() { release(); }

InputTarget::InputTarget(Mode mode, std::function<bool(HWND)> appOwns)
    : mode_(mode), appOwns_(std::move(appOwns)) {}

bool InputTarget::select_app_window(HWND window) {
    RECT bounds{};
    if (!window || !appOwns_(GetForegroundWindow()) || IsIconic(window) ||
        (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))) &&
         !GetWindowRect(window, &bounds)) || bounds.right <= bounds.left || bounds.bottom <= bounds.top) {
        release();
        status_ = InputStatus::desktopUnavailable;
        return false;
    }
    if (!EqualRect(&area_, &bounds)) {
        release();
        area_ = bounds;
        picture_ = fit_picture({static_cast<std::uint32_t>(bounds.right - bounds.left),
                                static_cast<std::uint32_t>(bounds.bottom - bounds.top)}, {mode_.width, mode_.height});
    }
    if (status_ == InputStatus::desktopUnavailable && !releasePending_) status_ = InputStatus::available;
    return true;
}

void InputTarget::move(std::uint16_t x, std::uint16_t y) {
    if (x >= mode_.width || y >= mode_.height)
        throw std::runtime_error("Remote pointer is outside the negotiated screen");
    if (!recover()) return;
    relativePointer_ = false;
    pointerInside_ = x >= picture_.x && y >= picture_.y &&
                     x < picture_.x + picture_.width && y < picture_.y + picture_.height;
    if (!pointerInside_ && buttons_.none()) return;
    const auto mappedX = std::clamp<std::uint32_t>(x, picture_.x, picture_.x + picture_.width - 1) - picture_.x;
    const auto mappedY = std::clamp<std::uint32_t>(y, picture_.y, picture_.y + picture_.height - 1) - picture_.y;
    const auto screenX = area_.left + static_cast<LONG>(static_cast<std::uint64_t>(mappedX) *
                                                        (area_.right - area_.left) / picture_.width);
    const auto screenY = area_.top + static_cast<LONG>(static_cast<std::uint64_t>(mappedY) *
                                                       (area_.bottom - area_.top) / picture_.height);
    if (appOwns_) {
        appPointer_ = {screenX, screenY};
        if (!appOwns_(WindowFromPoint(appPointer_))) {
            pointerInside_ = false;
            return;
        }
    }
    if (secureDesktop_) {
        // The secure desktop can use a different virtual-screen layout from the user desktop.
        pointerPosition_ = {screenX, screenY};
        if (!SetCursorPos(screenX, screenY)) {
            pointerInside_ = false;
            rejected();
        }
        return;
    }
    const auto width = GetSystemMetrics(SM_CXVIRTUALSCREEN), height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (!width || !height) throw std::runtime_error("Cannot read the virtual desktop dimensions");
    INPUT input{};
    input.type = INPUT_MOUSE;
    pointerPosition_ = {normalize(screenX, GetSystemMetrics(SM_XVIRTUALSCREEN), width),
                        normalize(screenY, GetSystemMetrics(SM_YVIRTUALSCREEN), height)};
    position_mouse(input, pointerPosition_);
    inject({&input, 1});
}

void InputTarget::move_relative(std::int16_t x, std::int16_t y) {
    if (!appOwns_(GetForegroundWindow()) || !recover()) return;
    relativePointer_ = true;
    pointerInside_ = true;
    if (!x && !y) return;
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi = {x, y, 0, MOUSEEVENTF_MOVE | MOUSEEVENTF_MOVE_NOCOALESCE, 0, forwardedInput};
    inject({&input, 1});
}

bool InputTarget::pointer_targets_app() const {
    if (!appOwns_) return true;
    POINT point = appPointer_;
    return (!relativePointer_ || GetCursorPos(&point)) && appOwns_(WindowFromPoint(point));
}

void InputTarget::button(unsigned id, bool down) {
    if (!recover()) return;
    if (down && (!pointerInside_ || !pointer_targets_app())) return;
    if (buttons_[id] == down) return;
    auto input = mouse_button(id, down);
    if (secureDesktop_) {
        if (!SetCursorPos(pointerPosition_.x, pointerPosition_.y)) { rejected(); return; }
    } else if (!relativePointer_) position_mouse(input, pointerPosition_);
    if (inject({&input, 1})) buttons_.set(id, down);
}

void InputTarget::key(unsigned id, bool down) {
    if (!recover()) return;
    if (!down && !keys_[id]) return;
    if (appOwns_ && down) {
        const bool alt = keys_[0x38] || keys_[0x138];
        const bool control = keys_[0x1d] || keys_[0x11d];
        if (id == 0x15b || id == 0x15c || (alt && id == 0x0f) || ((alt || control) && id == 0x01)) return;
    }
    if (!keys_[id] && (id == 0x138 || id == 0x11d || (id & 0xff) == hangulScan || (id & 0xff) == hanjaScan)) {
        const auto layout = foreground_layout();
        if (const auto ime = ime_key(id, layout)) {
            auto events = ime_events(ime, layout);
            inject(events);
            return;
        }
    }
    auto input = keyboard(id, down);
    if (inject({&input, 1})) keys_.set(id, down);
}

void InputTarget::release() noexcept {
    pointerInside_ = false;
    relativePointer_ = false;
    if (keys_.none() && buttons_.none()) return;
    std::array<INPUT, 517> pending;
    unsigned count{};
    for (unsigned id = 0; id < keys_.size(); ++id) {
        if (keys_[id]) pending[count++] = keyboard(id, false);
    }
    for (unsigned id = 0; id < buttons_.size(); ++id) {
        if (buttons_[id]) pending[count++] = mouse_button(id, false);
    }
    auto released = SendInput(count, pending.data(), sizeof(INPUT));
    releasePending_ = released != count;
    if (!releasePending_) {
        keys_.reset();
        buttons_.reset();
        return;
    }
    // SendInput inserts events serially. Retry only the releases Windows has yet to accept.
    const auto clearReleased = [&](auto& held) {
        for (unsigned id = 0; released && id < held.size(); ++id) {
            if (held[id]) {
                held.reset(id);
                --released;
            }
        }
    };
    clearReleased(keys_);
    clearReleased(buttons_);
    rejected();
}

void InputTarget::rejected() noexcept {
    const auto now = GetTickCount64();
    if (status_ == InputStatus::available || now - lastBlockCheck_ >= 250) {
        lastBlockCheck_ = now;
        status_ = !on_input_desktop() ? InputStatus::desktopUnavailable :
                  higherIntegrity_ && !elevated_ ? InputStatus::hostNeedsElevation : InputStatus::rejected;
    }
}

void InputTarget::check_foreground() noexcept {
    if (secureDesktop_ || appOwns_) return;
    DWORD pid{};
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid == foregroundPid_) return;
    foregroundPid_ = pid;
    higherIntegrity_ = false;
    if (!pid) return;
    const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return;
    HANDLE token{};
    if (OpenProcessToken(process, TOKEN_QUERY, &token)) {
        alignas(TOKEN_MANDATORY_LABEL) BYTE buffer[sizeof(TOKEN_MANDATORY_LABEL) + SECURITY_MAX_SID_SIZE]{};
        DWORD size{};
        if (GetTokenInformation(token, TokenIntegrityLevel, buffer, sizeof(buffer), &size)) {
            const auto sid = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buffer)->Label.Sid;
            const auto level = *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1);
            const DWORD localLevel = elevated_ ? SECURITY_MANDATORY_HIGH_RID : SECURITY_MANDATORY_MEDIUM_RID;
            higherIntegrity_ = level > localLevel;
        }
        CloseHandle(token);
    }
    CloseHandle(process);
}

bool InputTarget::recover() noexcept {
    if (!releasePending_) return true;
    const bool inside = pointerInside_;
    release();
    pointerInside_ = inside;
    return !releasePending_;
}

bool InputTarget::inject(std::span<INPUT> events) {
    const auto count = static_cast<UINT>(events.size());
    if (SendInput(count, events.data(), sizeof(INPUT)) != count) {
        releasePending_ = keys_.any() || buttons_.any();
        rejected();
        return false;
    }
    if (higherIntegrity_) status_ = elevated_ ? InputStatus::rejected : InputStatus::hostNeedsElevation;
    else status_ = InputStatus::available;
    return true;
}

void InputTarget::apply(Message message, std::span<const char> data) {
    const auto binary = [](char value) { return value == 0 || value == 1; };
    if (message == Message::release && data.empty()) { release(); return; }
    check_foreground();
    if (message == Message::keepAlive && data.empty()) {
        if (releasePending_ && recover()) status_ = InputStatus::available;
        return;
    }
    MONITORINFO info{sizeof(info), {}, {}, 0};
    if (!appOwns_ && (!GetMonitorInfoW(monitor_, &info) || !EqualRect(&area_, &info.rcMonitor)))
        throw std::runtime_error("The controlled display has changed");
    switch (message) {
    case Message::pointer:
        if (data.size() == 4) { move(at(data, 0), at(data, 2)); return; }
        break;
    case Message::relativePointer:
        if (appOwns_ && data.size() == 4) {
            move_relative(std::bit_cast<std::int16_t>(at(data, 0)), std::bit_cast<std::int16_t>(at(data, 2)));
            return;
        }
        break;
    case Message::button:
        if (data.size() == 2 && static_cast<unsigned char>(data[0]) < buttons_.size() && binary(data[1])) {
            button(static_cast<unsigned char>(data[0]), data[1] != 0);
            return;
        }
        break;
    case Message::wheel:
        if (data.size() == 3 && binary(data[2])) {
            if (!recover() || !pointerInside_ || !pointer_targets_app()) return;
            INPUT input{};
            input.type = INPUT_MOUSE;
            input.mi.dwFlags = data[2] ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL;
            input.mi.mouseData = static_cast<DWORD>(std::bit_cast<std::int16_t>(at(data, 0)));
            if (appOwns_ && !relativePointer_) position_mouse(input, pointerPosition_);
            inject({&input, 1});
            return;
        }
        break;
    case Message::key:
        if (data.size() == 3 && data[0] && binary(data[1]) && binary(data[2])) {
            const auto scan = static_cast<unsigned char>(data[0]);
            const auto extended = data[1] && scan != leftShiftScan && scan != rightShiftScan;
            key(scan | (static_cast<unsigned>(extended) << 8), data[2] != 0);
            return;
        }
        break;
    default: break;
    }
    throw std::runtime_error("Invalid remote input message");
}

} // namespace fw3::transfer::remote
