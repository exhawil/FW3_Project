#pragma once
#include <cstdint>

namespace fw3::preview_wire {
inline constexpr std::uint32_t imageMagic = 0x31505746; // FWP1
inline constexpr std::uint32_t maxSide = 2048;
// Followed by tightly packed, top-down pixels. Alpha, if present, is premultiplied.
struct ImageHeader {
    std::uint32_t magic = imageMagic;
    std::uint32_t width, height, alpha;
};
static_assert(sizeof(ImageHeader) == 16);
}
