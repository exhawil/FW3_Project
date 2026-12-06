#pragma once
#include "clock_options.hpp"
#include <windows.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

struct ClockTime {
    UINT hour{}, minute{};
    bool operator==(const ClockTime&) const = default;
};

class ClockRenderer {
public:
    HRESULT initialize(HWND window, HMONITOR monitor, UINT width, UINT height);
    HRESULT draw(ClockTime before, ClockTime after, ClockDate date, float phase, const ClockOptions& options);
    unsigned presents() const noexcept { return presents_; }
    unsigned displayed() const noexcept { return displayed_; }
    HRESULT last_present() const noexcept { return lastPresent_; }

private:
    template<class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<IDXGISwapChain1> swap_;
    ComPtr<ID3D11RenderTargetView> target_;
    ComPtr<ID3D11Buffer> constants_;
    ComPtr<IDCompositionDevice> composition_;
    ComPtr<IDCompositionTarget> compositionTarget_;
    ComPtr<IDCompositionVisual> visual_;
    float relativeWidth_{}, relativeHeight_{};
    unsigned presents_{}, displayed_{};
    HRESULT lastPresent_ = S_OK;
};
