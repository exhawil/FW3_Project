#include "image.hpp"
#include <webp/decode.h>
#include <webp/demux.h>
#include <cstring>

namespace imageview {
namespace {
using Microsoft::WRL::ComPtr;

struct MappedView {
    const void* data = nullptr;
    ~MappedView() { if (data) UnmapViewOfFile(data); }
};

constexpr Error webpError{L"WebP 이미지를 읽을 수 없습니다."};

bool decode_scaled(const WebPData& data, SIZE size, UINT stride, size_t capacity, BYTE* pixels) {
    WebPDecoderConfig config{};
    if (!WebPInitDecoderConfig(&config)) return false;
    config.options.use_scaling = 1;
    config.options.scaled_width = size.cx;
    config.options.scaled_height = size.cy;
    config.output.colorspace = MODE_BGRA;
    config.output.is_external_memory = 1;
    config.output.u.RGBA = {pixels, static_cast<int>(stride), capacity};
    const bool decoded = WebPDecode(data.bytes, data.size, &config) == VP8_STATUS_OK;
    WebPFreeDecBuffer(&config.output);
    return decoded;
}
}

Decoder::Frame Decoder::webp_frame(const fs::path& path, Content* content, bool metadataOnly, SIZE bounds, bool preview) {
    FileHandle mapping;
    MappedView view;
    WebPData data{};
    if (content) data = {content->bytes.get(), content->size};
    else {
        FileHandle file(CreateFileW(long_path(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        LARGE_INTEGER size{};
        if (!file || !GetFileSizeEx(file.value, &size) || size.QuadPart < 12 || size.QuadPart > MAXDWORD) throw webpError;
        mapping.reset(CreateFileMappingW(file.value, nullptr, PAGE_READONLY, 0, 0, nullptr));
        if (!mapping) throw webpError;
        view.data = MapViewOfFile(mapping.value, FILE_MAP_READ, 0, 0, 0);
        if (!view.data) throw webpError;
        data = {static_cast<const uint8_t*>(view.data), static_cast<size_t>(size.QuadPart)};
    }

    Frame result;
    const std::unique_ptr<WebPDemuxer, decltype(&WebPDemuxDelete)> demux(WebPDemux(&data), WebPDemuxDelete);
    if (!demux) throw webpError;
    result.width = WebPDemuxGetI(demux.get(), WEBP_FF_CANVAS_WIDTH);
    result.height = WebPDemuxGetI(demux.get(), WEBP_FF_CANVAS_HEIGHT);
    result.frames = WebPDemuxGetI(demux.get(), WEBP_FF_FRAME_COUNT);
    const bool animated = (WebPDemuxGetI(demux.get(), WEBP_FF_FORMAT_FLAGS) & ANIMATION_FLAG) != 0;
    if (!result.width || !result.height || !result.frames) throw webpError;
    if (metadataOnly) return result;

    const auto area = uint64_t(result.width) * result.height;
    const bool viewing = bounds.cx > 0 && bounds.cy > 0;
    if (!viewing && area > 120000000) throw webpError; // Full-resolution export buffer.
    const bool scaled = viewing && area > 12000000;
    const auto size = scaled ? display_size(result.width, result.height, bounds, preview) :
        SIZE{static_cast<LONG>(result.width), static_cast<LONG>(result.height)};
    initialize();
    ComPtr<IWICBitmap> bitmap;
    if (FAILED(factory->CreateBitmap(size.cx, size.cy, GUID_WICPixelFormat32bppBGRA,
                                     WICBitmapCacheOnLoad, &bitmap))) throw webpError;
    const WICRect rect{0, 0, size.cx, size.cy};
    ComPtr<IWICBitmapLock> lock;
    UINT stride = 0, capacity = 0;
    BYTE* pixels = nullptr;
    if (FAILED(bitmap->Lock(&rect, WICBitmapLockWrite, &lock)) ||
        FAILED(lock->GetStride(&stride)) || FAILED(lock->GetDataPointer(&capacity, &pixels))) throw webpError;

    if (scaled && animated) {
        WebPIterator first{};
        if (!WebPDemuxGetFrame(demux.get(), 1, &first)) throw webpError;
        const auto left = uint64_t(first.x_offset) * size.cx / result.width;
        const auto top = uint64_t(first.y_offset) * size.cy / result.height;
        const auto right = (uint64_t(first.x_offset + first.width) * size.cx + result.width - 1) / result.width;
        const auto bottom = (uint64_t(first.y_offset + first.height) * size.cy + result.height - 1) / result.height;
        const auto offset = static_cast<size_t>(top) * stride + static_cast<size_t>(left) * 4;
        std::memset(pixels, 0, capacity);
        const bool decoded = decode_scaled(first.fragment, {static_cast<LONG>(right - left),
            static_cast<LONG>(bottom - top)}, stride, capacity - offset, pixels + offset);
        WebPDemuxReleaseIterator(&first);
        if (!decoded) throw webpError;
    } else if (scaled) {
        if (!decode_scaled(data, size, stride, capacity, pixels)) throw webpError;
    } else if (animated) {
        WebPAnimDecoderOptions options{};
        if (!WebPAnimDecoderOptionsInit(&options)) throw webpError;
        options.color_mode = MODE_BGRA;
        const std::unique_ptr<WebPAnimDecoder, decltype(&WebPAnimDecoderDelete)> decoder(
            WebPAnimDecoderNew(&data, &options), WebPAnimDecoderDelete);
        uint8_t* first = nullptr;
        int timestamp = 0;
        if (!decoder || !WebPAnimDecoderGetNext(decoder.get(), &first, &timestamp)) throw webpError;
        const size_t rowBytes = static_cast<size_t>(result.width) * 4;
        for (size_t row = 0; row < result.height; ++row)
            std::memcpy(pixels + row * stride, first + row * rowBytes, rowBytes);
    } else if (!WebPDecodeBGRAInto(data.bytes, data.size, pixels, capacity, static_cast<int>(stride))) throw webpError;
    lock.Reset();
    result.bitmap = std::move(bitmap);
    return result;
}
}
