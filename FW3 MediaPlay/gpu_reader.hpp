#pragma once
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <d3d11_4.h>
#include <wrl/client.h>
#include "audio_tools.hpp"

namespace fw3::media {
struct GpuSource {
    virtual ~GpuSource()=default;
    virtual void read(double seconds,const std::function<bool()>& cancel)=0;
    virtual IDXGISurface* surface()const=0;
    static std::unique_ptr<GpuSource> open(ID3D11Device*,const Layer&,int,int);
};
}
