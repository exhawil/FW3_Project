#pragma once
#include "clock_options.hpp"
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

bool clock_art_ready();
void paint_clock_digit(Gdiplus::Graphics& graphics, const Gdiplus::RectF& bounds,
                       unsigned digit, Gdiplus::Color color);
void paint_clock_korean(Gdiplus::Graphics& graphics, const Gdiplus::RectF& bounds,
                        unsigned glyph, Gdiplus::Color color);
void paint_clock_preview(HDC dc, RECT bounds, const ClockOptions& options);
