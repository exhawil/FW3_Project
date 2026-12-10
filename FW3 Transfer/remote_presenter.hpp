#pragma once

#include "remote_capture.hpp"

#include <array>
#include <chrono>
#include <memory>
#include <stop_token>

struct ID3D11Device;
struct ID3D11RenderTargetView;
struct ID3D11Texture2D;

namespace fw3::transfer::remote {

class FramePresenter {
public:
    FramePresenter(ID3D11Device& device, const std::array<ID3D11Texture2D*, 3>& planes, DisplaySize output = {});
    ~FramePresenter();
    FramePresenter(const FramePresenter&) = delete;
    FramePresenter& operator=(const FramePresenter&) = delete;

    // Fits the picture into the output while preserving its aspect ratio.
    void draw(ID3D11RenderTargetView& target);

private:
    struct State;
    std::unique_ptr<State> state_;
};

class DisplayPresenter {
public:
    DisplayPresenter(HWND window, DisplaySize size, std::stop_token stop);
    ~DisplayPresenter();
    [[nodiscard]] ID3D11Device& device() const;
    [[nodiscard]] bool show(FramePresenter& presenter, std::chrono::steady_clock::time_point deadline);

private:
    struct State;
    std::unique_ptr<State> state_;
};

class FrameScaler {
public:
    FrameScaler(ID3D11Device& device, DisplaySize source, DisplaySize target, FrameBounds bounds);
    ~FrameScaler();
    FrameScaler(const FrameScaler&) = delete;
    FrameScaler& operator=(const FrameScaler&) = delete;

    [[nodiscard]] ID3D11Texture2D& draw(ID3D11Texture2D& source);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
