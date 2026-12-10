#pragma once

#include <string_view>

namespace fw3::transfer::presence {

inline constexpr std::string_view deviceProbe = "FW3Transfer/3?";
inline constexpr std::string_view deviceBye = "FW3Transfer/6-";
inline constexpr std::string_view versionHello = "FW3Transfer/6+";
inline constexpr std::string_view versionReply = "FW3Transfer/6=";
inline constexpr char linuxDesktop = '2';
inline constexpr char linuxLogin = '3';

} // namespace fw3::transfer::presence
