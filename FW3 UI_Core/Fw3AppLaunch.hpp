#pragma once
#include <windows.h>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace fw3::app {
inline std::filesystem::path executable() {
    std::wstring path(32768, L'\0');
    const auto count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    return count && count < path.size() ? std::filesystem::path(path.substr(0, count)) : std::filesystem::path{};
}

inline std::filesystem::path find(const wchar_t* name) {
    const auto key = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + name;
    wchar_t value[32768]{};
    DWORD bytes = sizeof(value);
    std::error_code error;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), nullptr, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
                     nullptr, value, &bytes) == ERROR_SUCCESS) {
        const std::filesystem::path path(value);
        if (path.is_absolute() && std::filesystem::is_regular_file(path, error)) return path;
    }
    const auto sibling = executable().parent_path() / name;
    if (sibling.is_absolute() && std::filesystem::is_regular_file(sibling, error)) return sibling;
    return {};
}

inline std::wstring quote(std::wstring_view value) {
    std::wstring result(1, L'"');
    std::size_t slashes = 0;
    for (const wchar_t ch : value) {
        if (ch == L'\\') { ++slashes; continue; }
        result.append(ch == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        result += ch;
        slashes = 0;
    }
    result.append(slashes * 2, L'\\');
    return result + L'"';
}

inline bool launch(const std::filesystem::path& application, std::span<const std::wstring> args,
                   HANDLE inherited = nullptr, HANDLE* startedProcess = nullptr) {
    if (!application.is_absolute()) return false;
    auto command = quote(application.native());
    for (const auto& arg : args) {
        command += L' ';
        command += quote(arg);
    }
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(STARTUPINFOW);
    std::unique_ptr<std::byte[]> attributes;
    if (inherited) {
        SIZE_T bytes{};
        InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
        if (!bytes) return false;
        attributes = std::make_unique<std::byte[]>(bytes);
        startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.get());
        if (!InitializeProcThreadAttributeList(startup.lpAttributeList,1,0,&bytes)) return false;
        startup.StartupInfo.cb = sizeof(startup);
    }
    struct AttributeList {
        LPPROC_THREAD_ATTRIBUTE_LIST value;
        ~AttributeList() { if (value) DeleteProcThreadAttributeList(value); }
    } cleanup{startup.lpAttributeList};
    if (inherited && !UpdateProcThreadAttribute(startup.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        &inherited,sizeof(inherited),nullptr,nullptr)) return false;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(application.c_str(),command.data(),nullptr,nullptr,inherited != nullptr,
                        inherited ? EXTENDED_STARTUPINFO_PRESENT : 0,nullptr,nullptr,
                        &startup.StartupInfo,&process)) return false;
    CloseHandle(process.hThread);
    if (startedProcess) *startedProcess = process.hProcess;
    else CloseHandle(process.hProcess);
    return true;
}
}
