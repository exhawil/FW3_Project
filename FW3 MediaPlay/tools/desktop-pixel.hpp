#pragma once

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

namespace fw3::qa {

using Microsoft::WRL::ComPtr;
class DesktopPixel {
public:
    HRESULT open(POINT point) {
        const HMONITOR monitor = MonitorFromPoint(point, MONITOR_DEFAULTTONULL);
        if (!monitor) return E_INVALIDARG;
        ComPtr<IDXGIFactory1> factory;
        HRESULT result = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        if (FAILED(result)) return result;
        for (UINT i = 0;; ++i) {
            ComPtr<IDXGIAdapter1> adapter;
            if (FAILED(result = factory->EnumAdapters1(i, &adapter))) return result;
            for (UINT j = 0;; ++j) {
                ComPtr<IDXGIOutput> output;
                if (FAILED(adapter->EnumOutputs(j, &output))) break;
                DXGI_OUTPUT_DESC info{};
                if (FAILED(output->GetDesc(&info)) || info.Monitor != monitor) continue;
                if (info.Rotation != DXGI_MODE_ROTATION_IDENTITY) return DXGI_ERROR_UNSUPPORTED;
                x_ = static_cast<UINT>(point.x - info.DesktopCoordinates.left);
                y_ = static_cast<UINT>(point.y - info.DesktopCoordinates.top);
                return open_output(adapter.Get(), output.Get());
            }
        }
    }

    HRESULT sample(DWORD& pixel, LONGLONG* presentedAt = nullptr) {
        DXGI_OUTDUPL_FRAME_INFO frame{};
        ComPtr<IDXGIResource> surface;
        HRESULT result = duplication_->AcquireNextFrame(12, &frame, &surface);
        if (FAILED(result)) return result;
        if (!frame.LastPresentTime.QuadPart) {
            duplication_->ReleaseFrame();
            return S_FALSE;
        }
        if (presentedAt) *presentedAt = frame.LastPresentTime.QuadPart;
        ComPtr<ID3D11Texture2D> source;
        result = surface.As(&source);
        if (SUCCEEDED(result)) {
            const D3D11_BOX area{x_, y_, 0, x_ + 1, y_ + 1, 1};
            context_->CopySubresourceRegion(pixel_.Get(), 0, 0, 0, 0, source.Get(), 0, &area);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            result = context_->Map(pixel_.Get(), 0, D3D11_MAP_READ, 0, &mapped);
            if (SUCCEEDED(result)) {
                pixel = *static_cast<const DWORD*>(mapped.pData) & 0xffffff;
                context_->Unmap(pixel_.Get(), 0);
            }
        }
        duplication_->ReleaseFrame();
        return result;
    }

private:
    HRESULT open_output(IDXGIAdapter1* adapter, IDXGIOutput* output) {
        ComPtr<IDXGIOutput1> duplicable;
        HRESULT result = output->QueryInterface(IID_PPV_ARGS(&duplicable));
        if (FAILED(result)) return result;
        ComPtr<ID3D11Device> device;
        result = D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0,
                                   D3D11_SDK_VERSION, &device, nullptr, &context_);
        if (FAILED(result)) return result;
        result = duplicable->DuplicateOutput(device.Get(), &duplication_);
        if (FAILED(result)) return result;
        D3D11_TEXTURE2D_DESC staging{};
        staging.Width = staging.Height = staging.MipLevels = staging.ArraySize = staging.SampleDesc.Count = 1;
        staging.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        staging.Usage = D3D11_USAGE_STAGING;
        staging.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        return device->CreateTexture2D(&staging, nullptr, &pixel_);
    }

    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<IDXGIOutputDuplication> duplication_;
    ComPtr<ID3D11Texture2D> pixel_;
    UINT x_{}, y_{};
};


}

