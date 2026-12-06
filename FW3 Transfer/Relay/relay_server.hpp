#pragma once

#include <filesystem>
#include <functional>
#include <stop_token>

namespace fw3::relay {
void serve(const char* address, const char* port, const std::filesystem::path& members,
           std::stop_token stop, const std::function<void()>& ready);
}
