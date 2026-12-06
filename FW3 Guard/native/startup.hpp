#pragma once

#include <optional>

namespace fw3::guard {

[[nodiscard]] bool automatic_protection_enabled();
[[nodiscard]] bool set_automatic_protection(bool enabled);
[[nodiscard]] std::optional<bool> windows_startup_enabled();
[[nodiscard]] bool set_windows_startup(bool enabled);

} // namespace fw3::guard
