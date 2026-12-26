#include "shape_image.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <unordered_set>
#include <windows.h>
#include <objbase.h>
#include <wincrypt.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace fw3::design {
namespace {
using Microsoft::WRL::ComPtr;

struct ImageApartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ImageApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    bool available() const { return SUCCEEDED(result) || result == RPC_E_CHANGED_MODE; }
};

struct ImageSource {
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
};

ImageSource open_frame(const ShapeImage& image, ComPtr<IWICImagingFactory>& factory) {
    ImageSource source;
    if (image.encoded.empty() || image.encoded.size() > maxImageBytes ||
        FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateStream(&source.stream)) ||
        FAILED(source.stream->InitializeFromMemory(const_cast<BYTE*>(image.encoded.data()), static_cast<DWORD>(image.encoded.size()))) ||
        FAILED(factory->CreateDecoderFromStream(source.stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &source.decoder)))
        return {};
    GUID type{};
    if (FAILED(source.decoder->GetContainerFormat(&type)) ||
        (type != GUID_ContainerFormatPng && type != GUID_ContainerFormatJpeg && type != GUID_ContainerFormatBmp &&
         type != GUID_ContainerFormatGif && type != GUID_ContainerFormatTiff))
        return {};
    UINT width{}, height{};
    if (FAILED(source.decoder->GetFrame(0, &source.frame)) || FAILED(source.frame->GetSize(&width, &height)) ||
        !width || !height || static_cast<std::uint64_t>(width) * height > 100000000)
        return {};
    return source;
}

WICBitmapTransformOptions image_orientation(IWICBitmapFrameDecode* frame) {
    ComPtr<IWICMetadataQueryReader> metadata;
    if (FAILED(frame->GetMetadataQueryReader(&metadata))) return WICBitmapTransformRotate0;
    for (const auto key : {L"/app1/ifd/{ushort=274}", L"/ifd/{ushort=274}"}) {
        PROPVARIANT value{};
        const auto result = metadata->GetMetadataByName(key, &value);
        const auto orientation = value.vt == VT_UI2 ? value.uiVal : 0;
        PropVariantClear(&value);
        if (FAILED(result)) continue;
        switch (orientation) {
        case 2: return WICBitmapTransformFlipHorizontal;
        case 3: return WICBitmapTransformRotate180;
        case 4: return WICBitmapTransformFlipVertical;
        case 5: return WICBitmapTransformOptions(WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal);
        case 6: return WICBitmapTransformRotate90;
        case 7: return WICBitmapTransformOptions(WICBitmapTransformRotate90 | WICBitmapTransformFlipVertical);
        case 8: return WICBitmapTransformRotate270;
        default: return WICBitmapTransformRotate0;
        }
    }
    return WICBitmapTransformRotate0;
}

bool valid_image(const ShapeImage& image) {
    ImageApartment apartment;
    if (!apartment.available()) return false;
    ComPtr<IWICImagingFactory> factory;
    return bool(open_frame(image, factory).frame);
}
} // namespace

std::shared_ptr<const ShapeImage> load_shape_image(const std::filesystem::path& path) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || !size || size > maxImageBytes) return {};
    std::ifstream input(path, std::ios::binary);
    auto image = std::make_shared<ShapeImage>();
    image->encoded.resize(static_cast<std::size_t>(size));
    input.read(reinterpret_cast<char*>(image->encoded.data()), static_cast<std::streamsize>(size));
    if (!input || input.peek() != std::char_traits<char>::eof() || !valid_image(*image)) return {};
    return image;
}

std::shared_ptr<const ShapeImage> load_shape_image(std::vector<std::uint8_t> bytes) {
    if (bytes.empty() || bytes.size() > maxImageBytes) return {};
    auto image = std::make_shared<ShapeImage>();
    image->encoded = std::move(bytes);
    return valid_image(*image) ? image : nullptr;
}

std::optional<Point> shape_image_size(const ShapeImage& image) {
    ImageApartment apartment;
    if (!apartment.available()) return {};
    ComPtr<IWICImagingFactory> factory;
    const auto source = open_frame(image, factory);
    UINT width{}, height{};
    if (!source.frame || FAILED(source.frame->GetSize(&width, &height))) return {};
    const auto orientation = image_orientation(source.frame.Get()) & 3;
    if (orientation == WICBitmapTransformRotate90 || orientation == WICBitmapTransformRotate270)
        std::swap(width, height);
    return Point{static_cast<double>(width), static_cast<double>(height)};
}

std::shared_ptr<const ShapeImage> read_shape_image(std::wstring_view text) {
    if (text.empty() || text.size() > (maxImageBytes + 2) / 3 * 4) return {};
    DWORD bytes{};
    constexpr auto flags = CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT;
    const auto length = static_cast<DWORD>(text.size());
    if (!CryptStringToBinaryW(text.data(), length, flags, nullptr, &bytes, nullptr, nullptr) ||
        !bytes || bytes > maxImageBytes) return {};
    auto image = std::make_shared<ShapeImage>();
    image->encoded.resize(bytes);
    if (!CryptStringToBinaryW(text.data(), length, flags, image->encoded.data(), &bytes, nullptr, nullptr)) return {};
    image->encoded.resize(bytes);
    return valid_image(*image) ? image : nullptr;
}

std::string encode_shape_image(const ShapeImage& image) {
    DWORD length{};
    constexpr auto flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    const auto bytes = static_cast<DWORD>(image.encoded.size());
    if (!CryptBinaryToStringA(image.encoded.data(), bytes, flags, nullptr, &length)) return {};
    std::string text(length, '\0');
    if (!CryptBinaryToStringA(image.encoded.data(), bytes, flags, text.data(), &length)) return {};
    text.resize(length);
    return text;
}

static ImagePixels decode_shape_image(const ShapeImage& image, UINT maximumSide = 4096) {
    ImageApartment apartment;
    if (!apartment.available()) return {};
    ComPtr<IWICImagingFactory> factory;
    const auto file = open_frame(image, factory);
    if (!file.frame) return {};
    IWICBitmapSource* source = file.frame.Get();
    ComPtr<IWICBitmapScaler> scaler;
    UINT width{}, height{};
    if (FAILED(source->GetSize(&width, &height))) return {};
    if (const auto longest = std::max(width, height); longest > maximumSide) {
        width = std::max(1u, static_cast<UINT>(std::lround(width * (double(maximumSide) / longest))));
        height = std::max(1u, static_cast<UINT>(std::lround(height * (double(maximumSide) / longest))));
        if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(source, width, height, WICBitmapInterpolationModeFant))) return {};
        source = scaler.Get();
    }
    ComPtr<IWICBitmapFlipRotator> rotator;
    if (const auto orientation = image_orientation(file.frame.Get()); orientation != WICBitmapTransformRotate0) {
        if (FAILED(factory->CreateBitmapFlipRotator(&rotator)) ||
            FAILED(rotator->Initialize(source, orientation))) return {};
        source = rotator.Get();
    }
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(source->GetSize(&width, &height)) ||
        FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                    nullptr, 0, WICBitmapPaletteTypeCustom))) return {};
    ImagePixels result{width, height, std::vector<std::uint8_t>(std::size_t(width) * height * 4)};
    if (FAILED(converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(result.bgra.size()), result.bgra.data()))) return {};
    return result;
}

// Re-encode the oriented first frame without file metadata or other frames.
std::string reference_png_base64(const ShapeImage& image) {
    auto pixels = decode_shape_image(image, 1536);
    if (pixels.bgra.empty()) return {};
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<IWICFormatConverter> converter;
    auto format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) ||
        FAILED(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder)) ||
        FAILED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&frame,nullptr)) || FAILED(frame->Initialize(nullptr)) ||
        FAILED(frame->SetSize(pixels.width,pixels.height)) || FAILED(frame->SetPixelFormat(&format)) ||
        FAILED(factory->CreateBitmapFromMemory(pixels.width,pixels.height,GUID_WICPixelFormat32bppPBGRA,
            pixels.width*4,static_cast<UINT>(pixels.bgra.size()),pixels.bgra.data(),&bitmap)) ||
        FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(bitmap.Get(),format,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)) ||
        FAILED(frame->WriteSource(converter.Get(),nullptr)) || FAILED(frame->Commit()) || FAILED(encoder->Commit())) return {};
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat,STATFLAG_NONAME)) || !stat.cbSize.QuadPart || stat.cbSize.QuadPart > maxImageBytes ||
        FAILED(stream->Seek({},STREAM_SEEK_SET,nullptr))) return {};
    ShapeImage png;
    png.encoded.resize(stat.cbSize.LowPart);
    ULONG read{};
    if (FAILED(stream->Read(png.encoded.data(),stat.cbSize.LowPart,&read)) || read!=stat.cbSize.LowPart) return {};
    return encode_shape_image(png);
}

std::shared_ptr<ImagePixels> ShapeImage::pixels() const {
    {
        const std::lock_guard lock(pixelsMutex);
        if (auto cached = decoded.lock()) return cached;
    }
    auto result = std::make_shared<ImagePixels>(decode_shape_image(*this));
    const std::lock_guard lock(pixelsMutex);
    if (auto cached = decoded.lock()) return cached;
    decoded = result;
    return result;
}

bool image_fill_fits(const Document& doc, std::span<const int> indices, const std::shared_ptr<const ShapeImage>& image,
                     std::span<const Shape> incoming) {
    std::unordered_set<const ShapeImage*> assets;
    std::size_t size{};
    const auto add = [&](const ShapeImage* asset) {
        if (asset && assets.insert(asset).second) size += (asset->encoded.size() + 2) / 3 * 4;
    };
    // Leave room for the document's geometry and annotations.
    add(image.get());
    for (int i = 0; i < static_cast<int>(doc.shapes.size()); ++i)
        if (!std::ranges::binary_search(indices, i)) add(doc.shapes[i].image.get());
    for (const auto& shape : incoming) add(shape.image.get());
    return size <= maxFileBytes - 4 * 1024 * 1024;
}

double image_reference_length(const Shape& shape, Bounds localFrame) {
    auto longest = std::max(localFrame.right - localFrame.left, localFrame.bottom - localFrame.top);
    const auto include = [&](Point a, Point b) { longest = std::max(longest, std::hypot(b.x - a.x, b.y - a.y)); };
    if (is_polygon(shape.kind)) {
        const int count = point_count(shape.kind);
        for (int i = 0; i < count; ++i) include(shape.points[i], shape.points[(i + 1) % count]);
    } else if (shape.contours) {
        for (const auto& contour : *shape.contours)
            for (std::size_t i = 0; i < contour.size(); ++i)
                include(contour_point(shape, contour[i]), contour_point(shape, contour[(i + 1) % contour.size()]));
    }
    return longest;
}
}
