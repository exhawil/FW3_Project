#pragma once

#include <string>

namespace fw3::transfer::remote {

[[nodiscard]] std::wstring driver_status();
void install_driver();
void remove_driver();

} // namespace fw3::transfer::remote
