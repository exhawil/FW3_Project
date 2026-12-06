#pragma once

#include <windows.h>

#include <array>
#include <memory>
#include <string>

namespace fw3::guard {

inline std::wstring process_image_path(DWORD pid) {
    const std::unique_ptr<void, decltype(&CloseHandle)> process(
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid), CloseHandle);
    if (!process) return {};
    std::array<wchar_t, 1024> path{};
    DWORD count = static_cast<DWORD>(path.size());
    if (QueryFullProcessImageNameW(process.get(), 0, path.data(), &count)) return std::wstring(path.data(), count);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) return {};
    std::wstring longer(32768, L'\0');
    count = static_cast<DWORD>(longer.size());
    if (!QueryFullProcessImageNameW(process.get(), 0, longer.data(), &count)) return {};
    longer.resize(count);
    return longer;
}

} // namespace fw3::guard
