#define A_GPU 1
#define A_HLSL 1
#include "ffx_a.h"

Texture2D<float4> inputPixels : register(t0);
SamplerState edgeClamp : register(s0);
RWTexture2D<float4> outputPixels : register(u0);

cbuffer View : register(b0) {
    float4 crop;
    uint2 outputSize;
    uint2 inputSize;
    uint hasAlpha;
};

#ifdef FW3_EASU
#define FSR_EASU_F 1
AF4 FsrEasuRF(AF2 p) { return inputPixels.GatherRed(edgeClamp, p); }
AF4 FsrEasuGF(AF2 p) { return inputPixels.GatherGreen(edgeClamp, p); }
AF4 FsrEasuBF(AF2 p) { return inputPixels.GatherBlue(edgeClamp, p); }
#else
#define FSR_RCAS_F 1
#define FSR_RCAS_PASSTHROUGH_ALPHA 1
AF4 FsrRcasLoadF(ASU2 p) {
    return inputPixels.Load(int3(clamp(p, int2(0, 0), int2(outputSize) - 1), 0));
}
void FsrRcasInputF(inout AF1 r, inout AF1 g, inout AF1 b) {}
#endif
#include "ffx_fsr1.h"

[numthreads(8, 8, 1)]
void main(uint3 threadID : SV_DispatchThreadID) {
    uint2 pixel = threadID.xy;
    if (any(pixel >= outputSize)) return;
    float3 rgb;
    float alpha = 1.0;
#ifdef FW3_EASU
    uint4 c0, c1, c2, c3;
    FsrEasuConOffset(c0, c1, c2, c3, crop.z, crop.w, inputSize.x, inputSize.y,
        outputSize.x, outputSize.y, crop.x, crop.y);
    FsrEasuF(rgb, pixel, c0, c1, c2, c3);
    if (hasAlpha)
        alpha = inputPixels.SampleLevel(edgeClamp, (crop.xy + (pixel + 0.5) * crop.zw / outputSize) / inputSize, 0).a;
#else
    uint4 c;
    FsrRcasCon(c, 1.0);
    FsrRcasF(rgb.r, rgb.g, rgb.b, alpha, pixel, c);
#endif
    outputPixels[pixel] = float4(clamp(rgb, 0.0, alpha), alpha);
}
