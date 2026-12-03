#pragma once
#include "archive.hpp"
#include <atomic>
#include <wincodec.h>
#include <wrl/client.h>

namespace fw3::ui { struct SaveSelection; }

namespace imageview {
struct CaptureCrop;
struct Image {
    HBITMAP bitmap = nullptr;
    FileHandle pixelSection;
    int width = 0, height = 0;
    UINT sourceWidth = 0, sourceHeight = 0;
    bool alpha = false;
    bool preview = false;
    Image() = default;
    ~Image() { if (bitmap) DeleteObject(bitmap); }
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;
    size_t bytes() const { return static_cast<size_t>(width) * height * 4; }
};

struct Dimensions { UINT width, height, frames; };
std::shared_ptr<Image> make_image_bitmap(SIZE size, bool alpha, BYTE*& pixels, bool shareWithEncoder = false);

struct DecodeOptions {
    bool preview = false;
    const std::atomic<uint64_t>* latestSerial = nullptr;
    uint64_t serial = 0;
    bool thumbnail = false;

    bool superseded() const {
        return latestSerial && latestSerial->load(std::memory_order_relaxed) != serial;
    }
};

class Decoder {
    struct Frame {
        Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
        Microsoft::WRL::ComPtr<IWICBitmapSource> bitmap;
        UINT width = 0, height = 0, frames = 1;
        GUID format{};
        WICBitmapTransformOptions transform = WICBitmapTransformRotate0;
    };
    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    void initialize();
    Microsoft::WRL::ComPtr<IWICBitmapDecoder> open(const fs::path& path, Content* content);
    static SIZE display_size(UINT width, UINT height, SIZE bounds, bool preview);
    Frame input_frame(const fs::path& path, Content* content, bool metadataOnly = false,
                      SIZE bounds = {}, bool preview = false);
    Frame webp_frame(const fs::path& path, Content* content, bool metadataOnly, SIZE bounds, bool preview);
public:
    Dimensions info(const fs::path& path, Content* content);
    std::shared_ptr<Image> read(const fs::path& path, Content* content, SIZE bounds, DecodeOptions options = {});
    HRESULT encode(const fs::path& path, Content* content, IStream* stream,
                   const fw3::ui::SaveSelection& selection, const CaptureCrop* crop = nullptr);
};
}
