#pragma once
#include "remote_channel.hpp"
#include "remote_capture.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

struct ID3D11Device;
struct ID3D11Texture2D;

namespace fw3::transfer::remote {

class VideoEncoder {
public:
    enum class Surface { owned, capture };
    struct Completed {
        FrameMeasurements measurements;
        std::chrono::steady_clock::time_point encodedAt;
    };
    VideoEncoder(ID3D11Device& device, std::uint32_t width, std::uint32_t height,
                 std::uint32_t framesPerSecond, std::uint32_t bitsPerSecond, Codec codec = Codec::hevc,
                 bool gameStream = false);
    ~VideoEncoder();
    VideoEncoder(const VideoEncoder&) = delete;
    VideoEncoder& operator=(const VideoEncoder&) = delete;

    [[nodiscard]] bool accepts_input() const noexcept;
    [[nodiscard]] bool pending() const noexcept;
    [[nodiscard]] HANDLE completion_event() const noexcept;
    [[nodiscard]] std::size_t input_index() const noexcept;
    bool submit(ID3D11Texture2D& frame, bool keyFrame, Surface surface, DesktopCapture::FrameLease lease,
                const FrameMeasurements& measurements, std::chrono::steady_clock::time_point started);
    std::optional<Completed> receive(std::vector<std::byte>& packet);
    void clear_input_surfaces();
    void set_bitrate(std::uint32_t bitsPerSecond);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
