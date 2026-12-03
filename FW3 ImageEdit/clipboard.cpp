#include "clipboard.hpp"
#include "codec.hpp"
#include "document.hpp"
#include <cstring>
#include <exception>
#include <stdexcept>
#include <utility>

namespace edit {
namespace {
struct Clipboard {
    explicit Clipboard(HWND owner) {
        if(!OpenClipboard(owner)) throw std::runtime_error("The clipboard is busy");
    }
    ~Clipboard() {CloseClipboard();}
};
struct Lock {
    HGLOBAL memory{};
    BYTE* data{};
    explicit Lock(HGLOBAL value):memory(value),data(static_cast<BYTE*>(GlobalLock(value))){}
    ~Lock() {if(data) GlobalUnlock(memory);}
};
struct ClipboardBuffer {
    HGLOBAL memory{};
    explicit ClipboardBuffer(size_t bytes):memory(bytes?GlobalAlloc(GMEM_MOVEABLE,bytes):nullptr) {}
    ~ClipboardBuffer(){if(memory) GlobalFree(memory);}
};

bool publish_buffer(UINT format,HGLOBAL& memory) {
    if(!memory||!SetClipboardData(format,memory)) return false;
    memory=nullptr;
    return true;
}

UINT origin_format() {
    static const UINT format=RegisterClipboardFormatW(L"FW3.ImageEdit.SelectionOrigin.v1");
    return format;
}
}

bool clipboard_has_origin() {
    const UINT format=origin_format();
    return format&&IsClipboardFormatAvailable(format)&&IsClipboardFormatAvailable(CF_DIBV5);
}

ClipboardVersion clipboard_version() {
    return {GetClipboardSequenceNumber(),GetClipboardOwner()};
}

ClipboardPayload::ClipboardPayload(const PixelExtraction& pixels) {
    const auto bounds=pixels.bounds();
    const auto width=bounds.right-bounds.left,height=bounds.bottom-bounds.top;
    const auto bytes=size_t(width)*height*sizeof(Pixel);
    ClipboardBuffer bitmap(sizeof(BITMAPV5HEADER)+bytes);
    BITMAPV5HEADER header{};
    header.bV5Size=sizeof(header);header.bV5Width=width;header.bV5Height=-height;
    header.bV5Planes=1;header.bV5BitCount=32;header.bV5Compression=BI_BITFIELDS;
    header.bV5SizeImage=DWORD(bytes);header.bV5CSType=LCS_sRGB;
    header.bV5RedMask=0xff0000;header.bV5GreenMask=0xff00;header.bV5BlueMask=0xff;header.bV5AlphaMask=0xff000000;
    {
        if(!bitmap.memory) throw std::bad_alloc();
        const Lock output(bitmap.memory);
        if(!output.data) throw std::bad_alloc();
        std::memcpy(output.data,&header,sizeof(header));
        pixels.write(reinterpret_cast<Pixel*>(output.data+sizeof(header)));
    }
    const UINT format=origin_format();
    ClipboardBuffer origin(format?sizeof(bounds):0);
    if(origin.memory) {
        const Lock output(origin.memory);
        if(output.data) {
            std::memcpy(output.data,&bounds,sizeof(bounds));
            origin_=std::exchange(origin.memory,nullptr);
        }
    }
    bitmap_=std::exchange(bitmap.memory,nullptr);
}

ClipboardPayload::~ClipboardPayload() {
    if(bitmap_) GlobalFree(bitmap_);
    if(origin_) GlobalFree(origin_);
}

std::optional<ClipboardVersion> ClipboardPayload::publish(HWND owner,ClipboardVersion requested) {
    {
        Clipboard clipboard(owner);
        if(clipboard_version()!=requested) return std::nullopt;
        if(!bitmap_||!EmptyClipboard()||!publish_buffer(CF_DIBV5,bitmap_))
            throw std::runtime_error("Copy image");
        if(origin_) publish_buffer(origin_format(),origin_);
    }
    return clipboard_version();
}

static std::shared_ptr<Image> read_dib(HGLOBAL handle) {
    const Lock input(handle);
    const auto size=GlobalSize(handle);
    BITMAPINFOHEADER header{};
    if(!input.data||size<sizeof(header)) throw std::runtime_error("Invalid clipboard image");
    std::memcpy(&header,input.data,sizeof(header));
    if(header.biSize<sizeof(header)||header.biSize>size||header.biHeight==LONG_MIN||
       !size_valid(header.biWidth,abs(header.biHeight))||header.biPlanes!=1||
       (header.biBitCount!=24&&header.biBitCount!=32)||
       (header.biCompression!=BI_RGB&&header.biCompression!=BI_BITFIELDS))
        throw std::runtime_error("Unsupported clipboard bitmap");
    size_t offset=header.biSize+size_t(header.biClrUsed)*sizeof(RGBQUAD);
    bool alpha=false;
    if(header.biCompression==BI_BITFIELDS) {
        const auto maskOffset=sizeof(BITMAPINFOHEADER);
        if(size<maskOffset+3*sizeof(DWORD)||header.biBitCount!=32) throw std::runtime_error("Unsupported clipboard masks");
        DWORD masks[4]{};
        std::memcpy(masks,input.data+maskOffset,header.biSize>=56?4*sizeof(DWORD):3*sizeof(DWORD));
        if(masks[0]!=0xff0000||masks[1]!=0xff00||masks[2]!=0xff) throw std::runtime_error("Unsupported clipboard masks");
        alpha=masks[3]==0xff000000;
        if(header.biSize==sizeof(header)) offset+=3*sizeof(DWORD);
    }
    const int w=header.biWidth,h=abs(header.biHeight),channels=header.biBitCount/8;
    const size_t stride=(size_t(w)*channels+3)&~size_t(3);
    if(offset>size||stride*h>size-offset) throw std::runtime_error("Truncated clipboard bitmap");
    auto image=allocate(w,h);
    for(int y=0;y<h;++y) {
        const auto source=input.data+offset+stride*(header.biHeight<0?y:h-1-y);
        auto output=image->row(y);
        if(alpha) {
            std::memcpy(output,source,size_t(w)*sizeof(Pixel));
            continue;
        }
        for(int x=0;x<w;++x) {
            const auto p=source+x*channels;
            output[x]=Pixel(p[0])|(Pixel(p[1])<<8)|(Pixel(p[2])<<16)|0xff000000u;
        }
    }
    return image;
}

static ClipboardImage read_positioned_bitmap() {
    const UINT format=origin_format();
    const auto metadata=format?GetClipboardData(format):nullptr;
    if(!metadata||GlobalSize(metadata)<sizeof(RECT)) return {};
    RECT area{};
    {
        const Lock input(metadata);
        if(!input.data) return {};
        std::memcpy(&area,input.data,sizeof(area));
    }
    if(area.left<0||area.top<0||area.right>maxSide||area.bottom>maxSide||IsRectEmpty(&area)) return {};
    const auto dib=GetClipboardData(CF_DIBV5);
    if(!dib) return {};
    auto image=read_dib(dib);
    if(image->width!=area.right-area.left||image->height!=area.bottom-area.top) return {};
    return {std::move(image),{area.left,area.top}};
}

static std::shared_ptr<Image> read_bitmaps(std::exception_ptr failure={}) {
    for(const UINT format:{CF_DIBV5,CF_DIB}) {
        const auto handle=GetClipboardData(format);
        if(!handle) continue;
        try {
            return read_dib(handle);
        } catch(const std::bad_alloc&) {
            throw;
        } catch(const std::exception&) {
            if(!failure) failure=std::current_exception();
        }
    }
    if(failure) std::rethrow_exception(failure);
    return {};
}

ClipboardImage read_clipboard(ClipboardVersion requested,bool atOrigin) {
    std::unique_ptr<BYTE[]> encoded;
    UINT encodedSize=0;
    ClipboardVersion snapshot;
    {
        const Clipboard clipboard(nullptr);
        if(clipboard_version()!=requested) return {.changed=true};
        if(atOrigin) return read_positioned_bitmap();
        static const UINT png=RegisterClipboardFormatW(L"PNG");
        const auto handle=png?GetClipboardData(png):nullptr;
        if(!handle) return {read_bitmaps()};
        {
            const Lock input(handle);
            const auto size=GlobalSize(handle);
            if(input.data&&size&&size<=UINT_MAX) {
                encoded=std::make_unique_for_overwrite<BYTE[]>(size);
                std::memcpy(encoded.get(),input.data,size);
                encodedSize=UINT(size);
            }
        }
        if(!encodedSize) return {read_bitmaps(std::make_exception_ptr(std::runtime_error("Invalid clipboard PNG")))};
        // Delayed rendering by the original owner can advance the sequence.
        snapshot=clipboard_version();
    }
    try {
        return {load_memory(encoded.get(),encodedSize)};
    } catch(const std::bad_alloc&) {
        throw;
    } catch(const std::exception&) {
        const auto failure=std::current_exception();
        encoded.reset();
        const Clipboard clipboard(nullptr);
        if(clipboard_version()!=snapshot) return {.changed=true};
        return {read_bitmaps(failure)};
    }
}
}
