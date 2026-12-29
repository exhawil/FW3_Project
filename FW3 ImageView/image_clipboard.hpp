#pragma once
#include "image.hpp"
#include <cstring>
#include <limits>

namespace imageview {
namespace copy_pixels {
using Microsoft::WRL::ComPtr;
struct Block {
    HGLOBAL memory{};
    ~Block(){if(memory)GlobalFree(memory);}
    bool publish(UINT format){
        if(!format || !memory || !SetClipboardData(format,memory))return false;
        memory=nullptr;
        return true;
    }
};
struct Prepared {
    Block dib, png;
    Prepared() = default;
    Prepared(const Prepared&) = delete;
    Prepared& operator=(const Prepared&) = delete;

    bool publish(HWND hwnd, DWORD sequence) {
        if (!dib.memory || !OpenClipboard(hwnd)) return false;
        bool ok = false;
        // A newer copy from another application wins while the encoder was busy.
        if (GetClipboardSequenceNumber() == sequence && EmptyClipboard()) {
            ok = png.publish(RegisterClipboardFormatW(L"PNG"));
            ok = dib.publish(CF_DIBV5) || ok;
        }
        CloseClipboard();
        return ok;
    }
};

inline bool prepare(Prepared& output, const Image& image, const std::atomic<bool>& stop) {
    auto& dib = output.dib;
    auto& png = output.png;
    BITMAP bm{};
    if(!GetObjectW(image.bitmap,sizeof(bm),&bm)||!bm.bmBits||image.bytes()>MAXDWORD-sizeof(BITMAPV5HEADER))return false;
    dib.memory = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPV5HEADER) + image.bytes());
    auto h=static_cast<BITMAPV5HEADER*>(GlobalLock(dib.memory));
    if(!h)return false;
    *h = {};
    h->bV5Size=sizeof(*h);h->bV5Width=image.width;h->bV5Height=-image.height;
    h->bV5Planes=1;h->bV5BitCount=32;h->bV5Compression=BI_BITFIELDS;
    h->bV5CSType=LCS_sRGB;h->bV5SizeImage=DWORD(image.bytes());
    h->bV5RedMask=0xff0000;h->bV5GreenMask=0xff00;h->bV5BlueMask=0xff;h->bV5AlphaMask=0xff000000;
    auto data=reinterpret_cast<BYTE*>(h+1);
    const auto src = static_cast<const DWORD*>(bm.bmBits);
    const auto dst = reinterpret_cast<DWORD*>(data);
    const auto pixels = image.bytes() / sizeof(DWORD);
    if (!image.alpha) {
        for (size_t i = 0; i < pixels; ++i) dst[i] = src[i] | 0xff000000u;
    } else {
        for (size_t i = 0; i < pixels; ++i) {
            const DWORD pixel = src[i];
            dst[i] = pixel;
            const auto alpha = pixel >> 24;
            if (!alpha || alpha == 255) continue;
            auto c = data + i * 4;
            for (int n = 0; n < 3; ++n) c[n] = BYTE(std::min<DWORD>(255, (c[n] * 255 + alpha / 2) / alpha));
        }
    }
    // Write short bands so closing the window can interrupt a large PNG.
    const auto encode = [&](IWICBitmapFrameEncode& frame) {
        const auto stride = static_cast<UINT>(image.width) * 4;
        for (int y = 0; y < image.height; y += 64) {
            const auto rows = static_cast<UINT>(std::min(64, image.height - y));
            if (stop || FAILED(frame.WritePixels(rows, stride, rows * stride, data + size_t(y) * stride)))
                return false;
        }
        return true;
    };
    // Offer a PNG as well for applications which ignore DIB alpha.
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IStream> stream;
    WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;
    if(!stop && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) &&
       SUCCEEDED(CreateStreamOnHGlobal(nullptr,TRUE,&stream)) &&
       SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder)) &&
       SUCCEEDED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache)) &&
       SUCCEEDED(encoder->CreateNewFrame(&frame,nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
       SUCCEEDED(frame->SetSize(image.width,image.height)) && SUCCEEDED(frame->SetPixelFormat(&format)) &&
       format==GUID_WICPixelFormat32bppBGRA &&
       encode(*frame.Get()) &&
       !stop && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit())){
        STATSTG stat{};HGLOBAL storage{};
        if(SUCCEEDED(stream->Stat(&stat,STATFLAG_NONAME))&&SUCCEEDED(GetHGlobalFromStream(stream.Get(),&storage))){
            if(auto bytes=GlobalLock(storage)){
                png.memory=GlobalAlloc(GMEM_MOVEABLE,stat.cbSize.QuadPart);
                if(auto pngBytes=GlobalLock(png.memory)){
                    std::memcpy(pngBytes,bytes,stat.cbSize.QuadPart);GlobalUnlock(png.memory);
                }else if(png.memory){GlobalFree(png.memory);png.memory=nullptr;}
                GlobalUnlock(storage);
            }
        }
    }
    GlobalUnlock(dib.memory);
    return !stop;
}
}
}
