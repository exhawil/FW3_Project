#pragma once
#include <array>
#include <string_view>

enum class Widget : unsigned { empty, clock, calendar, weather, system, world, dayProgress, yearProgress, rain, sun, wind, uv, moon, meeting, week, storage, power, uptime };
constexpr unsigned widget_bit(Widget kind) { return 1u << static_cast<unsigned>(kind); }
inline constexpr std::array widgetNames{L"empty", L"clock", L"calendar", L"weather", L"system", L"world", L"day-progress", L"year-progress", L"rain", L"sun", L"wind", L"uv", L"moon", L"meeting", L"week", L"storage", L"power", L"uptime"};
inline constexpr std::array widgetLabels{L"비워 두기", L"플립 시계", L"달력", L"날씨", L"시스템 사용량", L"세계 시계", L"오늘의 흐름", L"올해의 달력", L"시간별 강수", L"햇빛 시계", L"바람 나침반", L"자외선 예보", L"오늘의 달", L"회의 시간대", L"이번 주", L"저장 공간", L"전원 상태", L"가동 시간"};
inline constexpr unsigned widgetGridFlag = 1u << 12;
inline constexpr unsigned weatherCityCopyData = 0x46573357;
inline constexpr unsigned maxWeatherCity = 80;

struct WidgetLayout {
    bool grid{true};
    std::array<Widget, 4> slots{Widget::clock, Widget::calendar, Widget::weather, Widget::system};
    Widget focus{Widget::empty};
    unsigned visible_count() const { return focus == Widget::empty ? static_cast<unsigned>(slots.size()) : 1u; }
    Widget visible_widget(unsigned index) const { return focus == Widget::empty ? slots[index] : focus; }
    unsigned packed() const {
        unsigned value = (grid ? widgetGridFlag : 0) | ((static_cast<unsigned>(focus) & 7) << 13) | ((static_cast<unsigned>(focus) >> 3) << 24);
        // Low bits retain their on-disk and IPC positions. Each widget also has two extension bits.
        for (unsigned i = 0; i < slots.size(); ++i) {
            const auto id = static_cast<unsigned>(slots[i]);
            value |= ((id & 7) << (i * 3)) | ((id >> 3) << (16 + i * 2));
        }
        return value;
    }
    static bool unpack(unsigned value, WidgetLayout& result) {
        if (value >> 26) return false;
        const unsigned focus = ((value >> 13) & 7) | ((value >> 24) << 3);
        if (focus >= widgetNames.size() || (focus && !(value & widgetGridFlag))) return false;
        WidgetLayout layout;
        layout.focus = static_cast<Widget>(focus);
        layout.grid = (value & widgetGridFlag) != 0;
        for (unsigned i = 0; i < layout.slots.size(); ++i) {
            const unsigned kind = ((value >> (i * 3)) & 7) | (((value >> (16 + i * 2)) & 3) << 3);
            if (kind >= widgetNames.size()) return false;
            layout.slots[i] = static_cast<Widget>(kind);
        }
        result = layout;
        return true;
    }
    bool shows(Widget widget) const {
        if (!grid) return widget == Widget::clock;
        if (focus != Widget::empty) return focus == widget;
        for (const auto slot : slots) if (slot == widget) return true;
        return false;
    }
    bool weather_board() const { return shows(Widget::weather) || shows(Widget::rain) || shows(Widget::sun) || shows(Widget::wind) || shows(Widget::uv); }
    static constexpr unsigned minuteWidgets = widget_bit(Widget::world) | widget_bit(Widget::dayProgress) |
        widget_bit(Widget::uptime);
    static constexpr unsigned dateWidgets = widget_bit(Widget::calendar) | widget_bit(Widget::yearProgress) |
        widget_bit(Widget::moon) | widget_bit(Widget::week);
    unsigned visible_mask() const {
        if (!grid) return widget_bit(Widget::clock);
        unsigned mask = 0;
        for (unsigned i = 0; i < visible_count(); ++i) mask |= widget_bit(visible_widget(i));
        return mask;
    }
    bool minute_board() const { return (visible_mask() & minuteWidgets) != 0; }
    bool date_board() const { return (visible_mask() & dateWidgets) != 0; }
    bool operator==(const WidgetLayout&) const = default;
};

inline bool valid_weather_city(std::wstring_view city) {
    if (city.size() > maxWeatherCity || city.size() == 1) return false;
    for (const auto ch : city) if (ch < L' ' || ch == L'"') return false;
    return true;
}
