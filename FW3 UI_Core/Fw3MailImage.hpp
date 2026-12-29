#pragma once

#include "Fw3PreviewWire.hpp"
#include <windows.h>
#include <richedit.h>
#include <richole.h>
#include <ole2.h>
#include <shlobj.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>

namespace fw3::mailimage {
using preview_wire::ImageHeader;
inline constexpr unsigned maxImageSide = preview_wire::maxSide;
struct Bitmap {
    std::string dib;
    unsigned width{}, height{};
    unsigned sourceWidth{}, sourceHeight{};
};

class DibData final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,IDataObject> {
public:
    explicit DibData(std::string_view bytes) : bytes_(bytes) {}
    static FORMATETC format() { return {CF_DIB,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL}; }
    STDMETHODIMP QueryGetData(FORMATETC* requested) override {
        return requested && requested->cfFormat == CF_DIB && requested->dwAspect == DVASPECT_CONTENT &&
            (requested->tymed & TYMED_HGLOBAL) ? S_OK : DV_E_FORMATETC;
    }
    STDMETHODIMP GetData(FORMATETC* requested,STGMEDIUM* output) override {
        if (!output) return E_POINTER;
        if (FAILED(QueryGetData(requested))) return DV_E_FORMATETC;
        const auto memory = GlobalAlloc(GMEM_MOVEABLE,bytes_.size());
        if (!memory) return E_OUTOFMEMORY;
        if (const auto ptr = GlobalLock(memory)) {
            std::memcpy(ptr,bytes_.data(),bytes_.size());
            GlobalUnlock(memory);
            output->tymed = TYMED_HGLOBAL;
            output->hGlobal = memory;
            output->pUnkForRelease = nullptr;
            return S_OK;
        }
        GlobalFree(memory);
        return E_OUTOFMEMORY;
    }
    STDMETHODIMP GetDataHere(FORMATETC*,STGMEDIUM*) override { return E_NOTIMPL; }
    STDMETHODIMP GetCanonicalFormatEtc(FORMATETC*,FORMATETC* result) override {
        if (result) result->ptd = nullptr;
        return E_NOTIMPL;
    }
    STDMETHODIMP SetData(FORMATETC*,STGMEDIUM*,BOOL) override { return E_NOTIMPL; }
    STDMETHODIMP EnumFormatEtc(DWORD direction,IEnumFORMATETC** enumerator) override {
        if (direction != DATADIR_GET) return E_NOTIMPL;
        const auto entry = format();
        return SHCreateStdEnumFmtEtc(1,&entry,enumerator);
    }
    STDMETHODIMP DAdvise(FORMATETC*,DWORD,IAdviseSink*,DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
    STDMETHODIMP DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    STDMETHODIMP EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }
private:
    std::string_view bytes_;
};

inline BITMAPINFOHEADER dib_header(unsigned width,unsigned height) {
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(info);
    info.biWidth = static_cast<LONG>(width);
    info.biHeight = static_cast<LONG>(height);
    info.biPlanes = 1;
    info.biBitCount = 24;
    info.biSizeImage = ((width * 3 + 3) & ~3u) * height;
    return info;
}

// Input is top down, CF_DIB is bottom up. Convert a block of rows at a time.
template<class Read>
Bitmap decode_rows(const ImageHeader& header, Read read) {
    if (!preview_wire::valid_header(header)) return {};
    const auto info = dib_header(header.width,header.height);
    const auto stride = info.biSizeImage / header.height;
    std::string dib(sizeof(info) + info.biSizeImage,'\0');
    std::memcpy(dib.data(),&info,sizeof(info));
    const size_t rowBytes = header.width * 4;
    BYTE buffer[65536];
    const auto blockRows = sizeof(buffer) / rowBytes;
    size_t next = 0;
    const BYTE* source{};
    for (size_t y = 0; y < header.height; ++y) {
        if (y == next) {
            next = std::min<size_t>(y + blockRows,header.height);
            if (!read(buffer,(next-y) * rowBytes)) return {};
            source = buffer;
        } else source += rowBytes;
        auto* dest = reinterpret_cast<BYTE*>(dib.data() + sizeof(info)) + (header.height - y - 1) * stride;
        for (size_t x = 0; x < header.width; ++x) {
            const unsigned white = header.alpha ? 255 - source[x * 4 + 3] : 0;
            for (size_t c = 0; c < 3; ++c)
                dest[x * 3 + c] = static_cast<BYTE>(std::min(255u,source[x * 4 + c] + white));
        }
    }
    return {std::move(dib),header.width,header.height};
}

inline Bitmap decode_file(const wchar_t* path,unsigned bounds) {
    bounds = std::min(bounds,maxImageSide);
    if (!bounds) return {};
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    UINT width{},height{};
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory2,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromFilename(path,nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder)) ||
        FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&width,&height)) || !width || !height) return {};
    ComPtr<IWICBitmapScaler> scaler;
    IWICBitmapSource* source = frame.Get();
    const auto frameWidth = width, frameHeight = height;
    const auto longest = std::max(width,height);
    if (longest > bounds) {
        width = static_cast<UINT>(std::max<std::uint64_t>(1,std::uint64_t(width) * bounds / longest));
        height = static_cast<UINT>(std::max<std::uint64_t>(1,std::uint64_t(height) * bounds / longest));
        if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(source,width,height,WICBitmapInterpolationModeFant))) return {};
        source = scaler.Get();
    }
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(source,GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,
                                     WICBitmapPaletteTypeCustom))) return {};
    const UINT stride = width * 4;
    const ImageHeader header{preview_wire::imageMagic,width,height,1};
    WICRect rows{0,0,static_cast<INT>(width),0};
    auto result = decode_rows(header,[&](BYTE* buffer,size_t count) {
        rows.Height = static_cast<INT>(count / stride);
        if (FAILED(converter->CopyPixels(&rows,stride,static_cast<UINT>(count),buffer))) return false;
        rows.Y += rows.Height;
        return true;
    });
    result.sourceWidth = frameWidth;
    result.sourceHeight = frameHeight;
    return result;
}

inline std::string resize_dib(std::string_view dibBytes,unsigned inputWidth,unsigned inputHeight,unsigned width,unsigned height) {
    if (width == inputWidth && height == inputHeight) return {};
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmap> source;
    ComPtr<IWICBitmapScaler> scaler;
    const auto input = dib_header(inputWidth,inputHeight);
    const auto target = dib_header(width,height);
    // Both DIBs are bottom-up, so WIC can filter the stored rows in order.
    auto* pixels = reinterpret_cast<BYTE*>(const_cast<char*>(dibBytes.data() + sizeof(input)));
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory2,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateBitmapFromMemory(inputWidth,inputHeight,GUID_WICPixelFormat24bppBGR,
            input.biSizeImage / inputHeight,input.biSizeImage,pixels,&source)) ||
        FAILED(factory->CreateBitmapScaler(&scaler)) ||
        FAILED(scaler->Initialize(source.Get(),width,height,WICBitmapInterpolationModeHighQualityCubic))) return {};
    // Give OLE a bitmap that already matches the on-screen size.
    std::string dib(sizeof(target) + target.biSizeImage,'\0');
    std::memcpy(dib.data(),&target,sizeof(target));
    if (FAILED(scaler->CopyPixels(nullptr,target.biSizeImage / height,target.biSizeImage,
        reinterpret_cast<BYTE*>(dib.data() + sizeof(target))))) return {};
    return dib;
}

inline bool insert(HWND body,std::string_view dib,unsigned inputWidth,unsigned inputHeight,int width,UINT dpi,DWORD tag = 0,
                   int height = 0,bool keepSourceRaster = false) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IRichEditOle> edit;
    ComPtr<IOleClientSite> site;
    ComPtr<ILockBytes> memory;
    ComPtr<IStorage> storage;
    ComPtr<IOleObject> object;
    const int limit = static_cast<int>(maxImageSide);
    // An explicitly sized compose object can exceed the preview raster budget.
    const int longestSide = keepSourceRaster ? limit : std::max({limit,width,height});
    const int fittedWidth = height ? std::max(1,MulDiv(width,limit,longestSide)) :
        std::clamp(std::min(width,MulDiv(inputWidth,dpi,96)),1,limit);
    const int fittedHeight = height ? std::max(1,MulDiv(height,limit,longestSide)) :
        std::max(1,MulDiv(fittedWidth,inputHeight,inputWidth));
    const bool expandsRaster = static_cast<size_t>(fittedWidth)*fittedHeight > static_cast<size_t>(inputWidth)*inputHeight;
    const auto resized = keepSourceRaster && expandsRaster ? std::string{} :
        resize_dib(dib,inputWidth,inputHeight,fittedWidth,fittedHeight);
    const auto data = Microsoft::WRL::Make<DibData>(resized.empty() ? dib : resized);
    auto format = DibData::format();
    if (!data || !SendMessageW(body,EM_GETOLEINTERFACE,0,reinterpret_cast<LPARAM>(edit.GetAddressOf())) ||
        !edit || FAILED(edit->GetClientSite(site.GetAddressOf())) ||
        FAILED(CreateILockBytesOnHGlobal(nullptr,TRUE,memory.GetAddressOf())) ||
        FAILED(StgCreateDocfileOnILockBytes(memory.Get(),STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE,
            0,storage.GetAddressOf())) ||
        FAILED(OleCreateStaticFromData(data.Get(),__uuidof(IOleObject),OLERENDER_FORMAT,&format,site.Get(),storage.Get(),
              reinterpret_cast<void**>(object.GetAddressOf())))) return false;
    REOBJECT placement{sizeof(placement)};
    placement.cp = REO_CP_SELECTION;
    placement.dwUser = tag;
    if (FAILED(object->GetUserClassID(&placement.clsid))) return false;
    placement.poleobj = object.Get();
    placement.polesite = site.Get();
    placement.pstg = storage.Get();
    placement.dvaspect = DVASPECT_CONTENT;
    placement.sizel.cx = MulDiv(fittedWidth,2540,dpi);
    placement.sizel.cy = MulDiv(fittedHeight,2540,dpi);
    return SUCCEEDED(edit->InsertObject(&placement));
}

}
