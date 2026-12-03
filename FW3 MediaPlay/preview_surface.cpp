#include "preview_surface.hpp"

namespace fw3::media {

using Microsoft::WRL::ComPtr;

HRESULT PreviewSurface::open(ID3D11Device& device, UINT inputWidth, UINT inputHeight,
                             DXGI_COLOR_SPACE_TYPE colorSpace) {
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    ComPtr<ID3D11DeviceContext> context;
    device.GetImmediateContext(&context);
    HRESULT hr = device.QueryInterface(IID_PPV_ARGS(&dxgi));
    if (SUCCEEDED(hr)) hr = dxgi->GetAdapter(&adapter);
    if (SUCCEEDED(hr)) hr = adapter->GetParent(IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr)) hr = device.QueryInterface(IID_PPV_ARGS(&device_));
    if (SUCCEEDED(hr)) hr = context.As(&context_);
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{};
    content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
    content.InputWidth = inputWidth;
    content.InputHeight = inputHeight;
    content.OutputWidth = inputWidth;
    content.OutputHeight = inputHeight;
    content.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
    if (SUCCEEDED(hr)) hr = device_->CreateVideoProcessorEnumerator(&content, &enumerator_);
    if (SUCCEEDED(hr)) hr = device_->CreateVideoProcessor(enumerator_.Get(), 0, &processor_);
    if (FAILED(hr)) return hr;

    const RECT source{0, 0, static_cast<LONG>(inputWidth), static_cast<LONG>(inputHeight)};
    context_->VideoProcessorSetStreamSourceRect(processor_.Get(), 0, TRUE, &source);
    context_->VideoProcessorSetStreamDestRect(processor_.Get(), 0, TRUE, &source);
    context_->VideoProcessorSetStreamAutoProcessingMode(processor_.Get(), 0, FALSE);
    context_->VideoProcessorSetStreamColorSpace1(processor_.Get(), 0, colorSpace);
    context_->VideoProcessorSetOutputColorSpace1(processor_.Get(), DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = inputWidth;
    desc.Height = inputHeight;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    hr = factory->CreateSwapChainForComposition(&device, &desc, nullptr, &swapChain_);
    ComPtr<ID3D11Texture2D> backBuffer;
    if (SUCCEEDED(hr)) hr = swapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC outputView{};
    outputView.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
    // D3D11 rotates the underlying flip-model buffers behind back buffer zero.
    if (SUCCEEDED(hr)) hr = device_->CreateVideoProcessorOutputView(backBuffer.Get(), enumerator_.Get(), &outputView, &output_);
    return hr;
}

HRESULT PreviewSurface::prepare(ID3D11Texture2D& texture, UINT slice) {
    ComPtr<ID3D11VideoProcessorInputView> input;
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC view{};
    view.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
    view.Texture2D.ArraySlice = slice;
    const auto hr = device_->CreateVideoProcessorInputView(&texture, enumerator_.Get(), &view, &input);
    if (FAILED(hr)) return hr;
    D3D11_VIDEO_PROCESSOR_STREAM stream{};
    stream.Enable = TRUE;
    stream.pInputSurface = input.Get();
    return context_->VideoProcessorBlt(processor_.Get(), output_.Get(), 0, 1, &stream);
}

HRESULT PreviewSurface::submit(UINT syncInterval, LONGLONG* submittedAt) {
    if (submittedAt) {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        *submittedAt = now.QuadPart;
    }
    return swapChain_->Present(syncInterval, 0);
}

HRESULT PreviewSurface::present(ID3D11Texture2D& texture, UINT slice, UINT syncInterval, LONGLONG* submittedAt) {
    const auto hr = prepare(texture, slice);
    return FAILED(hr) ? hr : submit(syncInterval, submittedAt);
}

}
