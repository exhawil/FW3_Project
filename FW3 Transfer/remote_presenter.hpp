#pragma once

#include "remote_capture.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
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
    void draw(ID3D11RenderTargetView& target, bool intermediate = false);
    void initialize_interpolation();
    void initialize_enhancement();
    void prepare_draw(bool intermediate);
    void begin_frame(bool enhance);
    [[nodiscard]] bool nvidia_intermediate() const noexcept;
    [[nodiscard]] bool nvidia_history_advanced() const noexcept;
    [[nodiscard]] bool enhancement_applied() const noexcept;
    void remember();
    enum class Intermediate { unavailable, ready, nvidiaRepeated };
    [[nodiscard]] Intermediate prepare_intermediate();
    void forget() noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

class DisplayPresenter {
public:
    struct Presentation {
        bool original{}, intermediate{}, interpolationCandidate{}, interpolationUnavailable{};
        bool nvidiaIntermediate{}, interpolationTimedOut{}, nvidiaRepeated{}, enhanced{};
        std::chrono::steady_clock::time_point intermediateAt{}, originalAt{};
    };
    DisplayPresenter(HWND window, DisplaySize size, std::stop_token stop);
    ~DisplayPresenter();
    [[nodiscard]] ID3D11Device& device() const;
    [[nodiscard]] bool show(FramePresenter& presenter, std::chrono::steady_clock::time_point deadline,
                            bool intermediate = false);
    [[nodiscard]] Presentation show_frame(FramePresenter& presenter, std::chrono::steady_clock::time_point deadline,
                                          std::uint32_t captureTime, bool interpolate, bool enhance = false);
    [[nodiscard]] std::chrono::steady_clock::time_point frame_deadline(
        std::chrono::steady_clock::time_point scheduled, std::chrono::steady_clock::time_point received,
        std::uint32_t captureTime, bool interpolate);
    void discard_history(FramePresenter& presenter) noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

class FrameScaler {
public:
    FrameScaler(ID3D11Device& device, DisplaySize source, DisplaySize target, FrameBounds bounds, bool doubleBuffered = false);
    ~FrameScaler();
    FrameScaler(const FrameScaler&) = delete;
    FrameScaler& operator=(const FrameScaler&) = delete;

    [[nodiscard]] ID3D11Texture2D& draw(ID3D11Texture2D& source, std::size_t index = 0);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
