#pragma once

#include "design.hpp"
#include "Fw3Ui.hpp"

namespace fw3::design {

struct GuideVisibility {
    bool horizontal = true, vertical = true;
};
inline constexpr std::uint32_t defaultMultiSelectionArgb = 0xffa3ff00;

void paint_canvas(HDC dc, RECT area, RECT clip, const ui::Context& ui, const Document& doc,
                  int selected, int hovered, Point offset, double zoom, std::optional<Point> snapped,
                  std::span<const int> additional = {}, GuideVisibility visibility = {},
                  std::uint32_t multiSelectionArgb = defaultMultiSelectionArgb);
bool hit_shape(const Shape& shape, Point point, double zoom, bool insideOnly = false);

} // namespace fw3::design
