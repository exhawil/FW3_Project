#pragma once

#include "design.hpp"
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

namespace fw3::design {
class NeonCache {
public:
    NeonCache();
    ~NeonCache();
private:
    struct Entries;
    std::unique_ptr<Entries> entries_;
    friend void paint_neon_glow(Gdiplus::Graphics&, Gdiplus::GraphicsPath&, Bounds, Bounds, Bounds, double,
                                Gdiplus::LineJoin, double, Gdiplus::Color, const NeonEffect&, bool,
                                Gdiplus::GraphicsPath*, NeonCache*);
};

void paint_neon_glow(Gdiplus::Graphics& destination, Gdiplus::GraphicsPath& path, Bounds shapeBounds,
                     Bounds viewport, Bounds dirty, double viewScale, Gdiplus::LineJoin outlineJoin, double outlineWidth,
                     Gdiplus::Color hue, const NeonEffect& effect, bool fillPath,
                     Gdiplus::GraphicsPath* filledHeads = nullptr, NeonCache* cache = nullptr);
}
