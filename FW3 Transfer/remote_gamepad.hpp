#pragma once

#include <array>
#include <cstdint>
#include <span>

namespace fw3::transfer::remote {

// Complete controller state. A zero-filled report represents a released controller.
inline constexpr std::size_t gamepadReportBytes = 12;
using GamepadReport = std::array<char, gamepadReportBytes>;
inline constexpr std::uint16_t gamepadButtons = 0xf3ff;

[[nodiscard]] constexpr std::uint16_t gamepad_field(std::span<const char> report, std::size_t offset) noexcept {
    return static_cast<std::uint16_t>(static_cast<unsigned char>(report[offset]) |
        (static_cast<unsigned>(static_cast<unsigned char>(report[offset + 1])) << 8));
}

[[nodiscard]] constexpr bool valid_gamepad_report(std::span<const char> report) noexcept {
    if (report.size() != gamepadReportBytes) return false;
    const auto buttons = gamepad_field(report, 0);
    return !(buttons & ~gamepadButtons) && (buttons & 3) != 3 && (buttons & 12) != 12;
}

constexpr void set_gamepad_field(GamepadReport& report, std::size_t offset, std::uint16_t value) noexcept {
    report[offset] = static_cast<char>(value & 0xff);
    report[offset + 1] = static_cast<char>(value >> 8);
}

// Convert the validated FW3 report to the bundled Xbox HID driver's packed ABI.
[[nodiscard]] constexpr std::array<unsigned char, 33> xbox_hid_report(const GamepadReport& state) noexcept {
    std::array<unsigned char, 33> data{};
    const auto buttons = gamepad_field(state, 0);
    data[0] = static_cast<unsigned char>(((buttons & 0xf000) >> 8) | ((buttons & 0x30) >> 2));
    constexpr std::array<unsigned char, 16> direction{0, 1, 5, 0, 7, 8, 6, 0, 3, 2, 4, 0, 0, 0, 0, 0};
    data[1] = static_cast<unsigned char>(direction[buttons & 15] |
        ((buttons & 0x300) >> 4) | (buttons & 0xc0));
    data[2] = static_cast<unsigned char>(state[2]);
    data[3] = static_cast<unsigned char>(state[3]);
    for (std::size_t i = 4; i < gamepadReportBytes; i += 2) {
        const int value = static_cast<std::int16_t>(gamepad_field(state, i));
        const auto unsignedAxis = (i & 2) ? 32768 - value : 32768 + value;
        const auto converted = unsignedAxis > 65535 ? 65535 : unsignedAxis;
        data[i] = static_cast<unsigned char>(converted);
        data[i + 1] = static_cast<unsigned char>(converted >> 8);
    }
    return data;
}

} // namespace fw3::transfer::remote
