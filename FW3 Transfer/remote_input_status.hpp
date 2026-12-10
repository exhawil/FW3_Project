#pragma once

namespace fw3::transfer::remote {

inline constexpr unsigned char inputStatusMessageId = 20;
enum class InputStatus : unsigned char { available, desktopUnavailable, hostNeedsElevation, rejected };

} // namespace fw3::transfer::remote
