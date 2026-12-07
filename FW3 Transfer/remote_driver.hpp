#pragma once

#include <string>

namespace fw3::transfer::remote {

[[nodiscard]] std::wstring driver_status();
[[nodiscard]] std::wstring managed_driver_instance();
void install_driver();
void refresh_driver();
void remove_driver();

} // namespace fw3::transfer::remote
