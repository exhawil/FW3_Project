#include "storage_cleanup.hpp"

#include <shellapi.h>
#include <shlobj.h>
#include <shlguid.h>
#include <propkey.h>
#include <wrl/client.h>
#include <algorithm>
#include <map>
#include <memory>
#include <set>

namespace sysinfo {
namespace {

using Microsoft::WRL::ComPtr;
constexpr ULONGLONG day = 24ULL * 60 * 60 * 10000000;
constexpr unsigned temp_days = 7, diagnostic_days = 14;
constexpr PROPERTYKEY deleted_date{PSGUID_DISPLACED, PID_DISPLACED_DATE};
constexpr PROPERTYKEY deleted_from{PSGUID_DISPLACED, PID_DISPLACED_FROM};
constexpr PROPERTYKEY shell_size = INIT_PKEY_Size;
constexpr DWORD skipped_attributes = FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE;
constexpr DWORD protected_files = FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_SYSTEM;

struct Location {
    fs::path path;
    StorageKind kind;
    unsigned days;
    bool recursive;
};

ULONGLONG now() {
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    return filetime_value(time);
}

bool old_enough(ULONGLONG time, ULONGLONG current, unsigned days) {
    return time && time <= current && current - time >= days * day;
}

std::vector<Location> locations(std::vector<Text>& warnings) {
    std::vector<Location> result;
    const auto add = [&](const GUID& id, const auto& add_children) {
        try { add_children(fs::path(known_folder(id))); }
        catch (const Failure& error) { warnings.push_back(error.message); }
    };
    add(FOLDERID_LocalAppData, [&](const fs::path& base) {
        result.push_back({base / L"Temp", StorageKind::temporary, temp_days, true});
        result.push_back({base / L"CrashDumps", StorageKind::diagnostics, diagnostic_days, false});
        result.push_back({base / L"Microsoft\\Windows\\WER\\ReportArchive", StorageKind::diagnostics, diagnostic_days, true});
    });
    add(FOLDERID_ProgramData, [&](const fs::path& base) {
        result.push_back({base / L"Microsoft\\Windows\\WER\\ReportArchive", StorageKind::diagnostics, diagnostic_days, true});
    });
    add(FOLDERID_Windows, [&](const fs::path& base) {
        result.push_back({base / L"Temp", StorageKind::temporary, temp_days, true});
        result.push_back({base / L"Minidump", StorageKind::diagnostics, diagnostic_days, false});
        result.push_back({base / L"MEMORY.DMP", StorageKind::diagnostics, diagnostic_days, false});
    });
    return result;
}

bool matches_kind(const fs::path& path, StorageKind kind) {
    const auto ext = path.extension().native();
    if (kind == StorageKind::temporary) return equal(ext, L".tmp") || equal(ext, L".temp");
    return equal(ext, L".wer") || equal(ext, L".dmp") || equal(ext, L".mdmp") ||
           equal(ext, L".hdmp") || equal(ext, L".cab");
}

bool belongs_to(const fs::path& path, const Location& location) {
    if (equal(location.path.filename().native(), L"MEMORY.DMP")) return equal(path.native(), location.path.native());
    if (!location.recursive) return equal(path.parent_path().native(), location.path.native());
    const View value(path.native()), root(location.path.native());
    return value.size() > root.size() && value[root.size()] == L'\\' && equal(value.substr(0, root.size()), root);
}

Text extended_path(const fs::path& path) { return L"\\\\?\\" + path.native(); }

bool plain_directory(const fs::path& directory) {
    auto current = directory.root_path();
    const auto& root = current.native();
    if (root.size() != 3 || root[1] != L':' || root[2] != L'\\' ||
        GetDriveTypeW(root.c_str()) != DRIVE_FIXED) return false;
    for (const auto& part : directory.relative_path()) {
        current /= part;
        const DWORD attributes = GetFileAttributesW(extended_path(current).c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const DWORD code = GetLastError();
            if (!absent(code)) win_fail(L"Read cleanup folder attributes", code);
            return false;
        }
        if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & skipped_attributes)) return false;
    }
    return true;
}

Handle open_file(const fs::path& path) {
    const auto expected = extended_path(path);
    Handle file(CreateFileW(expected.c_str(), DELETE | FILE_READ_ATTRIBUTES, 0, nullptr, OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file) win_fail(L"Open cleanup file");
    Text actual(expected.size() + 1, L'\0');
    const DWORD length = GetFinalPathNameByHandleW(file.get(), actual.data(), static_cast<DWORD>(actual.size()), 0);
    if (!length) win_fail(L"Verify cleanup file path");
    if (length >= actual.size() || !equal(View(actual.data(), length), expected))
        fail(L"Cleanup file is reached through a redirected path.", ERROR_INVALID_DATA);
    return file;
}

struct FileSnapshot {
    ULONGLONG size, date, volume, id;
};

std::optional<FileSnapshot> snapshot(HANDLE file) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info)) win_fail(L"Inspect cleanup file");
    if ((info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | protected_files | skipped_attributes)) ||
        info.nNumberOfLinks != 1) return {};
    return FileSnapshot{(static_cast<ULONGLONG>(info.nFileSizeHigh) << 32) | info.nFileSizeLow,
        std::max(filetime_value(info.ftCreationTime), filetime_value(info.ftLastWriteTime)), info.dwVolumeSerialNumber,
        (static_cast<ULONGLONG>(info.nFileIndexHigh) << 32) | info.nFileIndexLow};
}

Text file_id(const fs::path& path, const FileSnapshot& info) {
    return L"file:" + std::to_wstring(info.volume) + L":" + std::to_wstring(info.id) + L":" + path.native();
}

void scan_files(const Location& location, StorageScan& result, ULONGLONG current, std::stop_token cancellation) {
    size_t inaccessible_folders = 0;
    Text first_inaccessible_folder;
    const auto folder_warning = [&](const fs::path& path, DWORD code, View message = {}) {
        if (code == ERROR_ACCESS_DENIED) {
            if (inaccessible_folders++ == 0) first_inaccessible_folder = path.native();
            return;
        }
        auto warning = path.native() + L": ";
        if (!message.empty()) warning += Text(message) + L" ";
        warning += L"(" + number(code) + L")";
        result.warnings.push_back(std::move(warning));
    };
    const auto add = [&](const fs::path& path) {
        if (!matches_kind(path, location.kind)) return;
        try {
            const auto file = open_file(path);
            const auto info = snapshot(file.get());
            if (info && old_enough(info->date, current, location.days))
                result.entries.push_back({location.kind, file_id(path, *info), path.filename().native(),
                                          path.native(), info->size, info->date});
        } catch (const Failure& error) {
            if (!absent(error.code) && error.code != ERROR_SHARING_VIOLATION &&
                error.code != ERROR_LOCK_VIOLATION && error.code != ERROR_ACCESS_DENIED)
                result.warnings.push_back(path.native() + L": " + error.message + L" (" + number(error.code) + L")");
        }
    };
    if (equal(location.path.filename().native(), L"MEMORY.DMP")) {
        if (plain_directory(location.path.parent_path())) add(location.path);
        return;
    }
    std::vector<fs::path> pending{location.path};
    while (!pending.empty()) {
        if (cancellation.stop_requested()) fail(L"Storage scan cancelled.", ERROR_CANCELLED);
        auto path = std::move(pending.back());
        pending.pop_back();
        try {
            if (!plain_directory(path)) continue;
        } catch (const Failure& error) {
            folder_warning(path, error.code, error.message);
            continue;
        }
        WIN32_FIND_DATAW data{};
        HANDLE search = FindFirstFileExW((extended_path(path) + L"\\*").c_str(), FindExInfoBasic,
                                         &data, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (search == INVALID_HANDLE_VALUE) {
            const DWORD code = GetLastError();
            if (!absent(code)) folder_warning(path, code);
            continue;
        }
        struct Guard { HANDLE value; ~Guard() { FindClose(value); } } guard{search};
        do {
            if (cancellation.stop_requested()) fail(L"Storage scan cancelled.", ERROR_CANCELLED);
            const View name(data.cFileName);
            if (name == L"." || name == L".." || (data.dwFileAttributes & skipped_attributes)) continue;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (location.recursive) pending.push_back(path / name);
            } else if (!(data.dwFileAttributes & protected_files) &&
                       old_enough(std::max(filetime_value(data.ftCreationTime), filetime_value(data.ftLastWriteTime)),
                                  current, location.days)) add(path / name);
        } while (FindNextFileW(search, &data));
        const DWORD code = GetLastError();
        if (code != ERROR_NO_MORE_FILES) folder_warning(path, code);
    }
    if (inaccessible_folders) {
        auto warning = location.path.native() + L": Access denied for " + std::to_wstring(inaccessible_folders) +
            L" folder(s) (" + number(ERROR_ACCESS_DENIED) + L")";
        if (!equal(location.path.native(), first_inaccessible_folder)) warning += L". Example: " + first_inaccessible_folder;
        result.warnings.push_back(std::move(warning));
    }
}

Text shell_name(IShellItem& item, SIGDN kind) {
    PWSTR value = nullptr;
    const auto hr = item.GetDisplayName(kind, &value);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(value, CoTaskMemFree);
    return SUCCEEDED(hr) && value ? Text(value) : Text{};
}

template<class Visit>
void visit_recycle_bin(Visit visit, std::stop_token cancellation = {}) {
    ComPtr<IShellItem> bin;
    check_hresult(SHGetKnownFolderItem(FOLDERID_RecycleBinFolder, KF_FLAG_DEFAULT, nullptr,
                                      IID_PPV_ARGS(&bin)), L"Open Recycle Bin");
    ComPtr<IEnumShellItems> enumerator;
    check_hresult(bin->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&enumerator)), L"Enumerate Recycle Bin");
    for (;;) {
        if (cancellation.stop_requested()) fail(L"Storage scan cancelled.", ERROR_CANCELLED);
        ComPtr<IShellItem> shell_item;
        const auto hr = enumerator->Next(1, &shell_item, nullptr);
        if (hr == S_FALSE) break;
        check_hresult(hr, L"Read Recycle Bin item");
        auto id = shell_name(*shell_item.Get(), SIGDN_DESKTOPABSOLUTEPARSING);
        if (id.empty()) continue;
        auto name = shell_name(*shell_item.Get(), SIGDN_NORMALDISPLAY);
        if (const fs::path displayed(name); displayed.is_absolute() && displayed.has_filename())
            name = displayed.filename().native();
        if (name.empty()) name = id;
        Text location;
        std::optional<ULONGLONG> bytes;
        FILETIME date{};
        ComPtr<IShellItem2> details;
        if (SUCCEEDED(shell_item.As(&details))) {
            ULONGLONG size = 0;
            PWSTR original = nullptr;
            if (SUCCEEDED(details->GetUInt64(shell_size, &size))) bytes = size;
            (void)details->GetFileTime(deleted_date, &date);
            if (SUCCEEDED(details->GetString(deleted_from, &original)) && original) location = original;
            CoTaskMemFree(original);
        }
        visit(StorageItem{StorageKind::recycle, L"recycle:" + id, std::move(name), std::move(location),
                          bytes, filetime_value(date)}, std::move(shell_item));
    }
}

void delete_file(const StorageItem& entry, const std::vector<Location>& roots) {
    const fs::path path(entry.location);
    const auto root = std::ranges::find_if(roots, [&](const Location& allowed) {
        return entry.kind == allowed.kind && belongs_to(path, allowed);
    });
    if (root == roots.end() || path != path.lexically_normal() || !matches_kind(path, entry.kind) ||
        !plain_directory(path.parent_path()))
        fail(L"File is outside the supported cleanup locations.", ERROR_INVALID_DATA);
    auto file = open_file(path);
    const auto info = snapshot(file.get());
    if (!info || info->date != entry.date || info->size != entry.bytes ||
        !equal(entry.id, file_id(path, *info)) || !old_enough(info->date, now(), root->days))
        fail(L"File changed since the scan.", ERROR_RETRY);
    FILE_DISPOSITION_INFO deletion{TRUE};
    if (!SetFileInformationByHandle(file.get(), FileDispositionInfo, &deletion, sizeof(deletion)))
        win_fail(L"Delete cleanup file");
}

void delete_recycle_item(IShellItem* item) {
    ComPtr<IFileOperation> operation;
    check_hresult(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&operation)), L"Open Recycle Bin cleanup");
    check_hresult(operation->SetOperationFlags(FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOFX_EARLYFAILURE),
                  L"Configure Recycle Bin cleanup");
    check_hresult(operation->DeleteItem(item, nullptr), L"Queue selected Recycle Bin item");
    check_hresult(operation->PerformOperations(), L"Delete selected Recycle Bin item");
    BOOL aborted{};
    check_hresult(operation->GetAnyOperationsAborted(&aborted), L"Verify Recycle Bin deletion");
    if (aborted) fail(L"The Recycle Bin deletion was cancelled.", ERROR_CANCELLED);
}

void clean_recycle(const std::map<Text, const StorageItem*, OrdinalLess>& selected, CleanupResult& result) {
    Com com;
    std::set<Text, OrdinalLess> found, attempted;
    std::map<Text, std::pair<StorageItem, ComPtr<IShellItem>>, OrdinalLess> matching;
    visit_recycle_bin([&](StorageItem current, ComPtr<IShellItem> shell_item) {
        if (!selected.contains(current.id)) return;
        const Text id = current.id;
        matching.try_emplace(id, std::move(current), std::move(shell_item));
    });
    for (const auto& [id, entry] : selected) {
        try {
            const auto match = matching.find(id);
            if (match == matching.end() || match->second.first.date != entry->date ||
                match->second.first.bytes != entry->bytes || !equal(match->second.first.location, entry->location))
                fail(L"Recycle Bin item changed since the scan.", ERROR_RETRY);
            delete_recycle_item(match->second.second.Get());
            attempted.insert(id);
        } catch (const Failure& error) {
            result.errors.push_back(entry->name + L": " + error.message);
        }
    }
    if (attempted.empty()) return;
    visit_recycle_bin([&](const StorageItem& current, const ComPtr<IShellItem>&) {
        if (attempted.contains(current.id)) found.insert(current.id);
    });
    for (const auto& id : attempted) {
        if (found.contains(id)) result.errors.push_back(selected.at(id)->name + L": The item is still in the Recycle Bin.");
        else ++result.changed;
    }
}

} // namespace

View storage_kind_name(StorageKind kind) {
    switch (kind) {
    case StorageKind::temporary: return L"temporary";
    case StorageKind::diagnostics: return L"diagnostics";
    case StorageKind::recycle: return L"recycle-bin";
    }
    return {};
}

StorageScan scan_storage(std::stop_token cancellation) {
    StorageScan result;
    const auto current = now();
    for (const auto& location : locations(result.warnings)) {
        if (cancellation.stop_requested()) fail(L"Storage scan cancelled.", ERROR_CANCELLED);
        try { scan_files(location, result, current, cancellation); }
        catch (const Failure& error) {
            if (error.code == ERROR_CANCELLED) throw;
            result.warnings.push_back(location.path.native() + L": " + error.message);
        }
    }
    try {
        Com com;
        visit_recycle_bin([&](StorageItem item, const ComPtr<IShellItem>&) {
            result.entries.push_back(std::move(item));
        }, cancellation);
    } catch (const Failure& error) {
        if (error.code == ERROR_CANCELLED) throw;
        result.warnings.push_back(error.message);
    }
    std::ranges::sort(result.entries, [](const auto& a, const auto& b) {
        if (a.kind != b.kind) return a.kind < b.kind;
        if (a.bytes != b.bytes) return a.bytes > b.bytes;
        return OrdinalLess{}(a.id, b.id);
    });
    return result;
}

CleanupResult clean_storage(std::span<const StorageItem> selection) {
    CleanupResult result;
    if (selection.empty()) return result;
    const auto roots = locations(result.errors);
    std::map<Text, const StorageItem*, OrdinalLess> recycle;
    for (const auto& entry : selection) {
        if (entry.kind == StorageKind::recycle) {
            recycle.try_emplace(entry.id, &entry);
            continue;
        }
        try {
            delete_file(entry, roots);
            ++result.changed;
        } catch (const Failure& error) {
            result.errors.push_back(entry.location + L": " + error.message);
        }
    }
    if (!recycle.empty()) {
        try { clean_recycle(recycle, result); }
        catch (const Failure& error) { result.errors.push_back(error.message); }
    }
    return result;
}

} // namespace sysinfo
