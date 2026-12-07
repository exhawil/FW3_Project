#pragma once
#include "clock_art.hpp"
#include "widget_data.hpp"

Gdiplus::RectF widget_card(unsigned slot, float width, float height);
Gdiplus::RectF widget_clock_area(Gdiplus::RectF card, unsigned flags);
void paint_widget_clock_preview(Gdiplus::Graphics& graphics, Gdiplus::RectF area, unsigned hour,
                                unsigned minute, unsigned flags);
void paint_widget_board(Gdiplus::Graphics& graphics, int width, int height,
                        const WidgetLayout& layout, const WidgetData& data, const ClockDate& date, unsigned clockFlags);
