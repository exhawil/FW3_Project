#pragma once

#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

namespace fw3::media {

class PreviewSurface {
public:
    HRESULT open(ID3D11Device& device, UINT width, UINT height,
                 DXGI_COLOR_SPACE_TYPE colorSpace = DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709);
    HRESULT prepare(ID3D11Texture2D& texture, UINT slice);
    HRESULT submit(UINT syncInterval, LONGLONG* submittedAt);
    HRESULT present(ID3D11Texture2D& texture, UINT slice, UINT syncInterval = 1, LONGLONG* submittedAt = nullptr);
    IDXGISwapChain1* swap_chain() const noexcept { return swapChain_.Get(); }

private:
    Microsoft::WRL::ComPtr<ID3D11VideoDevice> device_;
    Microsoft::WRL::ComPtr<ID3D11VideoContext1> context_;
    Microsoft::WRL::ComPtr<ID3D11VideoProcessorEnumerator> enumerator_;
    Microsoft::WRL::ComPtr<ID3D11VideoProcessor> processor_;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain_;
    Microsoft::WRL::ComPtr<ID3D11VideoProcessorOutputView> output_;
};

}
