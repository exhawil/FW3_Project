#pragma once
#include "audio_tools.hpp"
#include <d3d11.h>

namespace fw3::media {
struct GpuEncoder {
    virtual ~GpuEncoder()=default;
    virtual void submit(HANDLE pipe)=0;
    virtual void finish(HANDLE pipe)=0;
    static std::unique_ptr<GpuEncoder> open(const Encoding&,Picture,ID3D11Device*,ID3D11Texture2D*);
};
}
