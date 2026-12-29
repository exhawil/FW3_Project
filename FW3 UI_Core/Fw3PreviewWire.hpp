#pragma once
#include <cstdint>
#include <cstdio>

namespace fw3::preview_wire {
inline constexpr std::uint32_t imageMagic = 0x31505746; // FWP1
inline constexpr std::uint32_t maxSide = 2048;
inline constexpr std::uint32_t maxInputBytes = 100 * 1024 * 1024;
// Followed by tightly packed, top-down pixels. Alpha, if present, is premultiplied.
struct ImageHeader {
    std::uint32_t magic = imageMagic;
    std::uint32_t width, height, alpha;
};
static_assert(sizeof(ImageHeader) == 16);
inline bool valid_header(const ImageHeader& header, std::uint32_t width = maxSide,
                         std::uint32_t height = maxSide) noexcept {
    return header.magic == imageMagic && header.alpha <= 1 &&
        header.width && header.width <= width && width <= maxSide &&
        header.height && header.height <= height && height <= maxSide;
}

// The caller selects binary mode before writing any stdout data.
inline bool write_image(const ImageHeader& header,const void* pixels,std::size_t size) {
    return valid_header(header) && pixels && size == std::size_t(header.width)*header.height*4 &&
        std::fwrite(&header,sizeof(header),1,stdout) == 1 &&
        std::fwrite(pixels,1,size,stdout) == size && std::fflush(stdout) == 0;
}
}
