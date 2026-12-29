#pragma once

#include "remote_channel.hpp"
#include "remote_capture.hpp"

#include <windows.h>

#include <array>
#include <bitset>
#include <functional>
#include <span>

namespace fw3::transfer::remote {

enum class MouseButton : unsigned char { left, right, middle, back, forward };
inline constexpr ULONG_PTR forwardedInput = 0x46573352;

[[nodiscard]] constexpr bool is_consent_input(Message message) noexcept {
    return message == Message::pointer || message == Message::button || message == Message::key ||
           message == Message::wheel || message == Message::release || message == Message::relativePointer ||
           message == Message::appMenuPress || message == Message::appMenuSelect;
}

[[nodiscard]] constexpr std::array<char, 4> pointer_event(std::uint16_t x, std::uint16_t y) {
    return {static_cast<char>(x & 0xff), static_cast<char>(x >> 8),
            static_cast<char>(y & 0xff), static_cast<char>(y >> 8)};
}
[[nodiscard]] std::array<char, 2> button_event(MouseButton button, bool down);
[[nodiscard]] std::array<char, 3> wheel_event(std::int16_t delta, bool horizontal);
[[nodiscard]] std::array<char, 3> key_event(unsigned char scan, bool extended, bool down);
[[nodiscard]] std::array<char, 3> shift_event(DWORD key, unsigned char scan, bool down);
[[nodiscard]] unsigned char korean_ime_scan(DWORD key, unsigned char scan, HKL layout);
[[nodiscard]] CursorShape current_cursor_shape();
[[nodiscard]] HCURSOR cursor_handle(CursorShape shape);
[[nodiscard]] bool process_is_elevated() noexcept;

class InputTarget {
public:
    InputTarget(HMONITOR monitor, Mode mode, FrameBounds picture, bool secureDesktop = false);
    InputTarget(Mode mode, std::function<bool(HWND)> appOwns);
    ~InputTarget();
    InputTarget(const InputTarget&) = delete;
    InputTarget& operator=(const InputTarget&) = delete;

    void apply(Message message, std::span<const char> data);
    void release() noexcept;
    bool select_app_window(HWND window);
    [[nodiscard]] InputStatus status() const noexcept { return status_; }

private:
    HMONITOR monitor_{};
    RECT area_{};
    Mode mode_{};
    FrameBounds picture_{};
    bool secureDesktop_{};
    bool pointerInside_{};
    bool relativePointer_{};
    POINT pointerPosition_{};
    POINT appPointer_{};
    std::function<bool(HWND)> appOwns_;
    std::bitset<512> keys_;
    std::bitset<5> buttons_;
    const bool elevated_{process_is_elevated()};
    InputStatus status_{InputStatus::available};
    ULONGLONG lastBlockCheck_{};
    bool releasePending_{};
    DWORD foregroundPid_{};
    bool higherIntegrity_{};
    void check_foreground() noexcept;
    bool recover() noexcept;
    bool inject(std::span<INPUT> events);
    [[nodiscard]] bool pointer_targets_app() const;
    void rejected() noexcept;
    void move(std::uint16_t x, std::uint16_t y);
    void move_relative(std::int16_t x, std::int16_t y);
    void button(unsigned id, bool down);
    void key(unsigned id, bool down);
};

void apply_media_key(std::span<const char> payload);

} // namespace fw3::transfer::remote
