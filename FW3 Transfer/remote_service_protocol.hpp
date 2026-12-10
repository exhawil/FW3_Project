#pragma once

#include <windows.h>
#include <array>
#include <cstdint>

namespace fw3::transfer::remote {
inline constexpr wchar_t serviceName[] = L"FW3TransferService";
inline constexpr wchar_t servicePipe[] = L"\\\\.\\pipe\\FW3TransferService-v2";
inline constexpr wchar_t hostEventPrefix[] = L"Local\\FW3TransferManagedHost-";
inline constexpr wchar_t hostApprovalKey[] = L"SOFTWARE\\FW3\\Transfer\\RemoteHost\\";
inline constexpr wchar_t gamepadApprovalKey[] = L"SOFTWARE\\FW3\\Transfer\\RemoteHost\\Gamepad";

struct HostRequest {
    std::uint32_t version{1};
    std::uint32_t count{};
    std::array<wchar_t, 80> event{};
    std::array<std::array<char, 64>, 64> peers{};
};

struct GamepadRequest {
    std::uint32_t version{1};
    std::array<wchar_t, 39> tag{};
};
}
