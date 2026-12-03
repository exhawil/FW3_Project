#include "recent.hpp"
#include "Fw3Data.hpp"

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <fstream>
#include <stdexcept>

namespace fw3::text {
namespace {
namespace fs = std::filesystem;
constexpr wchar_t appData[] = L"FW3 TextView";
constexpr wchar_t historyName[] = L"RecentFiles";
constexpr wchar_t archiveLogName[] = L"ArchiveLog.tsv";
constexpr std::wstring_view header = L"FW3RECENT1\n";
constexpr size_t maximumEntries = 100;
constexpr size_t maximumPath = 32767;

struct HistoryLock {
    HANDLE handle;
    bool acquired{};
    explicit HistoryLock(const wchar_t* name, DWORD timeout) : handle(CreateMutexW(nullptr, FALSE, name)) {
        if (!handle) return;
        const auto result = WaitForSingleObject(handle, timeout);
        acquired = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    ~HistoryLock() {
        if (!handle) return;
        if (acquired) ReleaseMutex(handle);
        CloseHandle(handle);
    }
};

[[noreturn]] void file_error(DWORD error, const char* operation) {
    throw std::system_error(static_cast<int>(error), std::system_category(), operation);
}

void record_archive(const fs::path& root, const fs::path& source, const fs::path& destination) {
    SYSTEMTIME now{};
    GetSystemTime(&now);
    wchar_t timestamp[32]{};
    std::swprintf(timestamp, ARRAYSIZE(timestamp), L"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
                  unsigned(now.wYear), unsigned(now.wMonth), unsigned(now.wDay), unsigned(now.wHour),
                  unsigned(now.wMinute), unsigned(now.wSecond), unsigned(now.wMilliseconds));
    const auto row = std::wstring(timestamp) + L'\t' + source.native() + L'\t' + destination.native() + L"\r\n";
    const auto units = static_cast<int>(row.size());
    const auto length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, row.data(), units, nullptr, 0, nullptr, nullptr);
    if (!length) file_error(GetLastError(), "Could not encode the archive log");
    std::string entry(static_cast<size_t>(length), '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, row.data(), units, entry.data(), length, nullptr, nullptr))
        file_error(GetLastError(), "Could not encode the archive log");

    HistoryLock lock(L"Local\\FW3TextView.ArchiveLog", 3000);
    if (!lock.acquired) throw std::runtime_error("Could not lock the archive log.");
    struct LogFile {
        HANDLE handle;
        ~LogFile() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    } file{CreateFileW((root / archiveLogName).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (file.handle == INVALID_HANDLE_VALUE) file_error(GetLastError(), "Could not open the archive log");
    LARGE_INTEGER offset{}, start{};
    if (!SetFilePointerEx(file.handle, offset, &start, FILE_END))
        file_error(GetLastError(), "Could not seek in the archive log");
    if (!start.QuadPart) entry.insert(0, "saved_at_utc\tsource_path\tarchive_path\r\n");
    DWORD written{};
    const bool wrote = WriteFile(file.handle, entry.data(), static_cast<DWORD>(entry.size()), &written, nullptr);
    const DWORD writeError = !wrote ? GetLastError() : written != entry.size() ? ERROR_WRITE_FAULT : ERROR_SUCCESS;
    if (!writeError && FlushFileBuffers(file.handle)) return;
    const auto error = writeError ? writeError : GetLastError();
    if (SetFilePointerEx(file.handle, start, nullptr, FILE_BEGIN)) SetEndOfFile(file.handle);
    file_error(error, "Could not save the archive log");
}
} // namespace

RecentFiles read_recent_files() {
    DWORD bytes{};
    if (!data::read(appData, historyName, nullptr, bytes) ||
        bytes % sizeof(wchar_t) || bytes > (header.size() + maximumEntries * (maximumPath + 1)) * sizeof(wchar_t))
        return {};
    std::wstring storage(bytes / sizeof(wchar_t), L'\0');
    if (!bytes || !data::read(appData, historyName, storage.data(), bytes)) return {};
    std::wstring_view text(storage.data(), bytes / sizeof(wchar_t));
    if (!text.starts_with(header)) return {};
    text.remove_prefix(header.size());
    RecentFiles result;
    while (!text.empty() && result.size() < maximumEntries) {
        const auto end = text.find(L'\0');
        if (end == text.npos || !end || end > maximumPath) break;
        auto path = fs::path(text.substr(0, end));
        if (path.is_absolute() && path.has_filename()) result.push_back(std::move(path));
        text.remove_prefix(end + 1);
    }
    return result;
}

RecentFiles remember_recent_file(const fs::path& path) {
    HistoryLock lock(L"Local\\FW3TextView.RecentFiles", 500);
    if (!lock.acquired) throw std::runtime_error("Could not lock file history.");
    auto files = read_recent_files();
    if (!path.is_absolute() || !path.has_filename() || path.native().size() > maximumPath) return files;
    if (!files.empty() && files.front() == path) return files;
    const auto& name = path.native();
    std::erase_if(files, [&](const auto& saved) {
        const auto& other = saved.native();
        return CompareStringOrdinal(name.data(), static_cast<int>(name.size()), other.data(),
                                    static_cast<int>(other.size()), TRUE) == CSTR_EQUAL;
    });
    files.insert(files.begin(), path);
    if (files.size() > maximumEntries) files.resize(maximumEntries);
    std::wstring storage(header);
    for (const auto& file : files) {
        storage += file.native();
        storage += L'\0';
    }
    if (!data::write(appData, historyName, storage.data(), static_cast<DWORD>(storage.size() * sizeof(wchar_t))))
        throw std::runtime_error("Could not save file history.");
    return files;
}

HistoryEntries history_details(RecentFiles files, std::stop_token stop) {
    HistoryEntries result;
    result.reserve(files.size());
    for (auto& path : files) {
        if (stop.stop_requested()) break;
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        const auto ok = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes);
        result.push_back({std::move(path), {}, ok ? attributes.ftLastWriteTime : FILETIME{}});
    }
    return result;
}

HistoryEntries read_archive_entries(std::stop_token stop) {
    const auto root = data::directory(appData);
    if (root.empty()) return {};
    const auto file = root / archiveLogName;
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        std::error_code error;
        if (fs::exists(file, error) || error) throw std::runtime_error("Could not read the archive log.");
        return {};
    }
    const auto decode = [](std::string_view text) -> fs::path {
        if (text.empty() || text.size() > maximumPath * 4 || text.find('\0') != text.npos) return {};
        const int bytes = static_cast<int>(text.size());
        const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), bytes, nullptr, 0);
        if (!count) return {};
        std::wstring path(count, L'\0');
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), bytes, path.data(), count)) return {};
        return fs::path(std::move(path));
    };
    HistoryEntries entries;
    std::string line;
    while (!stop.stop_requested() && std::getline(input, line)) {
        if (input.eof()) break; // Ignore a partially written final record.
        if (line.ends_with('\r')) line.pop_back();
        constexpr size_t timestampLength = 24;
        if (line.size() <= timestampLength || line[timestampLength] != '\t' || line[timestampLength - 1] != 'Z') continue;
        const auto secondTab = line.find('\t', timestampLength + 1);
        if (secondTab == line.npos || line.find('\t', secondTab + 1) != line.npos) continue;
        SYSTEMTIME utc{};
        if (sscanf_s(line.c_str(), "%4hu-%2hu-%2huT%2hu:%2hu:%2hu.%3hu",
                     &utc.wYear, &utc.wMonth, &utc.wDay, &utc.wHour, &utc.wMinute, &utc.wSecond,
                     &utc.wMilliseconds) != 7) continue;
        FILETIME saved{};
        if (!SystemTimeToFileTime(&utc, &saved)) continue;
        const std::string_view row(line);
        auto source = decode(row.substr(timestampLength + 1, secondTab - timestampLength - 1));
        auto copy = decode(row.substr(secondTab + 1));
        if (source.is_absolute() && source.has_filename() && copy.is_absolute() && copy.has_filename())
            entries.push_back({std::move(source), std::move(copy), saved});
    }
    if (input.bad()) throw std::runtime_error("Could not read the archive log.");
    std::reverse(entries.begin(), entries.end());
    return entries;
}

fs::path archive_file(const fs::path& path) {
    if (!path.has_filename()) throw std::invalid_argument("A file path is required.");
    const auto root = data::directory(appData);
    if (root.empty()) throw std::runtime_error("Could not locate the app data folder.");
    const auto archive = root / L"Archive";
    fs::create_directories(archive);
    GUID guid{};
    wchar_t copyId[40]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, copyId, ARRAYSIZE(copyId)))
        throw std::runtime_error("Could not identify the archive copy.");
    auto temporary = archive / (std::wstring(copyId) + L".tmp");
    if (!CopyFileW(path.c_str(), temporary.c_str(), TRUE)) {
        const auto error = GetLastError();
        if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS) {
            SetFileAttributesW(temporary.c_str(), FILE_ATTRIBUTE_NORMAL);
            DeleteFileW(temporary.c_str());
        }
        file_error(error, "Could not copy the file");
    }
    struct Cleanup {
        fs::path& path;
        ~Cleanup() {
            if (path.empty()) return;
            SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
            DeleteFileW(path.c_str());
        }
    } cleanup{temporary};
    const auto name = path.filename();
    auto destination = archive / name;
    fs::path duplicateFolder;
    if (!MoveFileExW(temporary.c_str(), destination.c_str(), 0)) {
        const auto error = GetLastError();
        if (GetFileAttributesW(destination.c_str()) == INVALID_FILE_ATTRIBUTES)
            file_error(error, "Could not save the archive copy");
        // Preserve the full original filename even when a different copy already uses it.
        duplicateFolder = archive / copyId;
        if (!CreateDirectoryW(duplicateFolder.c_str(), nullptr))
            file_error(GetLastError(), "Could not create an archive folder");
        destination = duplicateFolder / name;
        if (!MoveFileExW(temporary.c_str(), destination.c_str(), 0)) {
            const auto moveError = GetLastError();
            RemoveDirectoryW(duplicateFolder.c_str());
            file_error(moveError, "Could not save the archive copy");
        }
    }
    temporary.clear();
    try {
        record_archive(root, path, destination);
    } catch (...) {
        SetFileAttributesW(destination.c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(destination.c_str());
        if (!duplicateFolder.empty()) RemoveDirectoryW(duplicateFolder.c_str());
        throw;
    }
    return destination;
}
} // namespace fw3::text
