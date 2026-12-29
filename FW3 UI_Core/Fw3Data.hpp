#pragma once

#include <windows.h>
#include <shlobj.h>
#include <cstddef>
#include <cstring>
#include <functional>
#include <string_view>
#include <filesystem>
#include <memory>
#include <new>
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

namespace detail {
inline bool read_file(const std::filesystem::path& path, void* data, DWORD& bytes) noexcept {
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
}

// Hashes are only hints for avoiding reads of known-changing values.
// Always confirm a potential match against the actual file, including its length.
inline bool unchanged(const std::filesystem::path& path, const void* data, DWORD bytes) noexcept {
    std::byte previous[1024];
    if (bytes > sizeof(previous)) return false;
    struct Hint { size_t id, value; };
    static thread_local Hint hints[16]{};
    const auto id = std::hash<std::wstring_view>{}(path.native());
    auto& hint = hints[(id ^ (id >> 8)) % std::size(hints)];
    const auto value = bytes ? std::hash<std::string_view>{}({static_cast<const char*>(data), bytes}) : 0;
    const bool compare = hint.id != id || hint.value == value;
    hint = {id, value};
    DWORD length = bytes;
    return compare && read_file(path, previous, length) && length == bytes &&
           (!bytes || std::memcmp(previous, data, bytes) == 0);
}
} // namespace detail

inline bool read(const wchar_t* group, const wchar_t* name, void* data, DWORD& bytes) noexcept {
    if (!group || !name) return false;
    try {
        const auto folder = directory(group);
        if (folder.empty()) return false;
        const auto path = folder / (std::wstring(name) + L".bin");
        return detail::read_file(path, data, bytes);
    } catch (...) { return false; }
}

namespace detail {
// A reader can share deletion and still prevent MoveFileEx from replacing the file.
// Require delete sharing and exclude active writers before publishing a new snapshot.
inline bool replace_shared_snapshot(const std::filesystem::path& temporary,
                                    const std::filesystem::path& path) noexcept {
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_REPARSE_POINT)))
        return false;
    const auto& name = path.native();
    if (!path.is_absolute() || name.size() > 32767) return false;
    const DWORD length = static_cast<DWORD>(name.size() * sizeof(wchar_t));
    const DWORD size = sizeof(FILE_RENAME_INFO) + length;
    std::unique_ptr<unsigned char[]> buffer(new (std::nothrow) unsigned char[size]{});
    if (!buffer) return false;
    auto* info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.get());
    info->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
    info->FileNameLength = length;
    std::memcpy(info->FileName,name.data(),length);
    const HANDLE snapshot = CreateFileW(path.c_str(),DELETE,FILE_SHARE_READ | FILE_SHARE_DELETE,
                                        nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    const HANDLE source = CreateFileW(temporary.c_str(),DELETE,0,nullptr,OPEN_EXISTING,
                                      FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    bool replaced = false;
    if (source != INVALID_HANDLE_VALUE) {
        replaced = SetFileInformationByHandle(source,FileRenameInfoEx,info,size) != FALSE;
        CloseHandle(source);
    }
    CloseHandle(snapshot);
    return replaced;
}
} // namespace detail

inline bool write_file_atomic(const std::filesystem::path& path,const void* data,DWORD bytes) noexcept {
    if (!data && bytes) return false;
    try {
        GUID id{};
        wchar_t name[39]{};
        if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, 39)) return false;
        const auto temporary = path.parent_path() / (std::wstring(L".fw3-") + name + L".tmp");
        const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                                        FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        // Keep incomplete writes delete-pending even if the process exits inside WriteFile.
        FILE_DISPOSITION_INFO disposition{TRUE};
        const bool guarded = SetFileInformationByHandle(file, FileDispositionInfo, &disposition,
                                                         sizeof(disposition)) != FALSE;
        DWORD written{};
        bool complete = WriteFile(file, data, bytes, &written, nullptr) && written == bytes;
        if (complete && guarded) {
            disposition.DeleteFile = FALSE;
            complete = SetFileInformationByHandle(file, FileDispositionInfo, &disposition,
                                                  sizeof(disposition)) != FALSE;
        }
        const bool closed = CloseHandle(file) != FALSE;
        if (guarded && !complete) return false;
        if (complete && closed) {
            if (MoveFileExW(temporary.c_str(), path.c_str(),
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
            if (GetLastError() == ERROR_ACCESS_DENIED && detail::replace_shared_snapshot(temporary,path))
                return true;
        }
        DeleteFileW(temporary.c_str());
        return false;
    } catch (...) { return false; }
}

inline bool write(const wchar_t* group, const wchar_t* name, const void* data, DWORD bytes) noexcept {
    if (!group || !name || (!data && bytes)) return false;
    try {
        const auto folder = directory(group);
        if (folder.empty()) return false;
        const auto path = folder / (std::wstring(name) + L".bin");
        if (detail::unchanged(path, data, bytes)) return true;
        if (GetFileAttributesW(folder.c_str()) == INVALID_FILE_ATTRIBUTES) {
            std::error_code error;
            std::filesystem::create_directories(folder, error);
            if (error) return false;
        }
        return write_file_atomic(path,data,bytes);
    } catch (...) { return false; }
}

}
