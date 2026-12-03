#pragma once
#include "view_geometry.hpp"
#include <d2d1_1.h>
#include <d3d11.h>

namespace imageview {
class FsrView {
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11DeviceContext> context;
    Ptr<ID3D11ComputeShader> easu, rcas;
    Ptr<ID3D11Buffer> constants;
    Ptr<ID3D11SamplerState> sampler;
    Ptr<ID3D11ShaderResourceView> input, intermediateInput;
    Ptr<ID3D11UnorderedAccessView> intermediateOutput, output;
    Ptr<ID3D11Texture2D> outputTexture;
    Ptr<ID2D1Bitmap1> result;
    std::weak_ptr<Image> uploaded;
    DrawRegion last{};
    SIZE outputSize{};
    bool initialized = false, available = false, validResult = false;

    bool initialize(ID3D11Device* device);
    bool allocate(ID3D11Device* device, SIZE size);
    void dispatch(ID3D11ComputeShader* shader, ID3D11ShaderResourceView* source,
                  ID3D11UnorderedAccessView* dest);
public:
    ID3D11Texture2D* upscale_texture(ID3D11Device* device, const std::shared_ptr<Image>& image, DrawRegion region);
    ID2D1Bitmap1* upscale(ID3D11Device* device, ID2D1DeviceContext* target,
                          const std::shared_ptr<Image>& image, DrawRegion region);
    void release_image() noexcept;
};
std::shared_ptr<Image> upscale_fsr_image(const std::shared_ptr<Image>& source, SIZE size);
}
