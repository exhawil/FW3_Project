#pragma once

#include <windows.h>

#include <functional>
#include <stop_token>
#include <string_view>

namespace fw3::transfer::remote {

inline constexpr std::wstring_view child_host_ready_prefix = L"Global\\FW3.Transfer.GameChild.";

void hold_child_session(std::stop_token stop, const std::function<void(DWORD)>& ready, std::string_view viewer = {},
                        bool gamepad = false);

} // namespace fw3::transfer::remote
