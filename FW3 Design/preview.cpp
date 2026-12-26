#include "preview.hpp"
#include "connectors.hpp"

#include <algorithm>
#include <cmath>
#include <objidl.h>
#include <gdiplus.h>
#include "pdf_page.hpp"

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

namespace {
bool has_printable_ink(const Shape& shape) {
    if (shape.transparency == 100 || (!has_fill(shape.kind) && shape.strokeWidth == 0)) return false;
    if (shape.neon && shape.neon->autoTransparency < 100 &&
        (!shape.neon->color || (*shape.neon->color >> 24))) return true;
    if (!has_fill(shape.kind)) return shape.visible_stroke();
    if (!shape.text.empty() || (shape.visible_stroke() && (shape.strokeColor || shape.strokeWidth))) return true;
    return shape.fillTransparency < 100 && (shape.image || !shape.fillColor || (*shape.fillColor >> 24) ||
        (shape.pattern && (shape.pattern->color >> 24)) || (shape.fillGradient && (shape.fillGradient->endColor >> 24)));
}

std::unique_ptr<Bitmap> render_objects(const Document& doc, std::span<const int> indices,
                                      CanvasResources& resources, ui::Theme theme, double requested, int limit,
                                      bool clipboard = false, Point* origin = nullptr, double* zoom = nullptr) {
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
        const auto outline = shape.stroke_dip();
        const double margin = clipboard ? (drawing ? std::max(4 + outline * 1.5, drawing->jumpReach + outline / 2.) : outline * .5) :
            drawing ? std::max(9 + outline * 2.3, drawing->jumpReach + outline / 2.) :
            shape.kind == Kind::icon && !shape.strokeWidth ? std::max(b.right - b.left, b.bottom - b.top) * .1 :
            shape.strokeWidth ? outline * .5 : outline * 5.;
        bleed = std::max(bleed, margin + (shape.neon ? shape.neon->radius : 0));
    }
    const double width = frame->right - frame->left, height = frame->bottom - frame->top;
    const double scale = std::min(requested, (limit - 4.) / (std::max({1., width, height}) + 2 * bleed));
    const int margin = 1 + static_cast<int>(std::ceil(bleed * scale));
    if (origin) *origin = {margin / scale - frame->left, margin / scale - frame->top};
    if (zoom) *zoom = scale;
    const RECT area{0, 0, static_cast<LONG>(std::ceil(width * scale)) + 2 * margin,
                   static_cast<LONG>(std::ceil(height * scale)) + 2 * margin};
    ui::Context appearance;
    if (!appearance.update_resources(ui::baseDpi, theme)) return {};
    auto image = std::make_unique<Bitmap>(area.right, area.bottom, PixelFormat32bppPARGB);
    if (image->GetLastStatus() != Ok || !paint_transparent_preview(*image, area, appearance, doc, resources,
        {margin / scale - frame->left, margin / scale - frame->top}, scale, indices)) return {};
    return image;
}

HRESULT measure_objects(const Document& doc, CanvasResources& resources, PreviewOptions options, int limit,
                        std::unique_ptr<Bitmap>& source, Gdiplus::Rect& crop, Bounds* frame) {
    Point origin{};
    double scale{};
    std::vector<int> indices;
    for (int i = 0; i < static_cast<int>(doc.shapes.size()); ++i)
        if (has_printable_ink(doc.shapes[i])) indices.push_back(i);
    if (indices.empty()) return HRESULT_FROM_WIN32(ERROR_NO_DATA);
    source = render_objects(doc, indices, resources, options.theme, options.scale, limit, false, &origin, &scale);
    if (!source) return E_FAIL;
    // Measure the rendered alpha before adding the background. This includes
    // arrowheads, glow, image transparency and antialiased edge pixels.
    const int w = source->GetWidth(), h = source->GetHeight();
    BitmapData pixels{};
    Gdiplus::Rect all(0, 0, w, h);
    if (source->LockBits(&all, ImageLockModeRead, PixelFormat32bppPARGB, &pixels) != Ok) return E_FAIL;
    int left = w, right = -1, top = h, bottom = -1;
    for (int y = 0; y < h; ++y) {
        const auto row = reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(pixels.Scan0) + y * pixels.Stride);
        int x = 0;
        while (x < w && !(row[x] >> 24)) ++x;
        if (x == w) continue;
        left = std::min(left, x);
        top = std::min(top, y);
        bottom = y;
        x = w - 1;
        while (!(row[x] >> 24)) --x;
        right = std::max(right, x);
    }
    source->UnlockBits(&pixels);
    if (right < left) return HRESULT_FROM_WIN32(ERROR_NO_DATA);
    crop = Gdiplus::Rect(left, top, right - left + 1, bottom - top + 1);
    if (frame) *frame = {left/scale-origin.x, top/scale-origin.y, (right+1)/scale-origin.x, (bottom+1)/scale-origin.y};
    return S_OK;
}

HRESULT output_frame(const Document& doc, CanvasResources& resources, PreviewOptions options, Bounds& frame) {
    if (!options.fitObjects && doc.artboard) {
        frame = *doc.artboard;
        return S_OK;
    }
    std::unique_ptr<Bitmap> measurement;
    Gdiplus::Rect crop;
    options.scale = 4;
    return measure_objects(doc, resources, options, maxSide, measurement, crop, &frame);
}

HRESULT render_output(const Document& doc, CanvasResources& resources, PreviewOptions options, int limit,
                      std::unique_ptr<Bitmap>& result) {
    ui::Context context;
    if (!context.update_resources(ui::baseDpi, options.theme)) return E_FAIL;
    std::unique_ptr<Bitmap> source;
    Gdiplus::Rect crop;
    const auto measured = measure_objects(doc, resources, options, limit, source, crop, nullptr);
    if (FAILED(measured)) return measured;
    if (options.transparent) {
        result.reset(source->Clone(crop, PixelFormat32bppPARGB));
    } else {
        result = std::make_unique<Bitmap>(crop.Width, crop.Height, PixelFormat32bppRGB);
        Graphics g(result.get());
        const auto base = context.colors().canvas;
        g.Clear(Color(GetRValue(base), GetGValue(base), GetBValue(base)));
        if (doc.artboardColor) {
            SolidBrush brush(Color(*doc.artboardColor));
            g.FillRectangle(&brush, 0, 0, crop.Width, crop.Height);
        }
        if (g.DrawImage(source.get(), 0, 0, crop.X, crop.Y, crop.Width, crop.Height, UnitPixel) != Ok) return E_FAIL;
    }
    return result && result->GetLastStatus() == Ok ? S_OK : E_FAIL;
}
} // namespace

std::unique_ptr<Bitmap> render_clipboard_preview(const Document& doc, std::span<const int> indices,
                                               CanvasResources& resources, ui::Theme theme) {
    return render_objects(doc, indices, resources, theme, 1., maxSide, true);
}

HRESULT save_preview(const ui::SaveSelection& destination, const Document& doc, CanvasResources& resources,
                     PreviewOptions options) {
    if (options.scale < 1 || options.scale > 4) return E_INVALIDARG;
    if (options.fitObjects) {
        std::unique_ptr<Bitmap> image;
        const auto status = render_output(doc, resources, options, maxSide, image);
        if (FAILED(status)) return status;
        return ui::write_save_file(destination, write_png, image.get());
    }
    const auto frame = doc.artboard ? doc.artboard : content_bounds(doc, false);
    if (!frame) return E_INVALIDARG;
    const auto width = frame->right - frame->left, height = frame->bottom - frame->top;
    double strokeBleed{};
    if (!doc.artboard) {
        for (const auto& shape : doc.shapes) {
            const auto bleed = shape.connector ? 4. + shape.stroke_dip() * 1.5
                                               : shape.stroke_dip(0) / 2.0;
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
HRESULT save_pdf(const ui::SaveSelection& destination, const Document& doc, CanvasResources& resources,
                 PreviewOptions options) try {
    Bounds frame{};
    const auto status = output_frame(doc, resources, options, frame);
    if (FAILED(status)) return status;
    ui::Context context;
    if (!context.update_resources(ui::baseDpi, options.theme)) return E_FAIL;
    PdfPage page(frame);
    paint_pdf_page(page, context, doc, resources, frame);
    return ui::write_save_file(destination, [](IStream* stream, void* data) {
        try { return static_cast<PdfPage*>(data)->write(stream); }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }, &page);
} catch (const std::bad_alloc&) {
    return E_OUTOFMEMORY;
} catch (...) {
    return E_FAIL;
}

short page_orientation(const Document& doc, bool fitObjects) {
    auto frame = fitObjects ? std::optional<Bounds>{} : doc.artboard;
    if (fitObjects) {
        const ConnectorTargets targets(doc);
        for (const auto& shape : doc.shapes) {
            if (!has_printable_ink(shape)) continue;
            const auto b = shape.connector ? route_connector(shape, targets).bounds() : bounds(shape);
            if (!frame) frame = b;
            else frame = Bounds{std::min(frame->left, b.left), std::min(frame->top, b.top),
                                std::max(frame->right, b.right), std::max(frame->bottom, b.bottom)};
        }
    }
    return frame && frame->right - frame->left > frame->bottom - frame->top ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
}

HRESULT print_page(HDC dc, const wchar_t* title, const Document& doc, CanvasResources& resources,
                   bool fitObjects, const wchar_t* output) {
    Bounds frame{};
    const auto status = output_frame(doc, resources, {ui::Theme::light, 4, false, fitObjects}, frame);
    if (FAILED(status)) return status;
    ui::Context context;
    if (!context.update_resources(ui::baseDpi, ui::Theme::light)) return E_FAIL;
    DOCINFOW info{sizeof(DOCINFOW), title, output};
    if (StartDocW(dc, &info) <= 0) return GetLastError() == ERROR_CANCELLED ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : E_FAIL;
    const bool ok = StartPage(dc) > 0 && paint_print_page(dc, context, doc, resources, frame, fitObjects);
    if (!ok || EndPage(dc) <= 0) {
        AbortDoc(dc);
        return E_FAIL;
    }
    return EndDoc(dc) > 0 ? S_OK : E_FAIL;
}
} // namespace fw3::design
