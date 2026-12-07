#pragma once
#include "clock_options.hpp"
#include "widget_data.hpp"
#include <windows.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <vector>

struct ClockTime {
    UINT hour{}, minute{};
    bool operator==(const ClockTime&) const = default;
};

class ClockRenderer {
public:
    HRESULT initialize(HWND window, HMONITOR monitor, UINT width, UINT height);
    HRESULT draw(ClockTime before, ClockTime after, ClockDate date, float phase, const ClockOptions& options,
                 const WidgetLayout& layout, const WidgetData& data);
    unsigned presents() const noexcept { return presents_; }
    unsigned displayed() const noexcept { return displayed_; }
    HRESULT last_present() const noexcept { return lastPresent_; }

private:
    template<class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    HRESULT update_board(const WidgetLayout& layout, const WidgetData& data, const ClockDate& date, unsigned clockFlags);
    void draw_clock(const D3D11_VIEWPORT& viewport, ClockTime before, ClockTime after, ClockDate date,
                    float phase, unsigned options, bool widget);
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<IDXGISwapChain1> swap_;
    ComPtr<ID3D11RenderTargetView> target_;
    ComPtr<ID3D11Buffer> constants_;
    ComPtr<ID3D11PixelShader> clockPixel_, boardPixel_;
    ComPtr<ID3D11Texture2D> boardTexture_;
    ComPtr<ID3D11ShaderResourceView> boardView_;
    ComPtr<ID3D11ShaderResourceView> clockDigits_, widgetDigits_;
    ComPtr<IDCompositionDevice> composition_;
    ComPtr<IDCompositionTarget> compositionTarget_;
    ComPtr<IDCompositionVisual> visual_;
    D3D11_VIEWPORT viewport_{};
    std::vector<DWORD> boardPixels_;
    WidgetLayout boardLayout_;
    WidgetData boardData_;
    ClockDate boardDate_{};
    unsigned boardClockFlags_{};
    unsigned presents_{}, displayed_{};
    HRESULT lastPresent_ = S_OK;
};
