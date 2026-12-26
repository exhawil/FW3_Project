#pragma once

#include "canvas.hpp"
#include "Fw3Save.hpp"

namespace fw3::design {

struct PreviewOptions {
    ui::Theme theme = ui::Theme::light;
    unsigned scale = 2;
    bool transparent{};
    bool fitObjects{};
};

// The caller owns the GDI+ session and the canvas path cache.
HRESULT save_preview(const ui::SaveSelection& destination, const Document& doc, CanvasResources& resources,
                     PreviewOptions options);
HRESULT save_pdf(const ui::SaveSelection& destination, const Document& doc, CanvasResources& resources,
                 PreviewOptions options);
short page_orientation(const Document& doc, bool fitObjects);
HRESULT print_page(HDC dc, const wchar_t* title, const Document& doc, CanvasResources& resources,
                   bool fitObjects, const wchar_t* output = nullptr);

std::unique_ptr<Gdiplus::Bitmap> render_clipboard_preview(const Document& doc, std::span<const int> indices,
                                                        CanvasResources& resources, ui::Theme theme);
HRESULT write_preview_png(IStream* stream, Gdiplus::Bitmap& image);

} // namespace fw3::design
