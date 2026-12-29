#pragma once
#include "design.hpp"
namespace Gdiplus { class GraphicsPath; }
namespace fw3::design {
std::optional<Shape> glyph_shape(const Gdiplus::GraphicsPath& glyphs, std::optional<Bounds> fit = {});
}
