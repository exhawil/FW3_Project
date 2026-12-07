#pragma once
#include <array>
#include <string_view>

enum class Widget : unsigned { empty, clock, calendar, weather, system };
inline constexpr std::array widgetNames{L"empty", L"clock", L"calendar", L"weather", L"system"};
inline constexpr std::array widgetLabels{L"비워 두기", L"플립 시계", L"달력", L"날씨", L"시스템 사용량"};
inline constexpr unsigned widgetGridFlag = 1u << 12;
inline constexpr unsigned weatherCityCopyData = 0x46573357;
inline constexpr unsigned maxWeatherCity = 80;

struct WidgetLayout {
    bool grid{true};
    std::array<Widget, 4> slots{Widget::clock, Widget::calendar, Widget::weather, Widget::system};
    unsigned packed() const {
        unsigned value = grid ? widgetGridFlag : 0;
        for (unsigned i = 0; i < slots.size(); ++i) value |= static_cast<unsigned>(slots[i]) << (i * 3);
        return value;
    }
    static bool unpack(unsigned value, WidgetLayout& result) {
        if (value & ~0x1fffu) return false;
        WidgetLayout layout;
        layout.grid = (value & widgetGridFlag) != 0;
        for (unsigned i = 0; i < layout.slots.size(); ++i) {
            const unsigned kind = (value >> (i * 3)) & 7;
            if (kind >= widgetNames.size()) return false;
            layout.slots[i] = static_cast<Widget>(kind);
        }
        result = layout;
        return true;
    }
    bool shows(Widget widget) const {
        if (!grid) return widget == Widget::clock;
        for (const auto slot : slots) if (slot == widget) return true;
        return false;
    }
    bool operator==(const WidgetLayout&) const = default;
};

inline bool valid_weather_city(std::wstring_view city) {
    if (city.size() > maxWeatherCity || city.size() == 1) return false;
    for (const auto ch : city) if (ch < L' ' || ch == L'"') return false;
    return true;
}
