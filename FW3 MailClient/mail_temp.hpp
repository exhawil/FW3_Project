#pragma once

#include <windows.h>
#include <filesystem>
#include <memory>
#include <stop_token>

namespace mail::temporary_attachments {
namespace fs = std::filesystem;

inline constexpr auto markerName = L".fw3-original-attachment";
inline constexpr ULONGLONG retention = 7ULL * 24 * 60 * 60 * 10'000'000;

using Handle = std::unique_ptr<void,decltype(&CloseHandle)>;

inline Handle open(const fs::path& path,DWORD access,DWORD sharing,DWORD creation,DWORD flags) {
    const auto handle = CreateFileW(path.c_str(),access,sharing,nullptr,creation,flags,nullptr);
    return Handle(handle == INVALID_HANDLE_VALUE ? nullptr : handle,CloseHandle);
}

inline bool information(HANDLE handle,BY_HANDLE_FILE_INFORMATION& info,bool directory = false) {
    if (!handle || !GetFileInformationByHandle(handle,&info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    return ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) == directory;
}

inline ULONGLONG ticks(FILETIME time) {
    return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

inline void mark(const fs::path& file) {
    auto source = open(file,FILE_READ_ATTRIBUTES,FILE_SHARE_READ,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT);
    BY_HANDLE_FILE_INFORMATION original{};
    if (!information(source.get(),original)) return;
    auto marker = open(file.parent_path()/markerName,GENERIC_WRITE,0,CREATE_NEW,FILE_ATTRIBUTE_HIDDEN);
    DWORD written{};
    if (marker) WriteFile(marker.get(),&original,sizeof(original),&written,nullptr);
}

inline void clean(const fs::path& root,FILETIME now,std::stop_token stop = {}) {
    const auto directoryFlags = FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT;
    auto base = open(root,FILE_READ_ATTRIBUTES,FILE_SHARE_READ | FILE_SHARE_WRITE,OPEN_EXISTING,directoryFlags);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!information(base.get(),info,true)) return;
    std::error_code error;
    for (fs::directory_iterator dir(root,error),end; !error && dir != end && !stop.stop_requested(); dir.increment(error)) {
        const auto folder = dir->path();
        const auto hash = folder.filename().native();
        if (hash.size() != 32 || hash.find_first_not_of(L"0123456789abcdef") != hash.npos) continue;
        auto child = open(folder,FILE_READ_ATTRIBUTES,FILE_SHARE_READ | FILE_SHARE_WRITE,OPEN_EXISTING,directoryFlags);
        if (!information(child.get(),info,true)) continue;
        const auto markerPath = folder/markerName;
        auto marker = open(markerPath,GENERIC_READ,FILE_SHARE_READ,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT);
        BY_HANDLE_FILE_INFORMATION original{};
        DWORD bytes{};
        if (!information(marker.get(),info) || info.nFileSizeHigh || info.nFileSizeLow != sizeof(original) ||
            !ReadFile(marker.get(),&original,sizeof(original),&bytes,nullptr) || bytes != sizeof(original)) continue;
        const auto created = ticks(info.ftCreationTime);
        if (ticks(now) < created || ticks(now)-created < retention) continue;
        std::error_code listError;
        bool removed = false;
        for (fs::directory_iterator item(folder,listError); !listError && item != end; item.increment(listError)) {
            if (item->path() == markerPath) continue;
            auto file = open(item->path(),FILE_READ_ATTRIBUTES | DELETE,0,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT);
            BY_HANDLE_FILE_INFORMATION current{};
            if (!information(file.get(),current) || current.dwVolumeSerialNumber != original.dwVolumeSerialNumber ||
                (current.nFileIndexHigh == 0 && current.nFileIndexLow == 0) ||
                current.nFileIndexHigh != original.nFileIndexHigh || current.nFileIndexLow != original.nFileIndexLow ||
                current.nFileSizeHigh != original.nFileSizeHigh || current.nFileSizeLow != original.nFileSizeLow ||
                ticks(current.ftCreationTime) != ticks(original.ftCreationTime) ||
                ticks(current.ftLastWriteTime) != ticks(original.ftLastWriteTime)) continue;
            FILE_DISPOSITION_INFO disposition{TRUE};
            removed = SetFileInformationByHandle(file.get(),FileDispositionInfo,&disposition,sizeof(disposition)) != FALSE;
            break;
        }
        if (removed) {
            marker.reset();
            DeleteFileW(markerPath.c_str());
            child.reset();
            RemoveDirectoryW(folder.c_str());
        }
    }
}
}
