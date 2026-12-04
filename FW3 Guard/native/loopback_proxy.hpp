#pragma once

#include "filter_policy.hpp"

#include <cstdint>
#include <functional>
#include <windows.h>

namespace fw3::guard {

// Runs until a console stop event. The CLI reports its ephemeral port on stdout.
[[nodiscard]] bool serve_loopback_proxy(std::uint16_t port, const FilterPolicy& policy,
                                       std::string_view inspectionThumbprint = {});
[[nodiscard]] bool run_loopback_proxy(HANDLE stop, std::uint16_t port, const FilterPolicy& policy,
    std::string_view inspectionThumbprint, const std::function<bool(std::uint16_t)>& ready,
    HANDLE refresh = nullptr, const std::function<bool()>& refreshBrowser = {});

} // namespace fw3::guard
