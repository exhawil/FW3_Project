#include "image.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace imageview {
using Microsoft::WRL::ComPtr;

namespace {
void require(HRESULT hr) {
    if (FAILED(hr)) throw Error{L"이미지를 읽을 수 없습니다. 파일이나 Windows 이미지 코덱을 확인하세요."};
}

ComPtr<IWICBitmap> native_thumbnail(IWICImagingFactory* factory, IWICBitmapSource* source,
                                    UINT width, UINT height, UINT wantedWidth, UINT wantedHeight) {
    ComPtr<IWICBitmapSourceTransform> transform;
    if (FAILED(source->QueryInterface(IID_PPV_ARGS(&transform)))) return {};
    UINT scaledWidth = wantedWidth, scaledHeight = wantedHeight;
    auto format = GUID_WICPixelFormat24bppBGR;
    if (FAILED(transform->GetClosestSize(&scaledWidth, &scaledHeight)) ||
        scaledWidth < wantedWidth || scaledHeight < wantedHeight ||
        (scaledWidth == width && scaledHeight == height) ||
        uint64_t(scaledWidth) * scaledHeight > 12000000 ||
        FAILED(transform->GetClosestPixelFormat(&format))) return {};

    ComPtr<IWICBitmap> result;
    ComPtr<IWICBitmapLock> lock;
    const WICRect rect{0, 0, static_cast<INT>(scaledWidth), static_cast<INT>(scaledHeight)};
    UINT stride = 0, capacity = 0;
    BYTE* data = nullptr;
    if (FAILED(factory->CreateBitmap(scaledWidth, scaledHeight, format, WICBitmapCacheOnLoad, &result)) ||
        FAILED(result->Lock(&rect, WICBitmapLockWrite, &lock)) ||
        FAILED(lock->GetStride(&stride)) || FAILED(lock->GetDataPointer(&capacity, &data)) ||
        FAILED(transform->CopyPixels(nullptr, scaledWidth, scaledHeight, &format, WICBitmapTransformRotate0,
                                     stride, capacity, data))) return {};
    return result;
}

WICBitmapTransformOptions orientation(IWICBitmapFrameDecode* frame, const GUID& format) {
    if (format != GUID_ContainerFormatJpeg && format != GUID_ContainerFormatTiff) return WICBitmapTransformRotate0;
    ComPtr<IWICMetadataQueryReader> reader;
    if (FAILED(frame->GetMetadataQueryReader(&reader))) return WICBitmapTransformRotate0;
    PROPVARIANT value{};
    const auto hr = reader->GetMetadataByName(format == GUID_ContainerFormatJpeg
        ? L"/app1/ifd/{ushort=274}" : L"/ifd/{ushort=274}", &value);
    const auto tag = SUCCEEDED(hr) && value.vt == VT_UI2 ? value.uiVal : 0;
    PropVariantClear(&value);
    switch (tag) {
    case 2: return WICBitmapTransformFlipHorizontal;
    case 3: return WICBitmapTransformRotate180;
    case 4: return WICBitmapTransformFlipVertical;
    case 5: return WICBitmapTransformOptions(WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal);
    case 6: return WICBitmapTransformRotate90;
    case 7: return WICBitmapTransformOptions(WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal);
    case 8: return WICBitmapTransformRotate270;
    default: return WICBitmapTransformRotate0;
    }
}
}

void Decoder::initialize() {
    if (!factory) require(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                           IID_PPV_ARGS(&factory)));
}

ComPtr<IWICBitmapDecoder> Decoder::open(const fs::path& path, Content* content) {
    initialize();
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    if (content) {
        require(factory->CreateStream(&stream));
        require(stream->InitializeFromMemory(content->bytes.get(), content->size));
        require(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder));
    } else {
        require(factory->CreateDecoderFromFilename(long_path(path).c_str(), nullptr, GENERIC_READ,
                                                    WICDecodeMetadataCacheOnDemand, &decoder));
    }
    return decoder;
}

Decoder::Frame Decoder::input_frame(const fs::path& path, Content* content, bool metadataOnly, SIZE bounds, bool preview) {
    const bool webp = content ? content->size >= 12 && !std::memcmp(content->bytes.get(), "RIFF", 4) &&
        !std::memcmp(content->bytes.get() + 8, "WEBP", 4) :
        _wcsicmp(path.extension().c_str(), L".webp") == 0;
    if (webp) return webp_frame(path, content, metadataOnly, bounds, preview);
    Frame result;
    result.decoder = open(path, content);
    ComPtr<IWICBitmapFrameDecode> frame;
    require(result.decoder->GetFrame(0, &frame));
    require(frame->GetSize(&result.width, &result.height));
    if (metadataOnly) require(result.decoder->GetFrameCount(&result.frames));
    result.decoder->GetContainerFormat(&result.format);
    result.transform = orientation(frame.Get(), result.format);
    result.bitmap = std::move(frame);
    return result;
}

Dimensions Decoder::info(const fs::path& path, Content* content) {
    auto frame = input_frame(path, content, true);
    if (frame.transform & 1) std::swap(frame.width, frame.height);
    return {frame.width, frame.height, frame.frames};
}

std::shared_ptr<Image> make_image_bitmap(SIZE size, bool alpha, BYTE*& pixels, bool shareWithEncoder) {
    if (size.cx <= 0 || size.cy <= 0 || uint64_t(size.cx) * size.cy > MAXDWORD / 4)
        throw Error{L"이미지 크기가 Windows 비트맵 처리 범위를 벗어났습니다."};
    auto image = std::make_shared<Image>();
    image->width = size.cx;
    image->height = size.cy;
    image->sourceWidth = size.cx;
    image->sourceHeight = size.cy;
    image->alpha = alpha;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = size.cx;
    info.bmiHeader.biHeight = -size.cy;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    if (shareWithEncoder) {
        image->pixelSection.reset(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                                     static_cast<DWORD>(image->bytes()), nullptr));
        if (!image->pixelSection) throw Error{L"이미지를 저장할 메모리가 부족합니다."};
    }
    void* data = nullptr;
    image->bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &data, image->pixelSection.value, 0);
    pixels = static_cast<BYTE*>(data);
    if (!image->bitmap) throw Error{L"이미지를 표시할 메모리가 부족합니다."};
    return image;
}

SIZE Decoder::display_size(UINT width, UINT height, SIZE bounds, bool preview) {
    const double ratio = std::min({1.0, double(std::clamp(bounds.cx, 1L, 8192L)) / width,
        double(std::clamp(bounds.cy, 1L, 8192L)) / height,
        std::sqrt((preview ? 800000.0 : 12000000.0) / (double(width) * height))});
    return {std::max(1L, std::lround(width * ratio)), std::max(1L, std::lround(height * ratio))};
}

std::shared_ptr<Image> Decoder::read(const fs::path& path, Content* content, SIZE bounds, DecodeOptions options) {
    if (options.superseded()) return {};
    const auto frame = input_frame(path, content, false, bounds, options.preview);
    const UINT width = frame.width, height = frame.height;
    constexpr auto maxCoordinate = static_cast<UINT>(std::numeric_limits<LONG>::max());
    if (!width || !height || width > maxCoordinate || height > maxCoordinate)
        throw Error{L"이미지의 가로 또는 세로 크기를 처리할 수 없습니다."};

    const auto transform = frame.transform;
    const bool swapped = (transform & 1) != 0;
    const UINT displayWidth = swapped ? height : width;
    const UINT displayHeight = swapped ? width : height;
    const auto normal = display_size(displayWidth, displayHeight, bounds, false);
    const auto size = options.preview ? display_size(displayWidth, displayHeight, bounds, true) : normal;
    const bool preview = options.preview && (size.cx < normal.cx || size.cy < normal.cy);
    const auto scaledWidth = static_cast<UINT>(swapped ? size.cy : size.cx);
    const auto scaledHeight = static_cast<UINT>(swapped ? size.cx : size.cy);
    if (options.superseded()) return {};

    IWICBitmapSource* source = frame.bitmap.Get();
    ComPtr<IWICBitmap> native;
    UINT inputWidth = 0, inputHeight = 0;
    require(source->GetSize(&inputWidth, &inputHeight));
    if ((options.thumbnail || preview || uint64_t(width) * height > 12000000) && frame.format == GUID_ContainerFormatJpeg) {
        native = native_thumbnail(factory.Get(), source, width, height, scaledWidth, scaledHeight);
        if (native) {
            source = native.Get();
            require(source->GetSize(&inputWidth, &inputHeight));
        }
    }
    if (options.superseded()) return {};
    ComPtr<IWICBitmapScaler> scaler;
    if (scaledWidth != inputWidth || scaledHeight != inputHeight) {
        require(factory->CreateBitmapScaler(&scaler));
        require(scaler->Initialize(source, scaledWidth, scaledHeight,
                                   preview ? WICBitmapInterpolationModeNearestNeighbor :
                                   options.thumbnail && !native ? WICBitmapInterpolationModeLinear : WICBitmapInterpolationModeFant));
        source = scaler.Get();
    }
    const bool alpha = frame.format != GUID_ContainerFormatJpeg;
    const auto& pixelFormat = alpha ? GUID_WICPixelFormat32bppPBGRA : GUID_WICPixelFormat32bppBGR;
    WICPixelFormatGUID originalFormat{};
    require(source->GetPixelFormat(&originalFormat));
    ComPtr<IWICFormatConverter> converter;
    if (originalFormat != pixelFormat) {
        require(factory->CreateFormatConverter(&converter));
        require(converter->Initialize(source, pixelFormat, WICBitmapDitherTypeNone, nullptr, 0.0,
                                      WICBitmapPaletteTypeCustom));
        source = converter.Get();
    }
    ComPtr<IWICBitmapFlipRotator> rotator;
    if (transform != WICBitmapTransformRotate0) {
        require(factory->CreateBitmapFlipRotator(&rotator));
        require(rotator->Initialize(source, transform));
        source = rotator.Get();
    }
    if (options.superseded()) return {};
    BYTE* pixels = nullptr;
    auto image = make_image_bitmap({static_cast<LONG>(swapped ? scaledHeight : scaledWidth),
                                    static_cast<LONG>(swapped ? scaledWidth : scaledHeight)}, alpha, pixels);
    image->preview = preview;
    image->sourceWidth = displayWidth;
    image->sourceHeight = displayHeight;
    require(source->CopyPixels(nullptr, static_cast<UINT>(image->width) * 4,
                               static_cast<UINT>(image->bytes()), pixels));
    // A BGRA decoder output does not imply the picture has transparent pixels.
    if (alpha) {
        const auto* end = pixels + image->bytes();
        const auto* p = pixels;
        while (p != end && p[3] == 255) p += 4;
        image->alpha = p != end;
    }
    return image;
}
}
