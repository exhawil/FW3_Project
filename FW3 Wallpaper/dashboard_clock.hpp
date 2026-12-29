#pragma once
#include "widget_art.hpp"

RECT dashboard_clock_face(RECT board, unsigned slot, const WidgetLayout& layout, unsigned flags);
RECT dashboard_clock_change(RECT face, unsigned before, unsigned after, unsigned flags, float previous, float phase);
bool paint_dashboard_clock(HDC dc, RECT face, RECT clip, unsigned before, unsigned after, float phase, unsigned flags);
