#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>
#include <shellapi.h>

#include "transfer.hpp"

namespace fw3::transfer {

inline bool remote_login_ipv4(std::wstring_view address) {
    if (address.empty() || address.size() > 15) return false;
    IN_ADDR ipv4{};
    return InetPtonW(AF_INET, std::wstring(address).c_str(), &ipv4) == 1 &&
           ipv4.S_un.S_addr != INADDR_ANY && ipv4.S_un.S_addr != INADDR_BROADCAST;
}

inline bool valid_login_fingerprint(std::string_view key) {
    return key.size() == 64 && key.find_first_not_of("0123456789abcdef") == key.npos;
}

inline fs::path linux_login_trust_file(const fs::path& root, std::string_view key) {
    return root / (L"linux-enrolled-" + wide(key) + L".trusted");
}

inline constexpr wchar_t linux_login_trust_changed[] = L"FW3.Transfer.LinuxLoginTrustChanged";

inline void enroll_remote_login(std::wstring_view address, std::string_view offeredKey) {
    if (!remote_login_ipv4(address) || !valid_login_fingerprint(offeredKey))
        throw Error{L"Linux 기기를 새로 고침한 뒤 다시 선택하세요."};
    std::wstring module(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
    if (!length || length >= module.size()) throw Error{L"FW3 Transfer 설치 경로를 찾을 수 없습니다."};
    module.resize(length);
    const auto executable = fs::path(module).parent_path() / L"fw3lan.exe";
    auto command = L"\"" + executable.wstring() + L"\" remote-login-enroll " + std::wstring(address) + L" " + wide(offeredKey);
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE,
                        nullptr, nullptr, &startup, &process))
        throw Error{L"SSH 등록 창을 열 수 없습니다."};
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}

inline void open_remote_login(HWND owner, std::wstring_view address = {}, std::wstring_view hostKey = {}) {
    if (!address.empty() && !remote_login_ipv4(address))
        throw Error{L"원격 로그인에 사용할 IPv4 주소를 입력하세요."};
    if (!hostKey.empty() && (address.empty() || hostKey.size() != 64 ||
        hostKey.find_first_not_of(L"0123456789abcdef") != hostKey.npos))
        throw Error{L"접속할 Linux 호스트의 인증 키를 확인하세요."};
    std::wstring module(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
    if (!length || length >= module.size()) throw Error{L"FW3 Transfer 설치 경로를 찾을 수 없습니다."};
    module.resize(length);
    const auto executable = fs::path(module).parent_path() / L"FW3Transfer.exe";
    auto parameters = std::wstring(L"--remote-login");
    if (!address.empty()) parameters += L" " + std::wstring(address);
    if (!hostKey.empty()) parameters += L" " + std::wstring(hostKey);
    SHELLEXECUTEINFOW launch{sizeof(launch)};
    launch.fMask = SEE_MASK_FLAG_NO_UI;
    launch.hwnd = owner;
    launch.lpFile = executable.c_str();
    launch.lpParameters = parameters.c_str();
    launch.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&launch)) throw Error{L"FW3 원격 로그인을 열 수 없습니다."};
}

} // namespace fw3::transfer
