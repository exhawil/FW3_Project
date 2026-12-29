#pragma once
#include "clock_art.hpp"
#include "widget_data.hpp"

RECT widget_tile(RECT board, unsigned slot, bool focused);
Gdiplus::RectF widget_card(unsigned slot, float width, float height, bool focused);
Gdiplus::RectF widget_clock_area(Gdiplus::RectF card, unsigned flags);
void paint_widget_clock_preview(Gdiplus::Graphics& graphics, Gdiplus::RectF area, unsigned hour,
                                unsigned minute, unsigned flags);
void paint_widget_board(Gdiplus::Graphics& graphics, int width, int height,
                        const WidgetLayout& layout, const WidgetData& data, const ClockDate& date, unsigned minute, unsigned clockFlags, unsigned slotMask = 0xf);

// Interior of each changed meter, aligned to the full tile's source-to-display sampling grid.
void invalidate_system_meters(HWND window, RECT tile, Gdiplus::RectF card, float renderScale,
                              const SystemUsage& previous, const SystemUsage& current);
