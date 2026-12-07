#include "widget_art.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>

using namespace Gdiplus;

namespace {
const Color panel(0xff10252d), line(0xff33505a), text(0xffedf5f4), muted(0xffa6bfc4);
const Color mint(0xff91dfcb), blue(0xff9ec8f4), violet(0xffc8b8f2), amber(0xfff4ce89);
constexpr float designWidth = 560.0f, designHeight = 304.0f;

void round_box(Graphics& graphics, RectF box, float radius, Color color, bool outline = false) {
    GraphicsPath path;
    const float size = 2 * radius;
    path.AddArc(box.X, box.Y, size, size, 180, 90);
    path.AddArc(box.GetRight() - size, box.Y, size, size, 270, 90);
    path.AddArc(box.GetRight() - size, box.GetBottom() - size, size, size, 0, 90);
    path.AddArc(box.X, box.GetBottom() - size, size, size, 90, 90);
    path.CloseFigure();
    SolidBrush fill(color);
    graphics.FillPath(&fill, &path);
    if (outline) {
        Pen border(line, 1);
        graphics.DrawPath(&border, &path);
    }
}

void label(Graphics& graphics, std::wstring_view value, RectF box, float size, Color color = text,
           INT weight = FontStyleRegular, StringAlignment alignment = StringAlignmentNear) {
    Font font(L"Malgun Gothic", size, weight, UnitPixel);
    SolidBrush brush(color);
    StringFormat format;
    format.SetAlignment(alignment);
    format.SetLineAlignment(StringAlignmentCenter);
    format.SetFormatFlags(StringFormatFlagsNoWrap);
    format.SetTrimming(StringTrimmingEllipsisCharacter);
    graphics.DrawString(value.data(), static_cast<INT>(value.size()), &font, box, &format, &brush);
}

void weather_symbol(Graphics& graphics, PointF center, float size, int code, bool daylight);

void week_forecast(Graphics& graphics, const WeatherReading& reading) {
    Pen border(line, 1);
    graphics.DrawLine(&border, 25.0f, 223.0f, 535.0f, 223.0f);
    constexpr float left = 22, cell = 74;
    constexpr std::wstring_view weekdays[]{L"일", L"월", L"화", L"수", L"목", L"금", L"토"};
    if (std::none_of(reading.week.begin(), reading.week.end(), [](const auto& day) { return day.code >= 0; })) {
        label(graphics, L"7일 예보를 불러올 수 없어요", {25, 234, 510, 56}, 17, muted, FontStyleRegular, StringAlignmentCenter);
        return;
    }
    for (unsigned i = 0; i < reading.week.size(); ++i) {
        const auto& day = reading.week[i];
        const auto x = left + static_cast<float>(i) * cell;
        if (day.code < 0) {
            label(graphics, L"—", {x, 250, cell, 25}, 14, muted, FontStyleRegular, StringAlignmentCenter);
            continue;
        }
        const auto caption = i == 0 && reading.status != WeatherStatus::stale ? L"오늘" : weekdays[day.weekday];
        label(graphics, caption, {x, 227, cell, 21}, 15, i == 0 ? mint : muted, FontStyleBold, StringAlignmentCenter);
        weather_symbol(graphics, {x + cell * .5f, 261}, .245f, day.code, true);
        const auto mean = day.meanTenths ? std::format(L"{:.1f}°", *day.meanTenths / 10.0) : std::wstring(L"—");
        const auto chance = day.precipitation ? std::format(L"{}%", *day.precipitation) : std::wstring(L"—");
        label(graphics, mean, {x - 2, 274, 41, 24}, 13, text, FontStyleBold, StringAlignmentFar);
        label(graphics, chance, {x + 43, 274, 33, 24}, 13, blue);
    }
}

void calendar(Graphics& graphics, const ClockDate& date) {
    using namespace std::chrono;
    const auto first = year(static_cast<int>(date.year)) / month(date.month) / day(1);
    if (!first.ok()) return;
    const unsigned offset = weekday(sys_days(first)).c_encoding();
    const unsigned days = static_cast<unsigned>((first.year() / first.month() / last).day());
    label(graphics, std::format(L"{}년 {}월", date.year, date.month), {24, 18, 373, 44}, 29, text, FontStyleBold);
    round_box(graphics, {437, 27, 98, 28}, 14, mint);
    label(graphics, std::format(L"오늘 {}일", date.day), {437, 27, 98, 28}, 14, panel, FontStyleBold, StringAlignmentCenter);

    constexpr std::wstring_view weekdays[]{L"일", L"월", L"화", L"수", L"목", L"금", L"토"};
    constexpr float left = 22, cell = 74, rowHeight = 33;
    const auto weekday_color = [](unsigned column, Color normal) {
        if (column == 0) return Color(0xfff4bb95);
        if (column == 6) return blue;
        return normal;
    };
    for (unsigned i = 0; i < 7; ++i) {
        const auto x = left + static_cast<float>(i) * cell;
        label(graphics, weekdays[i], {x, 73, cell, 25}, 15, weekday_color(i, muted), FontStyleRegular, StringAlignmentCenter);
    }
    for (unsigned dayNumber = 1; dayNumber <= days; ++dayNumber) {
        const unsigned index = offset + dayNumber - 1, column = index % 7;
        const auto x = left + static_cast<float>(column) * cell;
        const auto y = 98.0f + static_cast<float>(index / 7) * rowHeight;
        const bool today = dayNumber == date.day;
        if (today) {
            SolidBrush highlight(mint);
            graphics.FillEllipse(&highlight, x + (cell - 30) / 2, y + 1, 30.0f, 30.0f);
        }
        label(graphics, std::to_wstring(dayNumber), {x, y, cell, rowHeight}, 18,
            today ? panel : weekday_color(column, text), today ? FontStyleBold : FontStyleRegular, StringAlignmentCenter);
    }
}

std::wstring_view weather_condition(int code, bool daylight) {
    if (code == 0) return daylight ? L"맑음" : L"맑은 밤";
    if (code < 3) return L"구름 조금";
    if (code == 3) return L"흐림";
    if (code <= 48) return L"안개";
    if (code <= 57) return L"이슬비";
    if (code <= 67) return L"비";
    if (code <= 77) return L"눈";
    if (code <= 82) return L"소나기";
    if (code <= 86) return L"눈 소나기";
    return L"뇌우";
}

void weather_symbol(Graphics& graphics, PointF center, float size, int code, bool daylight) {
    const auto state = graphics.Save();
    graphics.TranslateTransform(center.X, center.Y);
    graphics.ScaleTransform(size, size);
    constexpr float x = 0, y = 0;
    Pen sun(amber, 4), cloud(blue, 4);
    sun.SetStartCap(LineCapRound);
    sun.SetEndCap(LineCapRound);
    cloud.SetStartCap(LineCapRound);
    cloud.SetEndCap(LineCapRound);
    if (code < 2 && daylight) {
        SolidBrush glow(Color(0xff46504a));
        graphics.FillEllipse(&glow, x - 25, y - 25, 50.0f, 50.0f);
        graphics.DrawEllipse(&sun, x - 25, y - 25, 50.0f, 50.0f);
        for (unsigned i = 0; i < 8; ++i) {
            const auto angle = static_cast<float>(i) * .7853981634f;
            const auto dx = std::cos(angle), dy = std::sin(angle);
            graphics.DrawLine(&sun, x + 35 * dx, y + 35 * dy, x + 48 * dx, y + 48 * dy);
        }
    } else if (code < 2) {
        GraphicsPath crescent;
        crescent.AddArc(x - 30, y - 30, 60.0f, 60.0f, -29, 250);
        crescent.AddBezier(x - 22, y - 20, x - 27, y + 2, x + 1, y + 24, x + 26, y - 15);
        graphics.DrawPath(&sun, &crescent);
    } else {
        if (code == 2 && daylight) {
            SolidBrush glow(Color(0xff46504a));
            graphics.FillEllipse(&glow, -19.0f, -51.0f, 38.0f, 38.0f);
            graphics.DrawEllipse(&sun, -19.0f, -51.0f, 38.0f, 38.0f);
        }
        GraphicsPath shape;
        shape.AddBezier(x - 38, y + 15, x - 58, y + 15, x - 54, y - 15, x - 32, y - 15);
        shape.AddBezier(x - 32, y - 15, x - 20, y - 49, x + 15, y - 48, x + 26, y - 21);
        shape.AddBezier(x + 26, y - 21, x + 58, y - 23, x + 60, y + 15, x + 40, y + 15);
        shape.CloseFigure();
        SolidBrush fill(Color(0xff213c4c));
        graphics.FillPath(&fill, &shape);
        graphics.DrawPath(&cloud, &shape);
        if (code >= 95) {
            const PointF bolt[]{{3, 22}, {-11, 37}, {0, 37}, {-4, 51}, {15, 31}, {4, 31}, {10, 22}};
            SolidBrush lightning(amber);
            graphics.FillPolygon(&lightning, bolt, static_cast<INT>(std::size(bolt)));
        } else if (code >= 51) {
            const bool snow = (code >= 71 && code <= 77) || code == 85 || code == 86;
            for (int i = -1; i <= 1; ++i) {
                const float drop = x + static_cast<float>(i) * 22;
                if (snow) graphics.DrawEllipse(&cloud, drop - 3, y + 29, 6.0f, 6.0f);
                else graphics.DrawLine(&cloud, drop, y + 27, drop - 6, y + 39);
            }
        } else if (code >= 45) {
            graphics.DrawLine(&cloud, x - 32, y + 30, x + 32, y + 30);
            graphics.DrawLine(&cloud, x - 21, y + 41, x + 21, y + 41);
        }
    }
    graphics.Restore(state);
}

void weather(Graphics& graphics, const WeatherReading& reading) {
    if (reading.status != WeatherStatus::ready && reading.status != WeatherStatus::stale) {
        const wchar_t* title = L"날씨를 불러올 수 없어요";
        const wchar_t* detail = L"연결을 확인하면 자동으로 다시 시도합니다.";
        if (reading.status == WeatherStatus::unset) {
            title = L"도시를 설정해 주세요";
            detail = L"FW3 Wallpaper 설정에서 날씨 도시를 입력할 수 있습니다.";
        } else if (reading.status == WeatherStatus::loading) {
            title = L"날씨를 불러오는 중";
            detail = L"";
        } else if (reading.status == WeatherStatus::cityNotFound) {
            title = L"도시를 찾을 수 없어요";
            detail = L"도시 이름과 국가를 확인해 주세요.";
        }
        label(graphics, title, {25, 95, 510, 51}, 28, text, FontStyleBold, StringAlignmentCenter);
        if (*detail) label(graphics, detail, {25, 146, 510, 34}, 17, muted, FontStyleRegular, StringAlignmentCenter);
        return;
    }
    label(graphics, reading.location, {25, 23, 510, 44}, 29, text, FontStyleBold);
    const auto temperature = std::to_wstring(reading.temperature);
    label(graphics, temperature, {20, 73, 297, 104}, 90, text, FontStyleBold);
    Font temperatureFont(L"Malgun Gothic", 90, FontStyleBold, UnitPixel);
    RectF temperatureBox;
    graphics.MeasureString(temperature.c_str(), -1, &temperatureFont, PointF(0, 0), &temperatureBox);
    label(graphics, L"°C", {temperatureBox.Width + 18, 112, 65, 54}, 36, muted, FontStyleBold);
    label(graphics, weather_condition(reading.code, reading.daylight), {26, 173, 128, 36}, 24, muted);
    label(graphics, std::format(L"습도 {}%", reading.humidity), {166, 173, 145, 36}, 17, muted);
    weather_symbol(graphics, {453, 132}, 1, reading.code, reading.daylight);
    if (reading.status == WeatherStatus::stale)
        label(graphics, L"이전 데이터", {367, 183, 168, 33}, 16, amber, FontStyleRegular, StringAlignmentFar);
    week_forecast(graphics, reading);
}

void percent_bar(Graphics& graphics, float y, int value, Color color) {
    round_box(graphics, {25, y, 510, 8}, 4, Color(0xff27454d));
    if (value > 0) {
        const auto width = 5.1f * static_cast<float>(value);
        round_box(graphics, {25, y, width, 8}, std::min(4.0f, width * .5f), color);
    }
}

void meter(Graphics& graphics, float y, std::wstring_view name, int value, Color color, std::wstring_view detail = {}) {
    label(graphics, name, {25, y, 98, 36}, 21);
    if (!detail.empty()) label(graphics, detail, {131, y, 282, 36}, 17, muted);
    const auto display = value < 0 ? std::wstring(L"—") : std::format(L"{}%", value);
    label(graphics, display, {412, y, 122, 36}, 26, value < 0 ? muted : text, FontStyleBold, StringAlignmentFar);
    percent_bar(graphics, y + 44, value, color);
}

void usage(Graphics& graphics, const SystemUsage& value) {
    meter(graphics, 14, L"CPU", value.cpu, mint);
    const auto detail = value.memory < 0 ? std::wstring{} :
        std::format(L"{:.1f} / {:.1f} GiB", value.memoryUsedTenths / 10.0, value.memoryTotalTenths / 10.0);
    meter(graphics, 81, L"메모리", value.memory, blue, detail);
    meter(graphics, 148, L"GPU", value.gpu, violet);
    Pen border(line, 1);
    graphics.DrawLine(&border, 25.0f, 223.0f, 535.0f, 223.0f);
    label(graphics, L"디스크 I/O", {25, 225, 177, 27}, 20);
    const auto active = value.diskActive < 0 ? std::wstring(L"—") : std::format(L"{}%", value.diskActive);
    label(graphics, active, {412, 225, 122, 27}, 23, value.diskActive < 0 ? muted : text, FontStyleBold, StringAlignmentFar);
    percent_bar(graphics, 256, value.diskActive, amber);
    const auto rate = [](std::int64_t bytes) -> std::wstring {
        if (bytes < 0) return L"—";
        if (bytes < 1000) return std::format(L"{} B/s", bytes);
        if (bytes < 1000000) return std::format(L"{:.1f} KB/s", static_cast<double>(bytes) / 1000);
        if (bytes < 1000000000) return std::format(L"{:.1f} MB/s", static_cast<double>(bytes) / 1000000);
        return std::format(L"{:.1f} GB/s", static_cast<double>(bytes) / 1000000000);
    };
    label(graphics, L"읽기", {25, 270, 47, 25}, 15, muted);
    label(graphics, rate(value.diskRead), {74, 270, 194, 25}, 17, text, FontStyleBold);
    label(graphics, L"쓰기", {307, 270, 47, 25}, 15, muted);
    label(graphics, rate(value.diskWrite), {356, 270, 179, 25}, 17, text, FontStyleBold);
}
}

RectF widget_card(unsigned slot, float width, float height) {
    const float marginX = width * .04f, marginY = height * .06f;
    const float gap = std::min(width, height) * .022f;
    const float cardWidth = (width - 2 * marginX - gap) * .5f;
    const float cardHeight = (height - 2 * marginY - gap) * .5f;
    return {marginX + ((slot & 1) ? cardWidth + gap : 0), marginY + ((slot & 2) ? cardHeight + gap : 0),
            cardWidth, cardHeight};
}

RectF widget_clock_area(RectF card, unsigned flags) {
    const auto dateHeight = flags & calendarOptions ? card.Height * .15f : 0.0f;
    card.Inflate(-card.Width * .045f, -card.Height * .045f);
    card.Height -= dateHeight;
    return card;
}

void paint_widget_clock_preview(Graphics& graphics, RectF area, unsigned hour, unsigned minute, unsigned flags) {
    const float span = std::min(area.Width / 2.15f, area.Height / .82f);
    const auto centerX = area.X + area.Width / 2, centerY = area.Y + area.Height / 2;
    constexpr float centers[]{-.818f, -.361f, .361f, .818f};
    if (flags & use12Hour) hour = (hour + 11) % 12 + 1;
    const unsigned digits[]{hour / 10, hour % 10, minute / 10, minute % 10};
    for (unsigned i = 0; i < 4; ++i) {
        const auto x = centerX + centers[i] * span;
        const RectF tile{x - .211f * span, centerY - .355f * span, .422f * span, .71f * span};
        round_box(graphics, tile, .06f * span, Color(0xff31383d), true);
        label(graphics, std::to_wstring(digits[i]), tile, .54f * span, text, FontStyleBold, StringAlignmentCenter);
        Pen hinge(Color(0xb5141a1d), std::max(1.0f, span * .005f));
        graphics.DrawLine(&hinge, tile.X + span * .01f, centerY, tile.GetRight() - span * .01f, centerY);
    }
    SolidBrush dots(muted);
    for (const auto offset : {-.072f, .072f}) {
        graphics.FillEllipse(&dots, centerX - .026f * span, centerY + (offset - .026f) * span,
            .052f * span, .052f * span);
    }
}

void paint_widget_board(Graphics& graphics, int width, int height, const WidgetLayout& layout,
                        const WidgetData& data, const ClockDate& date, unsigned dateFlags) {
    graphics.SetSmoothingMode(SmoothingModeAntiAlias);
    graphics.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    LinearGradientBrush background(Rect(0, 0, width, height), Color(0xff143039), Color(0xff0a141b),
        LinearGradientModeForwardDiagonal);
    graphics.FillRectangle(&background, 0, 0, width, height);
    for (unsigned i = 0; i < layout.slots.size(); ++i) {
        const auto widget = layout.slots[i];
        if (widget == Widget::empty) continue;
        const auto card = widget_card(i, static_cast<float>(width), static_cast<float>(height));
        const auto scale = std::min(card.Width / designWidth, card.Height / designHeight);
        round_box(graphics, card, 20 * scale, panel, true);
        const auto state = graphics.Save();
        graphics.TranslateTransform(card.X + (card.Width - designWidth * scale) * .5f,
                                    card.Y + (card.Height - designHeight * scale) * .5f);
        graphics.ScaleTransform(scale, scale);
        switch (widget) {
        case Widget::calendar: calendar(graphics, date); break;
        case Widget::weather: weather(graphics, data.weather); break;
        case Widget::system: usage(graphics, data.system); break;
        default: break;
        }
        graphics.Restore(state);
        if (widget == Widget::clock && (dateFlags & calendarOptions)) {
            constexpr std::wstring_view weekdays[]{L"일요일", L"월요일", L"화요일", L"수요일", L"목요일", L"금요일", L"토요일"};
            std::wstring caption;
            if (dateFlags & showYear) caption = std::format(L"{}년", date.year);
            if (dateFlags & showMonthDay) {
                if (!caption.empty()) caption += L"  ";
                caption += std::format(L"{}월 {}일", date.month, date.day);
            }
            if ((dateFlags & showWeekday) && date.weekday < std::size(weekdays)) {
                if (!caption.empty()) caption += L"  ·  ";
                caption += weekdays[date.weekday];
            }
            label(graphics, caption, {card.X, card.Y + card.Height * .81f, card.Width, card.Height * .13f},
                19 * scale, muted, FontStyleRegular, StringAlignmentCenter);
        }
    }
}
