#pragma once
#include "remote_channel.hpp"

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
    VideoEncoder(ID3D11Device& device, std::uint32_t width, std::uint32_t height,
                 std::uint32_t framesPerSecond, std::uint32_t bitsPerSecond, Codec codec = Codec::hevc,
                 bool gameStream = false);
    ~VideoEncoder();
    VideoEncoder(const VideoEncoder&) = delete;
    VideoEncoder& operator=(const VideoEncoder&) = delete;

    void encode(ID3D11Texture2D& frame, std::vector<std::byte>& packet, bool keyFrame = false,
                Surface surface = Surface::owned);
    void clear_input_surfaces();
    void set_bitrate(std::uint32_t bitsPerSecond);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
