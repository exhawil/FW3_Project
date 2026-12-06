#include "startup.hpp"
#include "proxy_journal.hpp"

#include <windows.h>

#include <array>

namespace fw3::guard {
namespace {

constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t runValue[] = L"FW3Guard";
constexpr wchar_t optOutFile[] = L"disable-automatic-protection.flag";

bool is_missing(LSTATUS result) {
    return result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND;
}

} // namespace

bool automatic_protection_enabled() {
    const auto directory = guard_data_path();
    return directory.empty() || GetFileAttributesW((directory / optOutFile).c_str()) == INVALID_FILE_ATTRIBUTES;
}

bool set_automatic_protection(bool enabled) {
    const auto directory = guard_data_path();
    if (directory.empty()) return false;
    const auto path = directory / optOutFile;
    if (enabled) return DeleteFileW(path.c_str()) || is_missing(GetLastError());

    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) return false;
    const auto file = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    CloseHandle(file);
    return true;
}

std::optional<bool> windows_startup_enabled() {
    DWORD bytes{};
    const auto result = RegGetValueW(HKEY_CURRENT_USER, runKey, runValue, RRF_RT_REG_SZ, nullptr, nullptr, &bytes);
    if (result == ERROR_SUCCESS) return bytes > sizeof(wchar_t);
    if (is_missing(result) || result == ERROR_UNSUPPORTED_TYPE) return false;
    return std::nullopt;
}

bool set_windows_startup(bool enabled) {
    if (!enabled) {
        const auto result = RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, runValue);
        return result == ERROR_SUCCESS || is_missing(result);
    }

    std::array<wchar_t, MAX_PATH> module{};
    const auto length = GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
    if (!length || length >= module.size()) return false;
    const auto executable = std::filesystem::path(module.data()).parent_path() / L"FW3GuardApp.exe";
    if (GetFileAttributesW(executable.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    const auto command = L"\"" + executable.wstring() + L"\" --tray";
    if (command.size() >= MAX_PATH) return false;
    return RegSetKeyValueW(HKEY_CURRENT_USER, runKey, runValue, REG_SZ, command.c_str(),
                           static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

} // namespace fw3::guard
