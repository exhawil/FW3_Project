#pragma once

#include <string_view>

namespace fw3::guard {

[[nodiscard]] bool known_adblock_detector(std::string_view target);
[[nodiscard]] std::string_view adblock_detector_response();

} // namespace fw3::guard
