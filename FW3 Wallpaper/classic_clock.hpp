#pragma once
#include "clock_art.hpp"

RECT classic_clock_change(RECT board, unsigned before, unsigned after, unsigned flags);
RECT classic_clock_step(RECT board, unsigned before, unsigned after, unsigned flags, float previous, float phase);
bool paint_classic_clock(HDC dc, RECT board, RECT clip, unsigned before, unsigned after,
                         float phase, unsigned flags, const ClockDate& date, unsigned frameRate = defaultFrameRate);
