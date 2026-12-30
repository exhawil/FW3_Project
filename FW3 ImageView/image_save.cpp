#include "image_save.hpp"
#include "image.hpp"
#include "fsr_view.hpp"
#include "neural_view.hpp"
#include <algorithm>
#include <webp/encode.h>
#include <gdiplus.h>
#include <numbers>

namespace imageview {
namespace {
namespace ui = fw3::ui;
using Microsoft::WRL::ComPtr;
using namespace save;

constexpr ui::SaveChoice offOn[]{{0, L"끄기"}, {1, L"켜기"}};
constexpr ui::SaveChoice pngFilters[]{{WICPngFilterAdaptive, L"자동"}, {WICPngFilterNone, L"없음"}};
constexpr ui::SaveChoice jpegQualities[]{{100, L"100%"}, {95, L"95%"}, {90, L"90%"},
    {85, L"85%"}, {80, L"80%"}, {75, L"75%"}, {70, L"70%"}, {60, L"60%"},
    {50, L"50%"}, {40, L"40%"}, {30, L"30%"}, {20, L"20%"}, {10, L"10%"}};
constexpr ui::SaveChoice jpegSampling[]{{WICJpegYCrCbSubsamplingDefault, L"자동"},
    {WICJpegYCrCbSubsampling444, L"4:4:4"}, {WICJpegYCrCbSubsampling422, L"4:2:2"},
    {WICJpegYCrCbSubsampling420, L"4:2:0"}};
constexpr ui::SaveChoice tiffCompression[]{{WICTiffCompressionLZW, L"LZW"}, {WICTiffCompressionZIP, L"ZIP"},
    {WICTiffCompressionNone, L"압축 없음"}};
constexpr ui::SaveChoice bmpFormats[]{{0, L"24비트"}, {1, L"32비트 (투명도 포함)"}};

constexpr ui::SaveOption pngOptions[]{{interlace, L"인터레이스", offOn, 0},
    {pngFilter, L"PNG 필터", pngFilters, WICPngFilterAdaptive}};
constexpr ui::SaveOption jpegOptions[]{{quality, L"JPEG 품질", jpegQualities, 90},
    {subsampling, L"색차 서브샘플링", jpegSampling, WICJpegYCrCbSubsamplingDefault}};
constexpr ui::SaveOption tiffOptions[]{{compression, L"TIFF 압축", tiffCompression, WICTiffCompressionLZW}};
constexpr ui::SaveOption bmpOptions[]{{bmpAlpha, L"BMP 픽셀 형식", bmpFormats, 0}};
constexpr ui::SaveOption webpOptions[]{{quality, L"WebP 품질 (손실 모드)", jpegQualities, 90},
    {webpLossless, L"무손실", offOn, 0}};
constexpr ui::SaveFormat formats[]{{png, L"PNG 이미지 (*.png)", L"*.png", L"png", pngOptions},
    {jpeg, L"JPEG 이미지 (*.jpg, *.jpeg)", L"*.jpg;*.jpeg", L"jpg", jpegOptions},
    {tiff, L"TIFF 이미지 (*.tif, *.tiff)", L"*.tif;*.tiff", L"tif", tiffOptions},
    {bmp, L"BMP 이미지 (*.bmp)", L"*.bmp", L"bmp", bmpOptions},
    {webp, L"WebP 이미지 (*.webp)", L"*.webp", L"webp", webpOptions, WEBP_MAX_DIMENSION}};
constexpr ui::SaveDialogConfig saveConfig{formats, L"FW3 ImageView\\Save"};

struct Apartment {
    HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
};

HRESULT set_option(IPropertyBag2& bag, const wchar_t* name, VARIANT value) {
    PROPBAG2 property{};
    property.pstrName = const_cast<wchar_t*>(name);
    return bag.Write(1, &property, &value);
}

VARIANT boolean(DWORD option) {
    VARIANT result{};
    result.vt = VT_BOOL;
    result.boolVal = option ? VARIANT_TRUE : VARIANT_FALSE;
    return result;
}

VARIANT byte(DWORD option) {
    VARIANT result{};
    result.vt = VT_UI1;
    result.bVal = static_cast<BYTE>(option);
    return result;
}

HRESULT configure(IPropertyBag2& bag, const ui::SaveSelection& selection) {
    switch (selection.format) {
    case png: {
        auto hr = set_option(bag, L"InterlaceOption", boolean(selection.value(interlace)));
        if (SUCCEEDED(hr)) hr = set_option(bag, L"FilterOption", byte(selection.value(pngFilter, WICPngFilterAdaptive)));
        return hr;
    }
    case jpeg: {
        VARIANT factor{};
        factor.vt = VT_R4;
        factor.fltVal = static_cast<float>(std::min(selection.value(quality, 90), 100UL)) / 100.f;
        auto hr = set_option(bag, L"ImageQuality", factor);
        if (SUCCEEDED(hr)) hr = set_option(bag, L"JpegYCrCbSubsampling", byte(selection.value(subsampling)));
        return hr;
    }
    case tiff:
        return set_option(bag, L"TiffCompressionMethod", byte(selection.value(compression, WICTiffCompressionLZW)));
    case bmp:
        return set_option(bag, L"EnableV5Header32bppBGRA", boolean(selection.value(bmpAlpha)));
    }
    return E_INVALIDARG;
}

WICBitmapInterpolationMode resize_filter(ui::SaveInterpolation method, bool enlarging) {
    switch (method) {
    case ui::SaveInterpolation::nearest: return WICBitmapInterpolationModeNearestNeighbor;
    case ui::SaveInterpolation::linear: return WICBitmapInterpolationModeLinear;
    case ui::SaveInterpolation::cubic: return WICBitmapInterpolationModeHighQualityCubic;
    case ui::SaveInterpolation::area: return WICBitmapInterpolationModeFant;
    default: break;
    }
    return enlarging ? WICBitmapInterpolationModeHighQualityCubic : WICBitmapInterpolationModeFant;
}

std::shared_ptr<Image> upscale_for_save(IWICImagingFactory& factory, IWICBitmapSource& source,
                                       SIZE original, SIZE output, ui::SaveInterpolation method) {
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory.CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(&source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                     nullptr, 0.0, WICBitmapPaletteTypeCustom)))
        throw Error{L"확대할 이미지의 픽셀 형식을 변환할 수 없습니다."};
    BYTE* pixels = nullptr;
    auto input = make_image_bitmap(original, true, pixels);
    if (FAILED(converter->CopyPixels(nullptr, original.cx * 4, static_cast<UINT>(input->bytes()), pixels)))
        throw Error{L"확대할 이미지의 픽셀을 읽을 수 없습니다."};

    using Method = ui::SaveInterpolation;
    if (method == Method::fsr) return upscale_fsr_image(input, output);
    const bool art = method == Method::artcnn;
    try {
        return upscale_neural_image(input, art ? Filter::artcnn : Filter::spanv2, output);
    } catch (const Error&) {
        throw;
    } catch (...) {
        throw Error{art ? L"ArtCNN 2배를 실행할 수 없습니다. GPU와 모델 파일을 확인하세요."
                        : L"SPANV2 4배를 실행할 수 없습니다. GPU와 모델 파일을 확인하세요."};
    }
}

HRESULT write_webp(IWICImagingFactory& factory, IWICBitmapSource& source, IStream& stream,
                   UINT width, UINT height, const ui::SaveSelection& selection) {
    if (width > WEBP_MAX_DIMENSION || height > WEBP_MAX_DIMENSION) return WINCODEC_ERR_IMAGESIZEOUTOFRANGE;
    ComPtr<IWICFormatConverter> bgra;
    auto hr = factory.CreateFormatConverter(&bgra);
    if (FAILED(hr) || FAILED(hr = bgra->Initialize(&source, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                                                   nullptr, 0.0, WICBitmapPaletteTypeCustom))) return hr;

    WebPConfig config{};
    if (!WebPConfigInit(&config)) return E_FAIL;
    config.lossless = selection.value(webpLossless) != 0;
    config.quality = config.lossless ? 75.f : static_cast<float>(selection.value(quality, 90));
    config.method = 3;
    config.thread_level = 1;
    config.exact = config.lossless;
    if (!WebPValidateConfig(&config)) return E_INVALIDARG;
    struct Picture {
        WebPPicture picture{};
        ~Picture() { WebPPictureFree(&picture); }
    } encoded;
    auto& picture = encoded.picture;
    if (!WebPPictureInit(&picture)) return E_FAIL;
    picture.width = static_cast<int>(width);
    picture.height = static_cast<int>(height);
    picture.use_argb = config.lossless;
    {
        const UINT stride = width * 4;
        std::vector<BYTE> pixels(static_cast<size_t>(stride) * height);
        if (FAILED(hr = bgra->CopyPixels(nullptr, stride, static_cast<UINT>(pixels.size()), pixels.data()))) return hr;
        if (!WebPPictureImportBGRA(&picture, pixels.data(), static_cast<int>(stride))) return E_OUTOFMEMORY;
    }
    picture.custom_ptr = &stream;
    picture.writer = [](const uint8_t* data, size_t bytes, const WebPPicture* writer) -> int {
        auto& stream = *static_cast<IStream*>(writer->custom_ptr);
        ULONG written = 0;
        return SUCCEEDED(stream.Write(data, static_cast<ULONG>(bytes), &written)) && written == bytes;
    };
    return WebPEncode(&config, &picture) ? S_OK : E_FAIL;
}

std::shared_ptr<Image> rotated_crop(IWICImagingFactory& factory, IWICBitmapSource& source, SIZE original,
                                   SIZE extent, const CaptureCrop& crop) {
    using namespace Gdiplus;
    struct Runtime {
        ULONG_PTR token = 0;
        ~Runtime() { if (token) GdiplusShutdown(token); }
    } runtime;
    const GdiplusStartupInput config;
    constexpr Error failed{L"회전한 캡처 영역을 저장할 수 없습니다."};
    if (GdiplusStartup(&runtime.token, &config, nullptr) != Ok) throw failed;

    const auto angle = crop.halfDegrees * (std::numbers::pi / 360.0);
    const auto transform = ViewTransform::around(std::cos(angle), std::sin(angle), crop.flipX, crop.flipY);
    const auto& box = crop.rect;
    const auto bounds = [&](bool horizontal) {
        double low = 1e9, high = -1e9;
        for (const auto x : {box.left, box.right})
            for (const auto y : {box.top, box.bottom}) {
                const auto px = x - extent.cx / 2.0, py = y - extent.cy / 2.0;
                const auto value = horizontal ? px * transform.m11 + py * transform.m12 + original.cx / 2.0
                                              : px * transform.m21 + py * transform.m22 + original.cy / 2.0;
                low = std::min(low, value);
                high = std::max(high, value);
            }
        const LONG size = horizontal ? original.cx : original.cy;
        const int start = int(std::clamp(std::floor(low) - 3.0, 0.0, double(size)));
        const int end = int(std::clamp(std::ceil(high) + 3.0, 0.0, double(size)));
        return std::pair{start, end - start};
    };
    const auto [left, width] = bounds(true);
    const auto [top, height] = bounds(false);
    BYTE* output = nullptr;
    const SIZE size{box.right - box.left, box.bottom - box.top};
    auto image = make_image_bitmap(size, true, output, true);
    if (!width || !height) return image;
    ComPtr<IWICBitmapClipper> clipped;
    ComPtr<IWICFormatConverter> converter;
    const WICRect area{left, top, width, height};
    if (FAILED(factory.CreateBitmapClipper(&clipped)) || FAILED(clipped->Initialize(&source, &area)) ||
        FAILED(factory.CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(clipped.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                     nullptr, 0.0, WICBitmapPaletteTypeCustom))) throw failed;
    std::vector<BYTE> input(size_t(width) * height * 4);
    if (FAILED(converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(input.size()), input.data()))) throw failed;

    Bitmap src(width, height, width * 4, PixelFormat32bppPARGB, input.data());
    Bitmap dst(size.cx, size.cy, size.cx * 4, PixelFormat32bppPARGB, output);
    Graphics graphics(&dst);
    const auto x = left - original.cx / 2.0, y = top - original.cy / 2.0;
    Matrix matrix(REAL(transform.m11), REAL(transform.m12), REAL(transform.m21), REAL(transform.m22),
                  REAL(extent.cx / 2.0 - box.left + x * transform.m11 + y * transform.m21),
                  REAL(extent.cy / 2.0 - box.top + x * transform.m12 + y * transform.m22));
    graphics.SetCompositingMode(CompositingModeSourceCopy);
    graphics.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    graphics.SetPixelOffsetMode(PixelOffsetModeHalf);
    if (graphics.SetTransform(&matrix) != Ok ||
        graphics.DrawImage(&src, Rect(0, 0, width, height), 0, 0, width, height, UnitPixel) != Ok) throw failed;
    return image;
}
} // namespace

const ui::SaveDialogConfig& image_save_dialog() { return saveConfig; }

SIZE capture_extent(SIZE original, int halfDegrees) noexcept {
    const auto angle = halfDegrees * (std::numbers::pi / 360.0);
    const auto c = std::abs(std::cos(angle)), s = std::abs(std::sin(angle));
    return {static_cast<LONG>(std::ceil(original.cx * c + original.cy * s - 1e-7)),
            static_cast<LONG>(std::ceil(original.cx * s + original.cy * c - 1e-7))};
}

HRESULT Decoder::encode(const fs::path& path, Content* content, IStream* stream, const ui::SaveSelection& selection,
                        const CaptureCrop* crop) {
    const GUID* container = nullptr;
    switch (selection.format) {
    case png: container = &GUID_ContainerFormatPng; break;
    case jpeg: container = &GUID_ContainerFormatJpeg; break;
    case tiff: container = &GUID_ContainerFormatTiff; break;
    case bmp: container = &GUID_ContainerFormatBmp; break;
    case webp: break;
    default: return E_INVALIDARG;
    }
    const auto frame = input_frame(path, content);
    auto hr = S_OK;
    UINT width = frame.width, height = frame.height;
    if (!width || !height || width > 65535 || height > 65535 || uint64_t(width) * height > 120000000)
        return WINCODEC_ERR_IMAGESIZEOUTOFRANGE;

    const auto transform = frame.transform;
    IWICBitmapSource* source = frame.bitmap.Get();
    ComPtr<IWICBitmapFlipRotator> rotator;
    if (transform != WICBitmapTransformRotate0) {
        if (FAILED(hr = factory->CreateBitmapFlipRotator(&rotator)) ||
            FAILED(hr = rotator->Initialize(source, transform))) return hr;
        source = rotator.Get();
        if (transform & 1) std::swap(width, height);
    }
    ComPtr<IWICBitmapClipper> clipper;
    ComPtr<IWICBitmapFlipRotator> reflectedCrop;
    std::shared_ptr<Image> rotated;
    ComPtr<IWICBitmap> rotatedSource;
    if (crop) {
        const SIZE original{static_cast<LONG>(width), static_cast<LONG>(height)};
        const auto extent = capture_extent(original, crop->halfDegrees);
        const auto& box = crop->rect;
        if (IsRectEmpty(&box) || box.left < 0 || box.top < 0 || box.right > extent.cx || box.bottom > extent.cy)
            throw Error{L"원본과 캡처 영역이 일치하지 않습니다."};
        width = static_cast<UINT>(box.right - box.left);
        height = static_cast<UINT>(box.bottom - box.top);
        if (width > 65535 || height > 65535 || uint64_t(width) * height > 120000000 ||
            (selection.format == webp && (width > WEBP_MAX_DIMENSION || height > WEBP_MAX_DIMENSION)))
            return WINCODEC_ERR_IMAGESIZEOUTOFRANGE;
        if (crop->halfDegrees) {
            rotated = rotated_crop(*factory.Get(), *source, original, extent, *crop);
            if (FAILED(hr = WICCreateBitmapFromSection(width, height, GUID_WICPixelFormat32bppPBGRA,
                rotated->pixelSection.value, width * 4, 0, &rotatedSource))) return hr;
            source = rotatedSource.Get();
        } else {
            const WICRect rect{crop->flipX ? original.cx - box.right : box.left,
                               crop->flipY ? original.cy - box.bottom : box.top,
                               static_cast<INT>(width), static_cast<INT>(height)};
            if (FAILED(hr = factory->CreateBitmapClipper(&clipper)) ||
                FAILED(hr = clipper->Initialize(source, &rect))) return hr;
            source = clipper.Get();
            if (crop->flipX || crop->flipY) {
                const auto flip = static_cast<WICBitmapTransformOptions>(
                    (crop->flipX ? WICBitmapTransformFlipHorizontal : 0) |
                    (crop->flipY ? WICBitmapTransformFlipVertical : 0));
                if (FAILED(hr = factory->CreateBitmapFlipRotator(&reflectedCrop)) ||
                    FAILED(hr = reflectedCrop->Initialize(source, flip))) return hr;
                source = reflectedCrop.Get();
            }
        }
    }
    const auto outputSize = ui::scaled_save_size({static_cast<LONG>(width), static_cast<LONG>(height)}, selection.scale);
    const UINT outputWidth = outputSize.cx, outputHeight = outputSize.cy;
    if (!outputWidth || !outputHeight || outputWidth > 65535 || outputHeight > 65535 ||
        uint64_t(outputWidth) * outputHeight > 120000000)
        return WINCODEC_ERR_IMAGESIZEOUTOFRANGE;
    if (selection.format == webp && (outputWidth > WEBP_MAX_DIMENSION || outputHeight > WEBP_MAX_DIMENSION))
        return WINCODEC_ERR_IMAGESIZEOUTOFRANGE;
    ComPtr<IWICBitmapScaler> scaler;
    std::shared_ptr<Image> upscaled;
    ComPtr<IWICBitmap> enhanced;
    if (ui::is_upscale_method(selection.interpolation)) {
        if (selection.scale <= 100)
            throw Error{L"FSR, ArtCNN, SPANV2로 저장하려면 100%보다 큰 배율을 선택하세요."};
        upscaled = upscale_for_save(*factory.Get(), *source, {static_cast<LONG>(width), static_cast<LONG>(height)},
                                    outputSize, selection.interpolation);
        if (FAILED(hr = WICCreateBitmapFromSection(outputWidth, outputHeight, GUID_WICPixelFormat32bppPBGRA,
            upscaled->pixelSection.value, outputWidth * 4, 0, &enhanced))) return hr;
        source = enhanced.Get();
    } else if (outputWidth != width || outputHeight != height) {
        const auto filter = resize_filter(selection.interpolation, outputWidth > width || outputHeight > height);
        if (FAILED(hr = factory->CreateBitmapScaler(&scaler)) ||
            FAILED(hr = scaler->Initialize(source, outputWidth, outputHeight, filter))) return hr;
        source = scaler.Get();
    }
    if (selection.format == webp) return write_webp(*factory.Get(), *source, *stream, outputWidth, outputHeight, selection);
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> output;
    ComPtr<IPropertyBag2> properties;
    if (FAILED(hr = factory->CreateEncoder(*container, nullptr, &encoder)) ||
        FAILED(hr = encoder->Initialize(stream, WICBitmapEncoderNoCache)) ||
        FAILED(hr = encoder->CreateNewFrame(&output, &properties)) || !properties)
        return FAILED(hr) ? hr : E_UNEXPECTED;
    if (FAILED(hr = configure(*properties.Get(), selection)) ||
        FAILED(hr = output->Initialize(properties.Get())) ||
        FAILED(hr = output->SetSize(outputWidth, outputHeight))) return hr;
    double dpiX = 0, dpiY = 0;
    if (SUCCEEDED(frame.bitmap->GetResolution(&dpiX, &dpiY)) && dpiX > 0 && dpiY > 0) {
        if (transform & 1) std::swap(dpiX, dpiY);
        output->SetResolution(dpiX, dpiY);
    }

    const bool alpha = selection.format == png || selection.format == tiff ||
                       (selection.format == bmp && selection.value(bmpAlpha));
    WICPixelFormatGUID original{};
    if (FAILED(hr = source->GetPixelFormat(&original))) return hr;
    auto pixelFormat = alpha ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat24bppBGR;
    if (selection.format == png && (original == GUID_WICPixelFormat48bppRGB ||
        original == GUID_WICPixelFormat64bppRGBA || original == GUID_WICPixelFormat64bppPRGBA))
        pixelFormat = original == GUID_WICPixelFormat48bppRGB ? original : GUID_WICPixelFormat64bppRGBA;
    if (FAILED(hr = output->SetPixelFormat(&pixelFormat))) return hr;
    ComPtr<IWICFormatConverter> converter;
    if (pixelFormat != original) {
        if (FAILED(hr = factory->CreateFormatConverter(&converter)) ||
            FAILED(hr = converter->Initialize(source, pixelFormat, WICBitmapDitherTypeNone, nullptr, 0.0,
                                               WICBitmapPaletteTypeCustom))) return hr;
        source = converter.Get();
    }
    if (FAILED(hr = output->WriteSource(source, nullptr)) || FAILED(hr = output->Commit())) return hr;
    return encoder->Commit();
}

void save_image(const ImageSaveSource& source, const ui::SaveSelection& selection) {
    const Apartment apartment;
    if (FAILED(apartment.status)) throw Error{L"Windows 이미지 인코더를 시작할 수 없습니다."};
    Content content;
    const bool archived = source.selection.gallery || is_archive(source.path);
    if (source.selection.gallery) content = source.selection.gallery->read(source.entryIndex);
    else if (archived) {
        ArchiveJob job;
        Archive archive;
        const auto items = archive.open(job, source.path);
        if (items.empty()) throw Error{L"압축 파일에 지원되는 이미지가 없습니다."};
        if (source.entry.empty()) content = archive.read(items[select_page(items, source.selection)].index);
        else {
            const auto found = std::find_if(items.begin(), items.end(), [&](const Item& item) {
                return item.index == source.entryIndex && item.name == source.entry;
            });
            if (found == items.end()) throw Error{L"압축 파일에서 표시한 이미지를 찾을 수 없습니다."};
            content = archive.read(found->index);
        }
    }
    struct Input {
        const ImageSaveSource& source;
        const ui::SaveSelection& selection;
        Content* content;
    } input{source, selection, archived ? &content : nullptr};
    const auto result = ui::write_save_file(selection, [](IStream* stream, void* context) {
        auto& data = *static_cast<Input*>(context);
        Decoder decoder;
        return decoder.encode(data.source.path, data.content, stream, data.selection,
                              data.source.crop ? &*data.source.crop : nullptr);
    }, &input);
    if (result == WINCODEC_ERR_IMAGESIZEOUTOFRANGE)
        throw Error{L"허용 해상도를 초과했습니다. 최대 1억 2천만 픽셀, WebP는 한 변에 최대 16,383픽셀입니다."};
    if (FAILED(result)) throw Error{L"이미지를 저장할 수 없습니다. 저장 위치, 파일 권한 또는 포맷 옵션을 확인하세요."};
}
} // namespace imageview
