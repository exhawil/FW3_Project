#pragma once

#include "canvas.hpp"
#include "Fw3Save.hpp"

namespace fw3::design {

struct PreviewOptions {
    ui::Theme theme = ui::Theme::light;
    unsigned scale = 2;
    bool transparent{};
};

// The caller owns the GDI+ session and the canvas path cache.
HRESULT save_preview(const ui::SaveSelection& destination, const Document& doc, CanvasResources& resources,
                     PreviewOptions options);

} // namespace fw3::design
