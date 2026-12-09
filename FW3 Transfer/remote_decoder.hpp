#pragma once
#include "remote_channel.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

struct ID3D11Device;
struct ID3D11Texture2D;

namespace fw3::transfer::remote {

class VideoDecoder {
public:
    VideoDecoder(ID3D11Device& device, std::uint32_t width, std::uint32_t height, Codec codec = Codec::hevc);
    ~VideoDecoder();
    VideoDecoder(const VideoDecoder&) = delete;
    VideoDecoder& operator=(const VideoDecoder&) = delete;

    // The caller serializes rendering and decoding. The return value indicates a new output texture.
    [[nodiscard]] bool decode(std::span<const std::byte> accessUnit, bool prepareOutput = true);
    [[nodiscard]] std::array<ID3D11Texture2D*, 3> planes() const;
    [[nodiscard]] bool uses_opaque_output() const noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
