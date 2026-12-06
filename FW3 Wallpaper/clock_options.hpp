#pragma once
#include <array>

inline constexpr unsigned showYear = 1u;
inline constexpr unsigned showMonthDay = 2u;
inline constexpr unsigned showWeekday = 4u;
inline constexpr unsigned use12Hour = 8u;
inline constexpr unsigned calendarOptions = showYear | showMonthDay | showWeekday;
inline constexpr unsigned clockFlags = calendarOptions | use12Hour;
inline constexpr unsigned minimumFlipMs = 100;
inline constexpr unsigned maximumFlipMs = 2000;
inline constexpr unsigned defaultFlipMs = 300;
inline constexpr std::array frameRates{15u, 24u, 30u, 60u};
inline constexpr unsigned defaultFrameRate = 30;
inline constexpr unsigned frameRateShift = 4;

constexpr unsigned frame_rate_code(unsigned fps) {
    for (unsigned i = 0; i < frameRates.size(); ++i) {
        if (frameRates[i] == fps) return i + 1;
    }
    return 0;
}

constexpr unsigned frame_rate_from_code(unsigned code) {
    return code && code <= frameRates.size() ? frameRates[code - 1] : 0;
}

struct ClockOptions {
    unsigned flags{};
    unsigned flipMs = defaultFlipMs;
    unsigned frameRate = defaultFrameRate;

    unsigned packed() const { return flags | (frame_rate_code(frameRate) << frameRateShift) | (flipMs << 16); }
};

struct ClockDate {
    unsigned year{}, month{}, day{}, weekday{};
    bool operator==(const ClockDate&) const = default;
};
