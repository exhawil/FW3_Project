#pragma once

#include "remote_channel.hpp"
#include "remote_capture.hpp"

#include <windows.h>

#include <array>
#include <bitset>

namespace fw3::transfer::remote {

enum class MouseButton : unsigned char { left, right, middle, back, forward };
inline constexpr ULONG_PTR forwardedInput = 0x46573352;

[[nodiscard]] std::array<char, 4> pointer_event(std::uint16_t x, std::uint16_t y);
[[nodiscard]] std::array<char, 2> button_event(MouseButton button, bool down);
[[nodiscard]] std::array<char, 3> wheel_event(std::int16_t delta, bool horizontal);
[[nodiscard]] std::array<char, 3> key_event(unsigned char scan, bool extended, bool down);
[[nodiscard]] std::array<char, 3> shift_event(DWORD key, unsigned char scan, bool down);
[[nodiscard]] unsigned char korean_ime_scan(DWORD key, unsigned char scan, HKL layout);
[[nodiscard]] CursorShape current_cursor_shape();
[[nodiscard]] HCURSOR cursor_handle(CursorShape shape);

class InputTarget {
public:
    InputTarget(HMONITOR monitor, Mode mode, FrameBounds picture);
    ~InputTarget();
    InputTarget(const InputTarget&) = delete;
    InputTarget& operator=(const InputTarget&) = delete;

    void apply(Message message, std::span<const char> data);
    void release() noexcept;

private:
    HMONITOR monitor_;
    RECT area_{};
    Mode mode_{};
    FrameBounds picture_{};
    bool pointerInside_{};
    POINT pointerPosition_{};
    std::bitset<512> keys_;
    std::bitset<5> buttons_;
    void move(std::uint16_t x, std::uint16_t y);
    void button(unsigned id, bool down);
    void key(unsigned id, bool down);
};

void apply_media_key(std::span<const char> payload);

} // namespace fw3::transfer::remote
