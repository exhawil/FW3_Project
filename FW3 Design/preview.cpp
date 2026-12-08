#include "preview.hpp"
#include "connectors.hpp"

#include <algorithm>
#include <cmath>
#include <objidl.h>
#include <gdiplus.h>

namespace fw3::design {
namespace {
using namespace Gdiplus;

constexpr int maxSide = 3072;
constexpr int padding = 24;

struct PreviewSurface {
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bitmap{};
    HGDIOBJ previous{};
    void* pixels{};

    ~PreviewSurface() {
        if (previous) SelectObject(dc, previous);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
    }

    bool create(int width, int height) {
        if (!dc) return false;
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!bitmap) return false;
        const auto result = SelectObject(dc, bitmap);
        if (!result || result == HGDI_ERROR) return false;
        previous = result;
        return true;
    }
};

HRESULT write_png(IStream* stream, void* value) {
    UINT count{}, size{};
    if (GetImageEncodersSize(&count, &size) != Ok || !size) return E_FAIL;
    // The encoder records contain pointers and need aligned storage.
    std::vector<ImageCodecInfo> codecs((size + sizeof(ImageCodecInfo) - 1) / sizeof(ImageCodecInfo));
    if (GetImageEncoders(count, size, codecs.data()) != Ok) return E_FAIL;
    for (UINT i = 0; i < count; ++i) {
        if (codecs[i].FormatID == ImageFormatPNG) {
            auto& image = *static_cast<Bitmap*>(value);
            return image.Save(stream, &codecs[i].Clsid) == Ok ? S_OK : E_FAIL;
        }
    }
    return E_FAIL;
}
} // namespace

HRESULT write_preview_png(IStream* stream, Bitmap& image) { return write_png(stream, &image); }

std::unique_ptr<Bitmap> render_clipboard_preview(const Document& doc, std::span<const int> indices,
                                               CanvasResources& resources, ui::Theme theme) {
    if (indices.empty()) return {};
    const auto connectors = resources.connector_drawings(doc);
    std::optional<Bounds> frame;
    double bleed = 1;
    for (const auto index : indices) {
        const auto& shape = doc.shapes[index];
        const auto* drawing = shape.connector ? &(*connectors)[index] : nullptr;
        const auto b = drawing ? drawing->route.bounds() : bounds(shape);
        if (!frame) frame = b;
        else frame = Bounds{std::min(frame->left, b.left), std::min(frame->top, b.top),
                            std::max(frame->right, b.right), std::max(frame->bottom, b.bottom)};
        const auto outline = shape.strokeWidth.value_or(2);
        const double margin = drawing ? std::max(4 + outline * 1.5, drawing->jumpReach + outline / 2.) : outline * .5;
        bleed = std::max(bleed, margin + (shape.neon ? shape.neon->radius : 0));
    }
    const double width = frame->right - frame->left, height = frame->bottom - frame->top;
    const double scale = std::min(1., (maxSide - 4.) / (std::max({1., width, height}) + 2 * bleed));
    const int margin = 1 + static_cast<int>(std::ceil(bleed * scale));
    const RECT area{0, 0, static_cast<LONG>(std::ceil(width * scale)) + 2 * margin,
                   static_cast<LONG>(std::ceil(height * scale)) + 2 * margin};
    ui::Context appearance;
    if (!appearance.update_resources(ui::baseDpi, theme)) return {};
    auto image = std::make_unique<Bitmap>(area.right, area.bottom, PixelFormat32bppPARGB);
    if (image->GetLastStatus() != Ok || !paint_transparent_preview(*image, area, appearance, doc, resources,
        {margin / scale - frame->left, margin / scale - frame->top}, scale, indices)) return {};
    return image;
}

HRESULT save_preview(const ui::SaveSelection& destination, const Document& doc, CanvasResources& resources,
                     PreviewOptions options) {
    if (options.scale < 1 || options.scale > 4) return E_INVALIDARG;
    const auto frame = doc.artboard ? doc.artboard : content_bounds(doc, false);
    if (!frame) return E_INVALIDARG;
    const auto width = frame->right - frame->left, height = frame->bottom - frame->top;
    double strokeBleed{};
    if (!doc.artboard) {
        for (const auto& shape : doc.shapes) {
            const auto bleed = shape.connector ? 4. + shape.strokeWidth.value_or(2) * 1.5
                                               : shape.strokeWidth.value_or(0) / 2.0;
            strokeBleed = std::max(strokeBleed, bleed);
        }
    }
    const int paddingPixels = doc.artboard ? 0 : padding;
    const int rounding = strokeBleed > 0 ? 1 : 0;
    const auto zoom = std::min(static_cast<double>(options.scale), (maxSide - 2.0 * (paddingPixels + rounding)) /
        (std::max({1.0, width, height}) + 2 * strokeBleed));
    const int margin = paddingPixels + static_cast<int>(std::ceil(strokeBleed * zoom));
    const int pixelsWide = std::clamp(static_cast<int>(std::ceil(width * zoom)) + 2 * margin, 1, maxSide);
    const int pixelsHigh = std::clamp(static_cast<int>(std::ceil(height * zoom)) + 2 * margin, 1, maxSide);
    ui::Context context;
    if (!context.update_resources(ui::baseDpi, options.theme)) return E_FAIL;
    const RECT area{0, 0, pixelsWide, pixelsHigh};
    const Point offset{margin / zoom - frame->left, margin / zoom - frame->top};
    if (options.transparent) {
        Bitmap image(pixelsWide, pixelsHigh, PixelFormat32bppPARGB);
        if (image.GetLastStatus() != Ok || !paint_transparent_preview(image, area, context, doc, resources, offset, zoom))
            return E_FAIL;
        return ui::write_save_file(destination, write_png, &image);
    }
    PreviewSurface surface;
    if (!surface.create(pixelsWide, pixelsHigh)) return E_OUTOFMEMORY;
    paint_canvas(surface.dc, area, area, context, doc, resources, -1, -1, offset, zoom, {}, {}, {false, false},
                 defaultMultiSelectionArgb, false);
    GdiFlush();
    Bitmap image(pixelsWide, pixelsHigh, pixelsWide * 4, PixelFormat32bppRGB, static_cast<BYTE*>(surface.pixels));
    if (image.GetLastStatus() != Ok) return E_FAIL;
    return ui::write_save_file(destination, write_png, &image);
}
} // namespace fw3::design
