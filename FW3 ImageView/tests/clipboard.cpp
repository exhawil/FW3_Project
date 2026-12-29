#include "../image_clipboard.hpp"
#include <algorithm>
#include <array>
#include <cstdio>

using namespace imageview;
using Microsoft::WRL::ComPtr;

// Exercise band boundaries and both encodings without touching the system clipboard.
static bool verify(bool transparent) {
    constexpr int width = 3, height = 129;
    Image source;
    source.width = width;
    source.height = height;
    source.alpha = transparent;
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    void* bits{};
    source.bitmap = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!source.bitmap || !bits) return false;
    std::array<DWORD, width * height> expected{};
    for (int row = 0; row < height; ++row) {
        auto* line = static_cast<DWORD*>(bits) + row * width;
        line[0] = transparent ? 0x80402010 : 0x00402010;
        line[1] = 0;
        line[2] = 0xff000000 | row;
        expected[row * width] = transparent ? 0x80804020 : 0xff402010;
        expected[row * width + 1] = transparent ? 0 : 0xff000000;
        expected[row * width + 2] = line[2];
    }
    std::atomic<bool> stop{false};
    copy_pixels::Prepared result;
    if (!copy_pixels::prepare(result, source, stop) || !result.png.memory || !result.dib.memory) return false;
    const auto header = static_cast<const BITMAPV5HEADER*>(GlobalLock(result.dib.memory));
    if (!header) return false;
    const bool valid = header->bV5Height == -height && header->bV5Width == width &&
        header->bV5SizeImage == sizeof(expected) && !std::memcmp(header + 1, expected.data(), sizeof(expected));
    GlobalUnlock(result.dib.memory);
    ComPtr<IStream> stream;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapSource> bgra;
    std::array<DWORD, width * height> pixels{};
    if (!valid || FAILED(CreateStreamOnHGlobal(result.png.memory, FALSE, &stream)) ||
        FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) ||
        FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppBGRA, frame.Get(), &bgra)) ||
        FAILED(bgra->CopyPixels(nullptr, width * 4, sizeof(pixels), reinterpret_cast<BYTE*>(pixels.data()))) ||
        pixels != expected) return false;
    stop = true;
    copy_pixels::Prepared canceled;
    return !copy_pixels::prepare(canceled, source, stop) && !canceled.png.memory;
}

int main() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 2;
    const bool ok = verify(true) && verify(false);
    CoUninitialize();
    if (ok) std::puts("PNG and DIBV5 round-trip, alpha, orientation, 64-row bands and cancellation passed.");
    return ok ? 0 : 1;
}
