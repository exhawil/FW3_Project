#pragma once

#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <memory>
#include <string>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")

namespace fw3::data {

inline std::filesystem::path directory(const wchar_t* group) {
    static const auto root = [] {
        PWSTR value = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, KF_FLAG_DONT_VERIFY, nullptr, &value)))
            return std::filesystem::path{};
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(value, CoTaskMemFree);
        return std::filesystem::path(path.get()) / L"FW3 Data";
    }();
    return !group || root.empty() ? std::filesystem::path{} : root / group;
}

inline bool read(const wchar_t* group, const wchar_t* name, void* data, DWORD& bytes) noexcept {
    try {
        const auto folder = directory(group);
        if (folder.empty()) return false;
        const auto path = folder / (std::wstring(name) + L".bin");
        const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER size{};
        const bool sized = GetFileSizeEx(file, &size) && size.QuadPart >= 0 && size.QuadPart <= MAXDWORD;
        const auto length = sized ? static_cast<DWORD>(size.QuadPart) : 0;
        DWORD received{};
        const bool ok = sized && (!data || (length <= bytes && ReadFile(file, data, length, &received, nullptr)
                                             && received == length));
        CloseHandle(file);
        if (ok) bytes = length;
        return ok;
    } catch (...) { return false; }
}

inline bool write_file_atomic(const std::filesystem::path& path,const void* data,DWORD bytes) noexcept {
    try {
        static volatile LONG counter = 0;
        auto temporary = path;
        temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L"." +
                     std::to_wstring(GetTickCount64()) + L"." +
                     std::to_wstring(InterlockedIncrement(&counter)) + L".tmp";
        const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                        FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD written{};
        const bool complete = WriteFile(file, data, bytes, &written, nullptr) && written == bytes;
        CloseHandle(file);
        if (complete && MoveFileExW(temporary.c_str(), path.c_str(),
                                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
        DeleteFileW(temporary.c_str());
        return false;
    } catch (...) { return false; }
}

inline bool write(const wchar_t* group, const wchar_t* name, const void* data, DWORD bytes) noexcept {
    try {
        const auto folder = directory(group);
        if (folder.empty()) return false;
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        if (error) return false;
        const auto path = folder / (std::wstring(name) + L".bin");
        return write_file_atomic(path,data,bytes);
    } catch (...) { return false; }
}

}
