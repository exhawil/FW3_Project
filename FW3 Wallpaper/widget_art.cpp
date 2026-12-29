#include "widget_art.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <format>
#include <numeric>

using namespace Gdiplus;

namespace {
const Color panel(0xff10252d), line(0xff33505a), text(0xffedf5f4), muted(0xffa6bfc4);
const Color mint(0xff91dfcb), blue(0xff9ec8f4), violet(0xffc8b8f2), amber(0xfff4ce89);
constexpr float designWidth = 560.0f, designHeight = 304.0f;

void round_box(Graphics& graphics, RectF box, float radius, Color color, bool outline = false) {
    RectF extent = box;
    extent.Inflate(2.f, 2.f);
    if (!graphics.IsVisible(extent)) return;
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
    if (!graphics.IsVisible(box)) return;
    static const FontFamily family(L"Malgun Gothic");
    Font font(&family, size, weight, UnitPixel);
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

void world_clock(Graphics& g) {
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    constexpr std::array cities{L"서울", L"땀끼", L"UTC"};
    constexpr std::array offsets{9u, 7u, 0u};
    const std::array colors{mint, amber, blue};
    for (unsigned i = 0; i < cities.size(); ++i) {
        const float y = 19.0f + i * 90.0f;
        const auto hour = utc.wHour + offsets[i];
        round_box(g, {25, y + 13, 7, 54}, 3, colors[i]);
        label(g, cities[i], {50, y, 170, 74}, 29, colors[i], FontStyleBold);
        label(g, hour >= 24 ? L"UTC +1일" : L"", {189, y, 100, 74}, 17, muted);
        label(g, std::format(L"{:02}:{:02}", hour % 24, utc.wMinute), {295, y, 239, 74},
              51, text, FontStyleBold, StringAlignmentFar);
    }
}

void day_progress(Graphics& g, unsigned minute) {
    label(g, L"자정까지", {29, 20, 490, 45}, 23, muted);
    const unsigned left = 1440 - minute;
    label(g, std::format(L"{}시간 {}분", left / 60, left % 60), {26, 64, 510, 94}, 56, text, FontStyleBold);
    for (unsigned i = 0; i < 24; ++i) {
        const float x = 29 + i * 21.0f;
        round_box(g, {x, 181, 16, 48}, 6, i < minute / 60 ? mint : i == minute / 60 ? amber : line);
    }
    label(g, L"00:00", {27, 236, 112, 40}, 17, muted);
    label(g, L"12:00", {220, 236, 120, 40}, 17, muted, FontStyleRegular, StringAlignmentCenter);
    label(g, L"24:00", {425, 236, 106, 40}, 17, muted, FontStyleRegular, StringAlignmentFar);
}

void year_progress(Graphics& g, const ClockDate& date) {
    using namespace std::chrono;
    const auto y = year(static_cast<int>(date.year));
    const auto start = sys_days(y / January / 1);
    const auto elapsed = (sys_days(y / month(date.month) / day(date.day)) - start).count();
    const int days = y.is_leap() ? 366 : 365;
    label(g, std::format(L"{}년", date.year), {25, 13, 230, 60}, 37, text, FontStyleBold);
    label(g, std::format(L"{}일째 / {}일", elapsed + 1, days), {253, 20, 280, 52},
          22, mint, FontStyleRegular, StringAlignmentFar);
    SolidBrush past(mint), today(amber), future(line);
    for (int i = 0; i < days; ++i) {
        const float x = 29.0f + (i % 31) * 16.5f, yPos = 88.0f + (i / 31) * 16.5f;
        g.FillEllipse(i < elapsed ? &past : i == elapsed ? &today : &future, x, yPos, 10.5f, 10.5f);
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

RECT widget_tile(RECT board, unsigned slot, bool focused) {
    if (focused) return board;
    const LONG midX = board.left + (board.right - board.left) / 2;
    const LONG midY = board.top + (board.bottom - board.top) / 2;
    if (slot & 1) board.left = midX; else board.right = midX;
    if (slot & 2) board.top = midY; else board.bottom = midY;
    return board;
}

RectF widget_card(unsigned slot, float width, float height, bool focused) {
    const float marginX = width * .04f, marginY = height * .06f;
    if (focused) return {marginX, marginY, width - 2 * marginX, height - 2 * marginY};
    const float gap = std::min(width, height) * .022f;
    const float cardWidth = (width - 2 * marginX - gap) * .5f;
    const float cardHeight = (height - 2 * marginY - gap) * .5f;
    return {marginX + ((slot & 1) ? cardWidth + gap : 0), marginY + ((slot & 2) ? cardHeight + gap : 0),
            cardWidth, cardHeight};
}

void invalidate_system_meters(HWND window, RECT tile, RectF card, float renderScale,
                              const SystemUsage& previous, const SystemUsage& current) {
    const float scale = std::min(card.Width / designWidth, card.Height / designHeight);
    const float x = card.X + (card.Width - designWidth * scale) * .5f;
    const float y = card.Y + (card.Height - designHeight * scale) * .5f;
    // Restrict source/destination cuts to an exact pixel boundary, including fractional DPI.
    const auto step = [&](LONG extent) {
        const auto source = static_cast<LONG>(std::ceil(renderScale * extent));
        return extent / std::gcd(extent, source);
    };
    const LONG dx = step(tile.right - tile.left), dy = step(tile.bottom - tile.top);
    const auto damage = [&](float left, float top, float right, float bottom) {
        const LONG l = std::max<LONG>(0, static_cast<LONG>(std::floor(x + left * scale)) - tile.left - 2);
        const LONG t = std::max<LONG>(0, static_cast<LONG>(std::floor(y + top * scale)) - tile.top - 2);
        const LONG r = static_cast<LONG>(std::ceil(x + right * scale)) - tile.left + 2;
        const LONG b = static_cast<LONG>(std::ceil(y + bottom * scale)) - tile.top + 2;
        RECT area{tile.left + l / dx * dx, tile.top + t / dy * dy,
                  std::min(tile.right, tile.left + (r + dx - 1) / dx * dx),
                  std::min(tile.bottom, tile.top + (b + dy - 1) / dy * dy)};
        InvalidateRect(window, &area, FALSE);
    };
    const auto meter = [&](int a, int b, float top, float bar, float labelHeight) {
        if (a == b) return;
        damage(412, top, 534, top + labelHeight);
        const float left = 25 + std::max(0.f, 5.1f * std::min(a, b) - 9.f);
        damage(left, bar, 25 + 5.1f * std::max({a, b, 0}), bar + 8);
    };
    meter(previous.cpu, current.cpu, 14, 58, 36);
    meter(previous.memory, current.memory, 81, 125, 36);
    meter(previous.gpu, current.gpu, 148, 192, 36);
    meter(previous.diskActive, current.diskActive, 225, 256, 27);
    if (previous.memoryUsedTenths != current.memoryUsedTenths || previous.memoryTotalTenths != current.memoryTotalTenths ||
        (previous.memory < 0) != (current.memory < 0)) damage(131, 81, 413, 117);
    if (previous.diskRead != current.diskRead) damage(74, 270, 268, 295);
    if (previous.diskWrite != current.diskWrite) damage(356, 270, 535, 295);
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

namespace {
void stat_line(Graphics& g, std::wstring_view caption, std::wstring_view value, Color accent) {
    label(g, caption, {28, 20, 503, 39}, 22, accent, FontStyleBold);
    label(g, value, {25, 57, 510, 88}, 53, text, FontStyleBold);
}

void footer(Graphics& g, std::wstring_view value) { label(g, value, {28, 252, 505, 34}, 18, muted); }

void dot(Graphics& g, float x, float y, float radius, Color color) {
    SolidBrush brush(color);
    g.FillEllipse(&brush, x - radius, y - radius, radius * 2, radius * 2);
}

void forecast_card(Graphics& g, Widget kind, const WeatherReading& w) {
    if (w.status != WeatherStatus::ready && w.status != WeatherStatus::stale) {
        weather(g, w);
        return;
    }
    const auto place = (w.status == WeatherStatus::stale ? L"이전 예보 · " : L"") + w.location;
    if (kind == Widget::rain) {
        const int peak = *std::max_element(w.rain.begin(), w.rain.end());
        stat_line(g, L"12시간 강수 가능성", peak < 0 ? L"예보 없음" : std::format(L"최대 {}%", peak), blue);
        for (unsigned i = 0; i < w.rain.size(); ++i) {
            const float x = 30 + 42.f * i;
            const int chance = w.rain[i];
            round_box(g, {x, 152, 28, 72}, 6, line);
            if (chance > 0) {
                const float h = std::clamp(chance, 1, 100) * .70f;
                round_box(g, {x, 224 - h, 28, h}, std::min(5.f, h / 2), blue);
            }
            if (chance < 0) label(g, L"—", {x, 175, 28, 30}, 14, muted);
            if (i % 3 == 0 && w.rainHour >= 0)
                label(g, std::format(L"{:02}시", (w.rainHour + i) % 24), {x - 2, 223, 70, 26}, 15, muted);
        }
        footer(g, place);
    } else if (kind == Widget::sun) {
        const int rise = w.minute_of_day(w.sunrise), set = w.minute_of_day(w.sunset);
        if (rise < 0 || set <= rise) {
            stat_line(g, L"일출 · 일몰", L"시각 정보 없음", amber);
            footer(g, place);
            return;
        }
        const auto utc = std::chrono::floor<std::chrono::minutes>(std::chrono::system_clock::now()).time_since_epoch().count();
        const int now = w.sun_marker(utc);
        label(g, std::format(L"낮 길이  {}시간 {}분", (set - rise) / 60, (set - rise) % 60), {27, 17, 507, 44}, 27,
              amber, FontStyleBold);
        Pen rail(line, 3);
        g.DrawLine(&rail, 55, 196, 505, 196);
        GraphicsPath path;
        path.AddBezier(56, 196, 180, 24, 380, 24, 504, 196);
        Pen arc(amber, 4);
        g.DrawPath(&arc, &path);
        if (now >= 0) {
            const float t = static_cast<float>(now - rise) / (set - rise), u = 1 - t;
            dot(g, 56 * u * u * u + 540 * u * u * t + 1140 * u * t * t + 504 * t * t * t, 196 - 516 * u * t, 12, amber);
        }
        label(g, L"일출  " + w.sunrise.substr(11), {30, 198, 235, 45}, 24, text, FontStyleBold);
        label(g, L"일몰  " + w.sunset.substr(11), {285, 198, 243, 45}, 24, text, FontStyleBold, StringAlignmentFar);
        footer(g, place);
    } else if (kind == Widget::wind) {
        const float cx = 131, cy = 144;
        Pen ring(line, 3);
        g.DrawEllipse(&ring, cx - 82, cy - 82, 164.f, 164.f);
        for (unsigned i = 0; i < 16; ++i) {
            const float a = i * .39269908f;
            g.DrawLine(&ring, cx + std::sin(a) * 74, cy - std::cos(a) * 74, cx + std::sin(a) * 82,
                       cy - std::cos(a) * 82);
        }
        label(g, L"N", {cx - 22, 26, 44, 34}, 18, mint, FontStyleBold, StringAlignmentCenter);
        if (w.windDirection >= 0) {
            const float a = w.windDirection * .017453293f, dx = std::sin(a), dy = -std::cos(a);
            PointF pts[] = {{cx + dx * 66, cy + dy * 66},
                            {cx - dy * 10 - dx * 18, cy + dx * 10 - dy * 18},
                            {cx + dy * 10 - dx * 18, cy - dx * 10 - dy * 18}};
            SolidBrush needle(mint);
            g.FillPolygon(&needle, pts, 3);
        }
        dot(g, cx, cy, 5, text);
        label(g, L"바람이 불어오는 방향", {245, 45, 290, 44}, 20, mint);
        label(g, w.windSpeed >= 0 ? std::format(L"{} km/h", w.windSpeed) : L"—", {243, 88, 294, 83}, 44, text,
              FontStyleBold);
        label(g, w.gust >= 0 ? std::format(L"돌풍  {} km/h", w.gust) : L"돌풍 정보 없음", {246, 178, 284, 39}, 23,
              muted);
        footer(g, place);
    } else {
        stat_line(g, L"일 최고 자외선 지수", w.uv[0] < 0 ? L"예보 없음" : std::format(L"{}", w.uv[0]), violet);
        constexpr std::array names{L"일", L"월", L"화", L"수", L"목", L"금", L"토"};
        for (unsigned i = 0; i < 7; ++i) {
            const float x = 30 + i * 73.f;
            const int n = w.uv[i];
            const Color c = n < 0 ? line : n < 3 ? mint : n < 6 ? amber : n < 8 ? Color(0xfff1aa7f) : violet;
            round_box(g, {x, 161, 61, 54}, 10, c);
            label(g, n < 0 ? L"—" : std::to_wstring(n), {x, 161, 61, 54}, 24, panel, FontStyleBold,
                  StringAlignmentCenter);
            label(g, names[w.week[i].weekday % 7], {x, 217, 61, 31}, 16, muted, FontStyleRegular,
                  StringAlignmentCenter);
        }
        footer(g, place);
    }
}

void moon_card(Graphics& g, const ClockDate& date) {
    using namespace std::chrono;
    const auto today = sys_days(year(static_cast<int>(date.year)) / month(date.month) / day(date.day));
    constexpr double cycle = 29.530588853, tau = 6.283185307179586;
    const double elapsed = (today - sys_days(year(2000) / January / 6)).count() + .5 - 18.2333 / 24;
    const double age = elapsed - cycle * std::floor(elapsed / cycle), phase = age / cycle,
                 terminator = std::cos(tau * phase);
    constexpr std::array names{L"삭",     L"초승달",    L"상현달", L"차오르는 달",
                               L"보름달", L"기우는 달", L"하현달", L"그믐달"};
    dot(g, 132, 145, 90, line);
    Pen light(Color(0xffe6dec7), 1.5f);
    for (int y = -89; y <= 89; ++y) {
        const float chord = std::sqrt(static_cast<float>(90 * 90 - y * y));
        const float edge = chord * static_cast<float>(terminator);
        g.DrawLine(&light, 132 + (phase < .5 ? edge : -chord), 145.f + y, 132 + (phase < .5 ? chord : -edge),
                   145.f + y);
    }
    label(g, L"오늘의 달", {256, 48, 265, 42}, 22, violet);
    label(g, names[static_cast<unsigned>(phase * 8 + .5) % 8], {252, 93, 287, 67}, 38, text, FontStyleBold);
    label(g, std::format(L"밝은 면  {:.0f}%", 50 * (1 - terminator)), {256, 168, 275, 48}, 24, muted);
    footer(g, std::format(L"평균 삭망월 기준  ·  월령 약 {:.1f}일", age));
}

void meeting_card(Graphics& g) {
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    const int start = utc.wHour;
    label(g, L"서울 · 땀끼 업무 시간", {27, 15, 504, 53}, 31, text, FontStyleBold);
    const std::array rows{L"서울", L"땀끼", L"겹침"};
    for (unsigned j = 0; j < 3; ++j) {
        const float y = 85 + 51.f * j;
        label(g, rows[j], {29, y, 76, 36}, 20, muted);
        for (int i = 0; i < 12; ++i) {
            const int a = (start + 9 + i) % 24, b = (start + 7 + i) % 24;
            const bool seoul = a >= 9 && a < 18, tam = b >= 9 && b < 18;
            const bool on = j == 0 ? seoul : j == 1 ? tam : seoul && tam;
            const float x = 111 + 35.f * i;
            round_box(g, {x, y, 31, 35}, 5, on ? (j == 0 ? blue : j == 1 ? violet : mint) : line);
            if (j < 2)
                label(g, std::format(L"{:02}", j == 0 ? a : b), {x, y, 31, 35}, 14, on ? panel : muted, FontStyleBold,
                      StringAlignmentCenter);
        }
    }
    footer(g, L"현재 시각부터 12시간  ·  각 도시 09–18시 기준");
}

void week_card(Graphics& g, const ClockDate& date) {
    using namespace std::chrono;
    const auto today = sys_days(year(static_cast<int>(date.year)) / month(date.month) / day(date.day));
    const auto index = weekday(today).iso_encoding() - 1;
    const auto monday = today - days(index);
    const auto isoYear = year_month_day(monday + days(3)).year();
    const auto jan4 = sys_days(isoYear / January / 4);
    const auto week = 1 + (monday - (jan4 - days(weekday(jan4).iso_encoding() - 1))).count() / 7;
    stat_line(g, std::format(L"{}년 · ISO 주차", static_cast<int>(isoYear)), std::format(L"제 {}주", week), mint);
    constexpr std::array names{L"월", L"화", L"수", L"목", L"금", L"토", L"일"};
    for (unsigned i = 0; i < 7; ++i) {
        const float x = 28 + i * 73.f;
        const auto d = year_month_day(monday + days(i));
        round_box(g, {x, 153, 60, 75}, 10, i == index ? mint : line);
        label(g, names[i], {x, 155, 60, 28}, 15, i == index ? panel : muted, FontStyleRegular, StringAlignmentCenter);
        label(g, std::to_wstring(static_cast<unsigned>(d.day())), {x, 181, 60, 42}, 24, i == index ? panel : text,
              FontStyleBold, StringAlignmentCenter);
    }
    const year_month_day a(monday), b(monday + days(6));
    footer(g, std::format(L"{}월 {}일 – {}월 {}일", unsigned(a.month()), unsigned(a.day()), unsigned(b.month()),
                          unsigned(b.day())));
}

void device_card(Graphics& g, Widget kind, const WidgetData& d) {
    if (kind == Widget::storage) {
        if (!d.totalSpace || !d.drive) {
            stat_line(g, L"시스템 드라이브", d.storageChecked ? L"용량 정보 없음" : L"용량 확인 중", blue);
            return;
        }
        const double unit = 1073741824.;
        const double used = 1. - static_cast<double>(std::min(d.freeSpace, d.totalSpace)) / d.totalSpace;
        stat_line(g, std::format(L"{}:  사용 가능한 공간", d.drive), std::format(L"{:.1f} GiB", d.freeSpace / unit),
                  blue);
        round_box(g, {28, 172, 503, 32}, 12, line);
        const float bar = static_cast<float>(503 * used);
        if (bar > 0) round_box(g, {28, 172, bar, 32}, std::min(12.f, bar / 2), blue);
        footer(g, std::format(L"사용 {:.0f}%   ·   전체 {:.1f} GiB", used * 100, d.totalSpace / unit));
    } else if (kind == Widget::power) {
        const auto source = d.ac == 1 ? L"외부 전원" : d.ac == 0 ? L"배터리 전원" : L"전원 정보 없음";
        stat_line(g, source,
                  d.noBattery      ? L"AC 연결"
                  : d.battery >= 0 ? std::format(L"{}%", d.battery)
                                   : L"잔량 정보 없음",
                  mint);
        if (d.noBattery) {
            Pen wire(mint, 5);
            wire.SetStartCap(LineCapRound);
            wire.SetEndCap(LineCapRound);
            g.DrawLine(&wire, 30, 190, 185, 190);
            Point points[] = {{185, 190}, {209, 190}, {225, 162}, {245, 216}, {265, 180}, {278, 190}, {528, 190}};
            g.DrawLines(&wire, points, static_cast<INT>(std::size(points)));
        } else {
            for (int i = 0; i < 10; ++i)
                round_box(g, {29 + i * 50.f, 166, 42, 48}, 7, d.battery > i * 10 ? mint : line);
        }
        footer(g, d.noBattery  ? L"내장 배터리 없음"
                  : d.charging ? L"충전 중"
                  : d.saver    ? L"배터리 절약 모드"
                  : d.batteryMinutes >= 0
                      ? std::format(L"예상 잔여 시간  {}시간 {}분", d.batteryMinutes / 60, d.batteryMinutes % 60)
                      : L"");
    } else {
        const auto minutes = GetTickCount64() / 60000;
        stat_line(g, L"마지막 부팅 이후", std::format(L"{}일 {}시간", minutes / 1440, minutes / 60 % 24), violet);
        for (unsigned i = 0; i < 24; ++i)
            round_box(g, {29 + i * 21.f, 165, 15, 50}, 5, i < minutes / 60 % 24 ? violet : line);
        footer(g, std::format(L"누적 {}시간 {}분  ·  절전 시간 포함", minutes / 60, minutes % 60));
    }
}
} // namespace

void paint_widget_board(Graphics& graphics, int width, int height, const WidgetLayout& layout,
                        const WidgetData& data, const ClockDate& date, unsigned minute, unsigned dateFlags, unsigned slotMask) {
    graphics.SetSmoothingMode(SmoothingModeNone);
    graphics.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    bool interior = false;
    if (slotMask && !(slotMask & (slotMask - 1))) {
        const auto slot = static_cast<unsigned>(std::countr_zero(slotMask));
        if (slot < layout.visible_count() && layout.visible_widget(slot) != Widget::empty) {
            auto safe = widget_card(slot, static_cast<float>(width), static_cast<float>(height), layout.focus != Widget::empty);
            const float inset = 20 * std::min(safe.Width / designWidth, safe.Height / designHeight) + 3;
            safe.Inflate(-inset, -inset);
            RectF clip;
            interior = graphics.GetVisibleClipBounds(&clip) == Ok && safe.Contains(clip);
        }
    }
    if (interior) graphics.Clear(panel);
    else {
        LinearGradientBrush background(Rect(0, 0, width, height), Color(0xff143039), Color(0xff0a141b),
            LinearGradientModeForwardDiagonal);
        graphics.FillRectangle(&background, 0, 0, width, height);
    }
    graphics.SetSmoothingMode(SmoothingModeAntiAlias);
    for (unsigned i = 0; i < layout.visible_count(); ++i) {
        if (!(slotMask & (1u << i))) continue;
        const auto widget = layout.visible_widget(i);
        if (widget == Widget::empty) continue;
        const auto card = widget_card(i, static_cast<float>(width), static_cast<float>(height), layout.focus != Widget::empty);
        const auto scale = std::min(card.Width / designWidth, card.Height / designHeight);
        if (!interior) round_box(graphics, card, 20 * scale, panel, true);
        const auto state = graphics.Save();
        graphics.TranslateTransform(card.X + (card.Width - designWidth * scale) * .5f,
                                    card.Y + (card.Height - designHeight * scale) * .5f);
        graphics.ScaleTransform(scale, scale);
        switch (widget) {
        case Widget::rain: case Widget::sun: case Widget::wind: case Widget::uv:
            forecast_card(graphics, widget, data.weather); break;
        case Widget::moon: moon_card(graphics,date); break;
        case Widget::week: week_card(graphics,date); break;
        case Widget::meeting: meeting_card(graphics); break;
        case Widget::power: case Widget::storage: case Widget::uptime:
            device_card(graphics,widget,data); break;
        case Widget::world: world_clock(graphics); break;
        case Widget::dayProgress: day_progress(graphics, minute); break;
        case Widget::yearProgress: year_progress(graphics, date); break;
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
