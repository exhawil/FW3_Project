#pragma once

#include <windows.h>

#include <cstdint>
#include <chrono>
#include <algorithm>
#include <functional>
#include <memory>
#include <stdexcept>

struct ID3D11Device;
struct ID3D11Texture2D;

namespace fw3::transfer { class StopEvent; }

namespace fw3::transfer::remote {

struct DisplaySize {
    std::uint32_t width{}, height{};
};

struct FrameBounds {
    std::uint32_t x{}, y{}, width{}, height{};
};

[[nodiscard]] inline FrameBounds fit_picture(DisplaySize source, DisplaySize target) {
    if (!source.width || !source.height || !target.width || !target.height)
        throw std::invalid_argument("Cannot fit an empty remote display");
    const auto byWidth = static_cast<std::uint64_t>(target.width) * source.height;
    const auto byHeight = static_cast<std::uint64_t>(target.height) * source.width;
    if (byWidth <= byHeight) {
        const auto height = (std::max)(1u, static_cast<std::uint32_t>(byWidth / source.width));
        return {0, (target.height - height) / 2, target.width, height};
    }
    const auto width = (std::max)(1u, static_cast<std::uint32_t>(byHeight / source.height));
    return {(target.width - width) / 2, 0, width, target.height};
}
[[nodiscard]] inline FrameBounds app_picture(DisplaySize source, DisplaySize target) {
    if (source.width <= target.width && source.height <= target.height)
        return {(target.width - source.width) / 2, (target.height - source.height) / 2, source.width, source.height};
    return fit_picture(source, target);
}
[[nodiscard]] DisplaySize active_display_size(HMONITOR monitor);
void create_video_device(ID3D11Device** device);

struct WindowCaptureUnavailable {};

class DesktopCapture {
public:
    explicit DesktopCapture(HMONITOR monitor, unsigned maxFramesPerSecond = 0, ID3D11Device* device = nullptr);
    explicit DesktopCapture(HWND window, unsigned maxFramesPerSecond = 0, ID3D11Device* device = nullptr);
    ~DesktopCapture();
    DesktopCapture(const DesktopCapture&) = delete;
    DesktopCapture& operator=(const DesktopCapture&) = delete;

    [[nodiscard]] ID3D11Device& device() const;
    [[nodiscard]] DisplaySize size() const;
    [[nodiscard]] bool closed() const noexcept;
    using FrameLease = std::shared_ptr<void>;
    using FrameConsumer = std::function<void(ID3D11Texture2D&, std::chrono::steady_clock::time_point, FrameLease)>;
    bool read_frame(std::uint32_t timeoutMs, const FrameConsumer& consume, const StopEvent& cancelled,
                    HANDLE encoderReady, HANDLE videoFeedback, bool allowResize, bool retainLatest);
    void read_latest(const FrameConsumer& consume) const;

private:
    DesktopCapture(HMONITOR monitor, HWND window, unsigned maxFramesPerSecond, ID3D11Device* device);
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
