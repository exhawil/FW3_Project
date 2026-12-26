#include "design_clipboard.hpp"
#include "shape_image.hpp"

#include <algorithm>
#include <cstring>
#include <sstream>
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <shlobj.h>
#include <winrt/base.h>

namespace fw3::design {
namespace {
UINT objects_format() { static const auto value = RegisterClipboardFormatW(L"FW3 Design Objects JSON"); return value; }
UINT png_format() { static const auto value = RegisterClipboardFormatW(L"PNG"); return value; }
constexpr std::size_t maxClipboardDib = 64 * 1024 * 1024;

struct Clipboard {
    bool open;
    explicit Clipboard(HWND owner) : open(OpenClipboard(owner) != FALSE) {}
    ~Clipboard() { if (open) CloseClipboard(); }
};
struct Memory {
    HGLOBAL handle{};
    explicit Memory(std::size_t size) : handle(GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, size)) {}
    ~Memory() { if (handle) GlobalFree(handle); }
    bool publish(UINT format) {
        if (!handle || !format || !SetClipboardData(format, handle)) return false;
        handle = nullptr;
        return true;
    }
};

bool fill_memory(HGLOBAL handle, const void* data, std::size_t size) {
    if (auto* memory = GlobalLock(handle)) {
        std::memcpy(memory, data, size);
        GlobalUnlock(handle);
        return true;
    }
    return false;
}

bool write_dib(HGLOBAL handle, Gdiplus::Bitmap& bitmap) {
    auto* bytes = static_cast<BYTE*>(GlobalLock(handle));
    if (!bytes) return false;
    const auto w = static_cast<INT>(bitmap.GetWidth()), h = static_cast<INT>(bitmap.GetHeight());
    auto& header = *reinterpret_cast<BITMAPV5HEADER*>(bytes);
    header = {};
    header.bV5Size = sizeof(header);
    header.bV5Width = w;
    header.bV5Height = -h;
    header.bV5Planes = 1;
    header.bV5BitCount = 32;
    header.bV5Compression = BI_BITFIELDS;
    header.bV5SizeImage = static_cast<DWORD>(w * h * 4);
    header.bV5RedMask = 0x00ff0000;
    header.bV5GreenMask = 0x0000ff00;
    header.bV5BlueMask = 0x000000ff;
    header.bV5AlphaMask = 0xff000000;
    header.bV5CSType = LCS_sRGB;
    header.bV5Intent = LCS_GM_IMAGES;
    Gdiplus::BitmapData data{};
    const Gdiplus::Rect rect(0, 0, w, h);
    const bool ok = bitmap.LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &data) == Gdiplus::Ok;
    if (ok) {
        for (int y = 0; y < h; ++y)
            std::memcpy(bytes + sizeof(header) + y * w * 4, static_cast<const BYTE*>(data.Scan0) + y * data.Stride, w * 4);
        bitmap.UnlockBits(&data);
    }
    GlobalUnlock(handle);
    return ok;
}

std::vector<std::uint8_t> read_memory(UINT format, std::size_t limit) {
    if (!format) return {};
    const auto memory = GetClipboardData(format);
    const auto size = GlobalSize(memory);
    if (!size || size > limit) return {};
    const auto* data = static_cast<const std::uint8_t*>(GlobalLock(memory));
    if (!data) return {};
    std::vector<std::uint8_t> result(data, data + size);
    GlobalUnlock(memory);
    return result;
}

std::vector<std::uint8_t> wrap_dib(std::span<const std::uint8_t> dib) {
    BITMAPINFOHEADER header{};
    if (dib.size() < sizeof(header)) return {};
    std::memcpy(&header, dib.data(), sizeof(header));
    if (header.biSize != sizeof(BITMAPINFOHEADER) && header.biSize != sizeof(BITMAPV4HEADER) &&
        header.biSize != sizeof(BITMAPV5HEADER)) return {};
    const auto externalMasks = header.biSize == sizeof(header) && header.biCompression == BI_BITFIELDS ? 12u : 0u;
    const auto colors = header.biClrUsed ? header.biClrUsed :
        (header.biBitCount && header.biBitCount <= 8 ? 1u << header.biBitCount : 0u);
    const auto offset = std::uint64_t(header.biSize) + externalMasks + std::uint64_t(colors) * sizeof(RGBQUAD);
    if (offset >= dib.size() || dib.size() + sizeof(BITMAPFILEHEADER) > maxClipboardDib ||
        header.biWidth <= 0 || header.biHeight == 0 ||
        std::int64_t(header.biWidth) * std::abs(std::int64_t(header.biHeight)) > 16000000) return {};
    BITMAPFILEHEADER file{};
    file.bfType = 0x4d42;
    file.bfSize = static_cast<DWORD>(dib.size() + sizeof(file));
    file.bfOffBits = static_cast<DWORD>(offset + sizeof(file));
    std::vector<std::uint8_t> bytes(file.bfSize);
    std::memcpy(bytes.data(), &file, sizeof(file));
    std::memcpy(bytes.data() + sizeof(file), dib.data(), dib.size());
    return bytes;
}

std::vector<std::uint8_t> png_bytes(Gdiplus::Bitmap& bitmap) {
    winrt::com_ptr<IStream> stream;
    HGLOBAL data{};
    STATSTG stat{};
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, stream.put())) ||
        FAILED(write_preview_png(stream.get(), bitmap)) || FAILED(stream->Stat(&stat, STATFLAG_NONAME)) ||
        FAILED(GetHGlobalFromStream(stream.get(), &data)) || !stat.cbSize.QuadPart || stat.cbSize.QuadPart > maxImageBytes)
        return {};
    const auto* bytes = static_cast<const std::uint8_t*>(GlobalLock(data));
    if (!bytes) return {};
    const auto size = static_cast<std::size_t>(stat.cbSize.QuadPart);
    std::vector<std::uint8_t> result(bytes, bytes + size);
    GlobalUnlock(data);
    return result;
}

std::shared_ptr<const ShapeImage> read_dib(std::span<const std::uint8_t> dib) {
    auto bmp = wrap_dib(dib);
    if (bmp.empty()) return {};
    if (bmp.size() <= maxImageBytes) return load_shape_image(std::move(bmp));
    winrt::com_ptr<IStream> stream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, stream.put()))) return {};
    ULONG written{};
    if (FAILED(stream->Write(bmp.data(), static_cast<ULONG>(bmp.size()), &written)) || written != bmp.size() ||
        FAILED(stream->Seek({}, STREAM_SEEK_SET, nullptr))) return {};
    Gdiplus::Bitmap bitmap(stream.get());
    if (bitmap.GetLastStatus() != Gdiplus::Ok) return {};
    return load_shape_image(png_bytes(bitmap));
}

bool read_objects(const std::string& json, Document& result) {
    if (json.empty()) return false;
    std::istringstream in(json);
    return read(in, result) && !result.shapes.empty();
}

std::vector<std::filesystem::path> read_file_paths(ClipboardImageLimit& limit) {
    const auto drop = static_cast<HDROP>(GetClipboardData(CF_HDROP));
    if (!drop || GlobalSize(drop) < sizeof(DROPFILES)) return {};
    const UINT count = DragQueryFileW(drop, 0xffffffffu, nullptr, 0);
    if (count > maxShapes) {
        limit = ClipboardImageLimit::count;
        return {};
    }
    std::vector<std::filesystem::path> paths;
    paths.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        const auto length = DragQueryFileW(drop, i, nullptr, 0);
        if (!length || length >= 32767) continue;
        std::wstring path(length + 1, L'\0');
        if (DragQueryFileW(drop, i, path.data(), length + 1) != length) continue;
        path.resize(length);
        paths.emplace_back(std::move(path));
    }
    return paths;
}

Shape image_rectangle(std::shared_ptr<const ShapeImage> image, Point size) {
    Shape shape{Kind::quadrilateral};
    shape.points = {Point{0, 0}, Point{size.x, 0}, size, Point{0, size.y}};
    shape.fillColor = 0;
    shape.strokeWidth = 1;
    shape.image = std::move(image);
    shape.stretchImage = true;
    return shape;
}
}

bool copy_design_selection(HWND owner, const Document& doc, std::span<const int> indices, const std::string& json,
                           CanvasResources& resources, ui::Theme theme) {
    if (!objects_format() || !png_format()) return false;
    auto bitmap = render_clipboard_preview(doc, indices, resources, theme);
    if (!bitmap) return false;
    const auto png = png_bytes(*bitmap);
    Memory native(json.size() + 1), dib(sizeof(BITMAPV5HEADER) + std::size_t(bitmap->GetWidth()) * bitmap->GetHeight() * 4),
        image(png.size());
    const bool encoded = !png.empty() && fill_memory(image.handle, png.data(), png.size());
    const bool drawn = write_dib(dib.handle, *bitmap);
    if ((!encoded && !drawn) || !fill_memory(native.handle, json.c_str(), json.size() + 1)) return false;
    Clipboard clipboard(owner);
    if (!clipboard.open || !EmptyClipboard() || !native.publish(objects_format())) return false;
    const bool pngPublished = encoded && image.publish(png_format());
    const bool dibPublished = drawn && dib.publish(CF_DIBV5);
    return pngPublished || dibPublished;
}

Document read_design_clipboard(HWND owner, bool& raster, ClipboardImageLimit* imageLimit, std::size_t maxObjects, bool imagesOnly) {
    raster = false;
    ClipboardImageLimit limit = ClipboardImageLimit::none;
    if (imageLimit) *imageLimit = limit;
    std::vector<std::uint8_t> native, text, png, dib;
    std::vector<std::filesystem::path> files;
    {
        Clipboard clipboard(owner);
        if (!clipboard.open) return {};
        if (!imagesOnly) {
            native = read_memory(objects_format(), maxFileBytes + 32);
            if (native.empty()) text = read_memory(CF_UNICODETEXT, (maxFileBytes + 1) * sizeof(wchar_t));
        }
        if (native.empty()) {
            files = read_file_paths(limit);
            png = read_memory(png_format(), maxImageBytes);
            if (png.empty()) {
                dib = read_memory(CF_DIBV5, maxClipboardDib);
                if (dib.empty()) dib = read_memory(CF_DIB, maxClipboardDib);
            }
        }
    }
    Document result;
    if (!native.empty()) {
        const auto end = std::find(native.begin(), native.end(), 0);
        if (end != native.end() && read_objects({native.begin(), end}, result)) return result;
        return {};
    }
    if (!text.empty() && text.size() % sizeof(wchar_t) == 0) {
        std::wstring wide(text.size() / sizeof(wchar_t), L'\0');
        std::memcpy(wide.data(), text.data(), text.size());
        const auto end = wide.find(L'\0');
        if (end != wide.npos) {
            wide.resize(end);
            if (valid_annotation(wide, maxFileBytes) && read_objects(winrt::to_string(wide), result)) return result;
        }
    }
    if (limit != ClipboardImageLimit::none) {
        if (imageLimit) *imageLimit = limit;
        return {};
    }
    std::size_t encodedSize{};
    for (const auto& path : files) {
        auto image = load_shape_image(path);
        if (!image) continue;
        const auto size = shape_image_size(*image);
        if (!size) continue;
        if (result.shapes.size() >= maxObjects) {
            if (imageLimit) *imageLimit = ClipboardImageLimit::count;
            return {};
        }
        encodedSize += (image->encoded.size() + 2) / 3 * 4;
        if (encodedSize > maxFileBytes - 4 * 1024 * 1024) {
            if (imageLimit) *imageLimit = ClipboardImageLimit::size;
            return {};
        }
        result.shapes.push_back(image_rectangle(std::move(image), *size));
    }
    if (!result.shapes.empty()) {
        raster = true;
        return result;
    }
    auto image = load_shape_image(std::move(png));
    if (!image && !dib.empty()) image = read_dib(dib);
    if (!image) return {};
    const auto pixels = image->pixels();
    if (!pixels->width || !pixels->height) return {};
    result.shapes.push_back(image_rectangle(std::move(image),
        {static_cast<double>(pixels->width), static_cast<double>(pixels->height)}));
    raster = true;
    return result;
}
}
