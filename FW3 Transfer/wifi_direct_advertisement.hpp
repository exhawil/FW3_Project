#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace fw3::transfer::wifi_direct {

// Locally administered vendor identifier, followed by the FW3 protocol marker.
inline constexpr std::array<std::uint8_t, 3> vendor{0x02, 0x46, 0x57};
inline constexpr std::uint8_t type = 0x33;
inline constexpr std::string_view marker = "FW3Transfer/1 ";
inline constexpr std::size_t device_key_size = 64;

}
