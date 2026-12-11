#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace fw3::transfer::remote {

inline constexpr std::array screenProtocols{
    std::string_view("FW3 Remote a"), std::string_view("FW3 Remote b")};
inline constexpr std::string_view mobileScreenProtocol = "FW3 Remote c";
inline constexpr std::string_view gameScreenProtocol = "FW3 Remote f";
inline constexpr std::uint16_t halfRateWidthFlag = 0x8000;
struct StreamResolution {
    std::uint16_t width, height;
    bool operator==(const StreamResolution&) const = default;
};
inline constexpr std::array streamResolutions{
    StreamResolution{1920, 1080}, StreamResolution{2560, 1440}, StreamResolution{3840, 2160}};
inline constexpr std::string_view guestDisplayProtocol = "FW3 Remote d";
inline constexpr unsigned char clipboardCapability = 1;
inline constexpr unsigned char cursorCapability = 1 << 2;
inline constexpr unsigned char audioCapability = 1 << 3;
inline constexpr unsigned char inputStatusCapability = 1 << 4;
inline constexpr unsigned char sourceFpsCapability = 1 << 5;
inline constexpr unsigned char videoDatagramCapability = 1 << 6;
inline constexpr unsigned char appInputCapabilities = inputStatusCapability | videoDatagramCapability;
inline constexpr unsigned char screenCapabilities = clipboardCapability | cursorCapability |
    audioCapability | inputStatusCapability | videoDatagramCapability;

} // namespace fw3::transfer::remote
