#pragma once
#include "preview.hpp"

namespace fw3::design {
bool copy_design_selection(HWND owner, const Document& doc, std::span<const int> indices, const std::string& json,
                           CanvasResources& resources, ui::Theme theme);
enum class ClipboardImageLimit { none, count, size };
Document read_design_clipboard(HWND owner, bool& raster, ClipboardImageLimit* limit = nullptr,
                               std::size_t maxObjects = maxShapes, bool imagesOnly = false);
}
