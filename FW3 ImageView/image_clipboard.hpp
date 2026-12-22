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
inline bool copy(HWND hwnd,const Image& image){
    BITMAP bm{};
    if(!GetObjectW(image.bitmap,sizeof(bm),&bm)||!bm.bmBits||image.bytes()>MAXDWORD-sizeof(BITMAPV5HEADER))return false;
    Block dib{GlobalAlloc(GMEM_MOVEABLE|GMEM_ZEROINIT,sizeof(BITMAPV5HEADER)+image.bytes())};
    auto h=static_cast<BITMAPV5HEADER*>(GlobalLock(dib.memory));
    if(!h)return false;
    h->bV5Size=sizeof(*h);h->bV5Width=image.width;h->bV5Height=-image.height;
    h->bV5Planes=1;h->bV5BitCount=32;h->bV5Compression=BI_BITFIELDS;
    h->bV5CSType=LCS_sRGB;h->bV5SizeImage=DWORD(image.bytes());
    h->bV5RedMask=0xff0000;h->bV5GreenMask=0xff00;h->bV5BlueMask=0xff;h->bV5AlphaMask=0xff000000;
    auto data=reinterpret_cast<BYTE*>(h+1);
    std::memcpy(data,bm.bmBits,image.bytes());
    for(size_t i=0;i<image.bytes();i+=4){
        auto c=data+i;
        if(!image.alpha)c[3]=255;
        else if(c[3]&&c[3]!=255)
            for(int n=0;n<3;++n)c[n]=BYTE(std::min(255,(c[n]*255+c[3]/2)/c[3]));
    }
    // Offer a PNG as well for applications which ignore DIB alpha.
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IStream> stream;
    WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;
    Block png;
    if(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) &&
       SUCCEEDED(CreateStreamOnHGlobal(nullptr,TRUE,&stream)) &&
       SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder)) &&
       SUCCEEDED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache)) &&
       SUCCEEDED(encoder->CreateNewFrame(&frame,nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
       SUCCEEDED(frame->SetSize(image.width,image.height)) && SUCCEEDED(frame->SetPixelFormat(&format)) &&
       format==GUID_WICPixelFormat32bppBGRA &&
       SUCCEEDED(frame->WritePixels(image.height,image.width*4,DWORD(image.bytes()),data)) &&
       SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit())){
        STATSTG stat{};HGLOBAL storage{};
        if(SUCCEEDED(stream->Stat(&stat,STATFLAG_NONAME))&&SUCCEEDED(GetHGlobalFromStream(stream.Get(),&storage))){
            if(auto bytes=GlobalLock(storage)){
                png.memory=GlobalAlloc(GMEM_MOVEABLE,stat.cbSize.QuadPart);
                if(auto dst=GlobalLock(png.memory)){
                    std::memcpy(dst,bytes,stat.cbSize.QuadPart);GlobalUnlock(png.memory);
                }else if(png.memory){GlobalFree(png.memory);png.memory=nullptr;}
                GlobalUnlock(storage);
            }
        }
    }
    GlobalUnlock(dib.memory);
    if(!OpenClipboard(hwnd))return false;
    bool ok=false;
    if(EmptyClipboard()){
        ok=png.publish(RegisterClipboardFormatW(L"PNG"));
        ok=dib.publish(CF_DIBV5)||ok;
    }
    CloseClipboard();return ok;
}
}
}
