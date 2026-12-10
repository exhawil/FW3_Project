#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace fw3::transfer::remote {

inline constexpr std::array screenProtocols{
    std::string_view("FW3 Remote L"), std::string_view("FW3 Remote M"),
    std::string_view("FW3 Remote N"), std::string_view("FW3 Remote O")};
inline constexpr std::string_view mobileScreenProtocol = "FW3 Remote P";
inline constexpr std::uint16_t halfRateWidthFlag = 0x8000;
struct StreamResolution {
    std::uint16_t width, height;
    bool operator==(const StreamResolution&) const = default;
};
inline constexpr std::array streamResolutions{
    StreamResolution{1920, 1080}, StreamResolution{2560, 1440}, StreamResolution{3840, 2160}};
inline constexpr std::array guestDisplayProtocols{std::string_view("FW3 Remote R"), std::string_view("FW3 Remote S")};
inline constexpr unsigned char clipboardCapability = 1;
inline constexpr unsigned char codecSwitchCapability = 1 << 1;
inline constexpr unsigned char cursorCapability = 1 << 2;
inline constexpr unsigned char audioCapability = 1 << 3;
inline constexpr unsigned char inputStatusCapability = 1 << 4;
inline constexpr unsigned char sourceFpsCapability = 1 << 5;
inline constexpr unsigned char screenCapabilities = clipboardCapability | codecSwitchCapability | cursorCapability |
    audioCapability | inputStatusCapability;

} // namespace fw3::transfer::remote
