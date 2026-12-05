#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>

struct ID3D11Device;
struct ID3D11Texture2D;

namespace fw3::transfer::remote {

struct DisplaySize {
    std::uint32_t width{}, height{};
};

struct FrameBounds {
    std::uint32_t x{}, y{}, width{}, height{};
};

[[nodiscard]] FrameBounds fit_picture(DisplaySize source, DisplaySize target);
[[nodiscard]] DisplaySize active_display_size(HMONITOR monitor);
void create_video_device(ID3D11Device** device);

class DesktopCapture {
public:
    explicit DesktopCapture(HMONITOR monitor, unsigned maxFramesPerSecond = 0);
    ~DesktopCapture();
    DesktopCapture(const DesktopCapture&) = delete;
    DesktopCapture& operator=(const DesktopCapture&) = delete;

    [[nodiscard]] ID3D11Device& device() const;
    [[nodiscard]] DisplaySize size() const;
    bool read_frame(std::uint32_t timeoutMs, const std::function<void(ID3D11Texture2D&)>& consume);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
