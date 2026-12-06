#include "clock_art.hpp"
#include <algorithm>
#include <bit>
#include <iterator>

using namespace Gdiplus;

bool clock_art_ready() {
    struct Runtime {
        ULONG_PTR token{};
        Runtime() {
            GdiplusStartupInput options;
            if (GdiplusStartup(&token, &options, nullptr) != Ok) token = 0;
        }
        ~Runtime() { if (token) GdiplusShutdown(token); }
    };
    static const Runtime runtime;
    return runtime.token != 0;
}

namespace {
GraphicsPath* rounded_rect(GraphicsPath& path, RectF rect, float radius) {
    const float edge = radius * 2;
    path.AddArc(rect.X, rect.Y, edge, edge, 180, 90);
    path.AddArc(rect.GetRight() - edge, rect.Y, edge, edge, 270, 90);
    path.AddArc(rect.GetRight() - edge, rect.GetBottom() - edge, edge, edge, 0, 90);
    path.AddArc(rect.X, rect.GetBottom() - edge, edge, edge, 90, 90);
    path.CloseFigure();
    return &path;
}
}

void paint_clock_digit(Graphics& graphics, const RectF& bounds, unsigned digit, Color color) {
    // These outlines use a shared mechanical stroke and squared terminals.
    GraphicsPath path;
    switch (digit) {
    case 0:
        path.AddBezier(44, 12, 16, 12, 13, 36, 13, 72);
        path.AddBezier(13, 72, 13, 112, 17, 132, 44, 132);
        path.AddBezier(44, 132, 71, 132, 76, 112, 76, 72);
        path.AddBezier(76, 72, 76, 37, 72, 12, 44, 12);
        path.CloseFigure();
        break;
    case 1:
        path.AddBezier(13, 41, 29, 40, 41, 27, 51, 13);
        path.AddLine(51, 13, 54, 13);
        path.AddLine(54, 13, 54, 141);
        break;
    case 2:
        path.AddBezier(14, 45, 14, 26, 26, 12, 44, 12);
        path.AddBezier(44, 12, 68, 12, 76, 29, 76, 46);
        path.AddBezier(76, 46, 76, 71, 54, 89, 20, 124);
        path.AddLine(20, 124, 20, 131);
        path.AddLine(20, 131, 79, 131);
        break;
    case 3:
        path.AddBezier(15, 43, 15, 26, 26, 12, 45, 12);
        path.AddBezier(45, 12, 66, 12, 75, 27, 75, 43);
        path.AddBezier(75, 43, 75, 61, 61, 69, 44, 69);
        path.AddLine(44, 69, 37, 69);
        path.StartFigure();
        path.AddBezier(43, 69, 65, 69, 78, 80, 78, 99);
        path.AddBezier(78, 99, 78, 120, 66, 132, 45, 132);
        path.AddBezier(45, 132, 26, 132, 14, 121, 14, 102);
        break;
    case 4:
        path.AddLine(58, 13, 12, 94);
        path.AddLine(12, 94, 12, 103);
        path.AddLine(12, 103, 86, 103);
        path.StartFigure();
        path.AddLine(61, 5, 61, 141);
        break;
    case 5:
        path.AddLine(78, 13, 24, 13);
        path.AddLine(24, 13, 19, 68);
        path.AddBezier(19, 68, 29, 60, 40, 57, 49, 57);
        path.AddBezier(49, 57, 69, 57, 78, 72, 78, 92);
        path.AddBezier(78, 92, 78, 117, 67, 132, 45, 132);
        path.AddBezier(45, 132, 27, 132, 16, 122, 14, 104);
        break;
    case 6:
        path.AddBezier(75, 45, 73, 23, 63, 12, 45, 12);
        path.AddBezier(45, 12, 21, 12, 13, 38, 13, 80);
        path.AddBezier(13, 80, 13, 114, 22, 132, 45, 132);
        path.AddBezier(45, 132, 67, 132, 78, 115, 78, 94);
        path.AddBezier(78, 94, 78, 73, 68, 61, 48, 61);
        path.AddBezier(48, 61, 33, 61, 21, 70, 15, 84);
        break;
    case 7:
        path.AddLine(10, 13, 78, 13);
        path.AddLine(78, 13, 78, 20);
        path.AddBezier(78, 20, 55, 60, 43, 95, 38, 140);
        break;
    case 8:
        path.AddBezier(45, 12, 22, 12, 16, 28, 16, 43);
        path.AddBezier(16, 43, 16, 59, 28, 67, 45, 71);
        path.AddBezier(45, 71, 67, 76, 78, 84, 78, 102);
        path.AddBezier(78, 102, 78, 121, 65, 132, 45, 132);
        path.AddBezier(45, 132, 25, 132, 12, 121, 12, 102);
        path.AddBezier(12, 102, 12, 84, 24, 76, 45, 71);
        path.AddBezier(45, 71, 62, 67, 74, 59, 74, 43);
        path.AddBezier(74, 43, 74, 28, 68, 12, 45, 12);
        path.CloseFigure();
        break;
    case 9:
        path.AddBezier(15, 99, 17, 121, 27, 132, 45, 132);
        path.AddBezier(45, 132, 69, 132, 77, 106, 77, 64);
        path.AddBezier(77, 64, 77, 30, 68, 12, 45, 12);
        path.AddBezier(45, 12, 23, 12, 12, 29, 12, 50);
        path.AddBezier(12, 50, 12, 71, 22, 83, 42, 83);
        path.AddBezier(42, 83, 57, 83, 69, 74, 75, 60);
        break;
    default: return;
    }
    const GraphicsState state = graphics.Save();
    graphics.TranslateTransform(bounds.X, bounds.Y);
    graphics.ScaleTransform(bounds.Width / 90, bounds.Height / 144);
    Pen ink(color, 17.5f);
    ink.SetLineJoin(LineJoinRound);
    graphics.DrawPath(&ink, &path);
    graphics.Restore(state);
}

void paint_clock_korean(Graphics& graphics, const RectF& bounds, unsigned glyph, Color color) {
    constexpr const wchar_t* labels[]{L"일요일", L"월요일", L"화요일", L"수요일", L"목요일", L"금요일", L"토요일",
                                      L"년", L"월", L"일"};
    if (glyph >= std::size(labels)) return;

    const FontFamily korean(L"Malgun Gothic");
    const FontFamily* family = korean.GetLastStatus() == Ok ? &korean : FontFamily::GenericSansSerif();
    const Font font(family, 44, FontStyleBold, UnitPixel);
    if (font.GetLastStatus() != Ok) return;
    StringFormat format(StringFormat::GenericTypographic());
    format.SetAlignment(StringAlignmentCenter);
    format.SetLineAlignment(StringAlignmentCenter);
    format.SetFormatFlags(StringFormatFlagsNoWrap);
    const SolidBrush brush(color);

    const float width = glyph < 7 ? 154.f : 58.f;
    constexpr float height = 61;
    const GraphicsState state = graphics.Save();
    graphics.TranslateTransform(bounds.X, bounds.Y);
    graphics.ScaleTransform(bounds.Width / width, bounds.Height / height);
    graphics.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    graphics.DrawString(labels[glyph], -1, &font, {0, 0, width, height}, &format, &brush);
    graphics.Restore(state);
}

void paint_clock_preview(HDC dc, RECT bounds, const ClockOptions& options) {
    if (!clock_art_ready() || bounds.right <= bounds.left || bounds.bottom <= bounds.top) return;
    Graphics graphics(dc);
    graphics.SetSmoothingMode(SmoothingModeAntiAlias);
    graphics.TranslateTransform(static_cast<float>(bounds.left), static_cast<float>(bounds.top));
    graphics.ScaleTransform(static_cast<float>(bounds.right - bounds.left) / 240,
                            static_cast<float>(bounds.bottom - bounds.top) / 130);
    SolidBrush background(Color(12, 14, 17)), body(Color(40, 43, 47)), recess(Color(9, 10, 12));
    SolidBrush plate(Color(34, 37, 42)), seam(Color(11, 12, 14)), ink(Color(223, 225, 222));
    Pen rim(Color(93, 96, 98), .7f);
    graphics.FillRectangle(&background, 0, 0, 240, 130);
    const GraphicsState base = graphics.Save();
    if (options.flags & calendarOptions) graphics.TranslateTransform(0, 9);
    GraphicsPath chassis;
    rounded_rect(chassis, {9, 19, 222, 92}, 13);
    graphics.FillPath(&body, &chassis);
    graphics.DrawPath(&rim, &chassis);
    for (const float x : {16.f, 127.f}) {
        GraphicsPath slot;
        graphics.FillPath(&recess, rounded_rect(slot, {x, 25, 97, 80}, 8));
    }
    const unsigned hour = options.flags & use12Hour ? 11 : 23;
    const unsigned digits[]{hour / 10, hour % 10, 4, 6};
    constexpr float positions[]{20, 66, 131, 177};
    for (unsigned i = 0; i < 4; ++i) {
        const float x = positions[i];
        GraphicsPath panel;
        graphics.FillPath(&plate, rounded_rect(panel, {x, 29, 44, 71}, 5));
        paint_clock_digit(graphics, {x + 10, 43, 24, 42}, digits[i], Color(223, 225, 222));
        graphics.FillRectangle(&seam, x, 64.5f, 44.f, 1.f);
        graphics.FillRectangle(&seam, x - 1, 59.f, 3.f, 12.f);
        graphics.FillRectangle(&seam, x + 42, 59.f, 3.f, 12.f);
    }
    graphics.FillEllipse(&ink, 118, 55, 4, 4);
    graphics.FillEllipse(&ink, 118, 71, 4, 4);
    graphics.Restore(base);

    const unsigned flags = options.flags & calendarOptions;
    if (!flags) return;
    SYSTEMTIME date{};
    GetLocalTime(&date);
    const Color calendarInk(198, 202, 193);
    constexpr float gap = 2.7f;
    const int fields = std::popcount(flags);
    const float span = (222.f - (fields - 1) * gap) / fields;
    float left = 9;
    auto pocket = [&] {
        GraphicsPath panel;
        rounded_rect(panel, {left, 10, span, 15}, 3);
        graphics.FillPath(&plate, &panel);
        graphics.DrawPath(&rim, &panel);
    };
    auto number_at = [&](float x, unsigned value) {
        paint_clock_digit(graphics, {left + span / 2 + x - 3, 12, 6, 11}, value, calendarInk);
    };
    auto suffix_at = [&](float x, unsigned value) {
        paint_clock_korean(graphics, {left + span / 2 + x - 4.8f, 9.75f, 9.6f, 15.5f}, value, calendarInk);
    };
    if (flags & showYear) {
        pocket();
        for (unsigned i = 0, place = 1000; i < 4; ++i, place /= 10)
            number_at(-13.3f + i * 6.7f, date.wYear / place % 10);
        suffix_at(15.4f, 7);
        left += span + gap;
    }
    if (flags & showMonthDay) {
        pocket();
        number_at(-21.3f, date.wMonth / 10);
        number_at(-14.6f, date.wMonth % 10);
        suffix_at(-5.6f, 8);
        number_at(5.3f, date.wDay / 10);
        number_at(12.0f, date.wDay % 10);
        suffix_at(21.0f, 9);
        left += span + gap;
    }
    if (flags & showWeekday) {
        pocket();
        paint_clock_korean(graphics, {left + span / 2 - 20, 10.25f, 40, 14.5f}, date.wDayOfWeek, calendarInk);
    }
}
