#pragma once

#include "protection.hpp"

namespace fw3::guard {

enum class ThemePreference { system, light, dark };

struct Preferences {
    ProtectionSettings protection;
    ThemePreference theme = ThemePreference::system;
};

[[nodiscard]] Preferences read_preferences();
[[nodiscard]] bool save_preferences(const Preferences& preferences);

} // namespace fw3::guard
