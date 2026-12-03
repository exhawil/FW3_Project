#pragma once
#include "archive.hpp"

namespace imageview {
void register_associations(HKEY user, const fs::path& executable);
void unregister_associations(HKEY user);
bool has_associations(HKEY user) noexcept;
bool has_installed_associations(const fs::path& executable);
fs::path viewer_executable(bool sibling);
}
