#include "history.hpp"
#include "Fw3Data.hpp"
#include "Fw3Save.hpp"
#include "handle.hpp"

#include <objidl.h>
#include <bcrypt.h>
#include <array>
#include <algorithm>
#include <cstdint>

namespace docedit {
namespace {

constexpr uint32_t maxMetadata = 256 * 1024;

constexpr uint32_t stampedDraft = 0x32445746; // FWD2

struct Header {
    uint32_t magic = 0x31445746; // FWD1
    uint32_t pathBytes{};
    uint32_t nameBytes{};
    uint32_t textBytes{};
    uint32_t edited{};
    FILETIME updated{};
};

fs::path history_folder() {
#ifdef FW3_INTERACTION_TEST
    static const auto isolated = [] {
        GUID id{};
        wchar_t name[39]{};
        if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, 39))
            throw Error(L"테스트 폴더를 만들 수 없습니다.");
        return fs::temp_directory_path() / (std::wstring(L"FW3DocEdit-") + name);
    }();
    return isolated;
#else
    auto folder = fw3::data::directory(settings);
    if (folder.empty()) throw Error(L"자동 저장 폴더를 찾을 수 없습니다.");
    return folder / L"History";
#endif
}

void require_backup_path(const fs::path& copy) {
    const auto normalized = copy.lexically_normal();
    const auto folder = history_folder();
    if (_wcsicmp(normalized.parent_path().c_str(), folder.c_str()) != 0 ||
        _wcsicmp(normalized.extension().c_str(), L".fwdraft") != 0)
        throw Error(L"복구본 경로가 올바르지 않습니다.");
}

void read_exact(HANDLE file, void* target, DWORD size) {
    auto* data = static_cast<char*>(target);
    while (size) {
        DWORD read{};
        if (!ReadFile(file, data, std::min<DWORD>(size, 1024 * 1024), &read, nullptr) || !read)
            throw Error(L"복구본을 읽을 수 없습니다.");
        size -= read;
        data += read;
    }
}

BackupJob read_copy(const fs::path& copy, bool body) {
    Handle file(CreateFileW(copy.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!file) throw Error(L"복구본을 열 수 없습니다.");
    Header header;
    read_exact(file.get(), &header, sizeof(header));
    LARGE_INTEGER size{};
    const bool stamped = header.magic == stampedDraft;
    const auto expected = sizeof(header) + static_cast<uint64_t>(header.pathBytes) + header.nameBytes +
                          header.textBytes + (stamped ? sizeof(FileStamp) : 0);
    if ((!stamped && header.magic != Header{}.magic) || header.pathBytes > maxMetadata || header.nameBytes > maxMetadata ||
        header.textBytes > maxTextBytes || !GetFileSizeEx(file.get(), &size) ||
        size.QuadPart < 0 || static_cast<uint64_t>(size.QuadPart) != expected)
        throw Error(L"복구본 형식을 읽을 수 없습니다.");
    FileStamp originalStamp{};
    if (stamped) read_exact(file.get(), &originalStamp, sizeof(originalStamp));
    std::string path(header.pathBytes, '\0'), name(header.nameBytes, '\0');
    read_exact(file.get(), path.data(), header.pathBytes);
    read_exact(file.get(), name.data(), header.nameBytes);
    BackupJob result{{copy, from_utf8(path), from_utf8(name), header.updated, header.edited != 0}, {}};
    if (stamped) result.info.originalStamp = originalStamp;
    if (body) {
        result.text.resize(header.textBytes);
        read_exact(file.get(), result.text.data(), header.textBytes);
        validate_utf8_text(result.text);
    }
    return result;
}

HRESULT write_backup(IStream* stream, void* context) {
    const auto& job = *static_cast<const BackupJob*>(context);
    const auto path = to_utf8(job.info.original.native());
    const auto name = to_utf8(job.info.name);
    if (path.size() > maxMetadata || name.size() > maxMetadata || job.text.size() > maxTextBytes)
        return E_INVALIDARG;
    Header header;
    header.pathBytes = static_cast<uint32_t>(path.size());
    header.nameBytes = static_cast<uint32_t>(name.size());
    header.textBytes = static_cast<uint32_t>(job.text.size());
    header.edited = job.info.edited;
    header.updated = job.info.updated;
    std::string_view stamp;
    if (!job.info.original.empty() && job.info.originalStamp) {
        header.magic = stampedDraft;
        stamp = {reinterpret_cast<const char*>(&*job.info.originalStamp), sizeof(FileStamp)};
    }
    for (auto part : {std::string_view(reinterpret_cast<const char*>(&header), sizeof(header)),
                      stamp, std::string_view(path), std::string_view(name), std::string_view(job.text)}) {
        while (!part.empty()) {
            const auto count = static_cast<ULONG>(std::min<size_t>(part.size(), 1024 * 1024));
            ULONG written{};
            const auto hr = stream->Write(part.data(), count, &written);
            if (FAILED(hr)) return hr;
            if (written != count) return STG_E_WRITEFAULT;
            part.remove_prefix(written);
        }
    }
    return S_OK;
}

bool save_backup(BackupJob& job) {
    // Never acknowledge a revision which the recovery reader would reject.
    // Validate before creating a temporary file or replacing the last good copy.
    validate_utf8_text(job.text);
    GetSystemTimeAsFileTime(&job.info.updated);
    fs::create_directories(job.info.copy.parent_path());
    fw3::ui::SaveSelection target;
    target.path = job.info.copy;
    target.replace = !job.baseline;
    return SUCCEEDED(fw3::ui::write_save_file(target, write_backup, &job));
}

} // namespace

fs::path new_backup_path() {
    GUID value{};
    wchar_t id[39]{};
    if (FAILED(CoCreateGuid(&value)) || !StringFromGUID2(value, id, 39))
        throw Error(L"자동 저장 파일을 만들 수 없습니다.");
    return history_folder() / (std::wstring(id) + L".fwdraft");
}

std::vector<BackupInfo> read_history() {
    std::vector<BackupInfo> result;
    std::error_code error;
    for (const auto& file : fs::directory_iterator(history_folder(), error)) {
        const auto extension = file.path().extension();
        const bool recentOnly = extension == L".fwrecent";
        if (extension != L".fwdraft" && !recentOnly) continue;
        try {
            auto info = std::move(read_copy(file.path(), false).info);
            if (recentOnly) {
                info.copy.replace_extension(L".fwdraft");
                info.available = false;
            }
            result.push_back(std::move(info));
        } catch (const Error&) {
        }
    }
    if (error && error != std::errc::no_such_file_or_directory) throw fs::filesystem_error("Read history", error);
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        return a.copy == b.copy ? a.available > b.available : a.copy < b.copy;
    });
    result.erase(std::unique(result.begin(), result.end(),
                            [](const auto& a, const auto& b) { return a.copy == b.copy; }), result.end());
    return result;
}

fs::path named_backup_path(const fs::path& original) {
    const auto path = original.lexically_normal().native();
    const int size = static_cast<int>(path.size());
    const int count = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, path.c_str(), size,
                                    nullptr, 0, nullptr, nullptr, 0);
    if (!count) throw Error(L"복구본 경로를 만들 수 없습니다.");
    std::wstring key(count, L'\0');
    if (!LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, path.c_str(), size,
                       key.data(), count, nullptr, nullptr, 0))
        throw Error(L"복구본 경로를 만들 수 없습니다.");

    BCRYPT_ALG_HANDLE algorithm{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        throw Error(L"복구본 경로를 만들 수 없습니다.");
    std::array<UCHAR, 32> digest{};
    const auto hr = BCryptHash(algorithm, nullptr, 0, reinterpret_cast<PUCHAR>(key.data()),
                               static_cast<ULONG>(key.size() * sizeof(wchar_t)), digest.data(),
                               static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (hr < 0) throw Error(L"복구본 경로를 만들 수 없습니다.");
    constexpr auto hex = L"0123456789abcdef";
    std::wstring id;
    for (auto byte : digest) {
        id += hex[byte >> 4];
        id += hex[byte & 15];
    }

    auto target = history_folder() / (id + L".fwdraft");
    if (fs::exists(target)) return target;

    // A new untitled tab keeps its GUID draft when first saved. Only these
    // files can match a named document whose path-derived copy is absent.
    // Avoid opening every other named draft and recent-file record.
    const auto folder = target.parent_path();
    const auto pattern = folder / L"{????????-????-????-????-????????????}.fwdraft";
    WIN32_FIND_DATAW data{};
    const HANDLE search = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data,
                                           FindExSearchNameMatch, nullptr, 0);
    if (search == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return target;
        throw Error(L"복구본 목록을 읽을 수 없습니다.");
    }
    struct SearchGuard {
        HANDLE value;
        ~SearchGuard() { FindClose(value); }
    } guard{search};
    std::optional<BackupInfo> best;
    do {
        if (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        try {
            auto info = read_copy(folder / data.cFileName, false).info;
            if (info.original.empty() ||
                CompareStringOrdinal(info.original.c_str(), -1, path.c_str(), -1, TRUE) != CSTR_EQUAL) continue;
            if (!best || (info.edited != best->edited ? info.edited :
                          CompareFileTime(&info.updated, &best->updated) > 0)) best = std::move(info);
        } catch (const Error&) {
            // One unreadable draft must not hide other candidates.
        }
    } while (FindNextFileW(search, &data));
    if (GetLastError() != ERROR_NO_MORE_FILES) throw Error(L"복구본 목록을 읽을 수 없습니다.");
    return best ? best->copy : target;
}

BackupJob read_backup(const fs::path& copy) {
    require_backup_path(copy);
    return read_copy(copy, true);
}

std::optional<BackupInfo> delete_backup(const fs::path& copy) {
    require_backup_path(copy);
    std::optional<BackupInfo> recent;
    if (fs::exists(copy)) {
        auto record = read_copy(copy, false);
        if (!record.info.original.empty()) {
            fw3::ui::SaveSelection target;
            target.path = fs::path(copy).replace_extension(L".fwrecent");
            target.replace = true;
            if (FAILED(fw3::ui::write_save_file(target, write_backup, &record)))
                throw Error(L"최근 파일 기록을 보존할 수 없습니다.");
            record.info.available = false;
            recent = std::move(record.info);
        }
    }
    if (!DeleteFileW(copy.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
        throw Error(L"복구본을 삭제할 수 없습니다.");
    return recent;
}

void BackupWriter::submit(HWND window, UINT message, BackupJob job) {
    if (!worker_.joinable())
        worker_ = std::jthread([this, window, message](std::stop_token stop) { run(stop, window, message); });
    {
        std::lock_guard lock(mutex_);
        const auto existing = std::find_if(pending_.begin(), pending_.end(), [&](const auto& entry) {
            return entry.info.copy == job.info.copy;
        });
        if (existing == pending_.end()) pending_.push_back(std::move(job));
        else if (!job.baseline) *existing = std::move(job);
    }
    changed_.notify_one();
}

std::vector<BackupResult> BackupWriter::take_results() {
    std::lock_guard lock(mutex_);
    std::vector<BackupResult> result;
    result.swap(results_);
    return result;
}

void BackupWriter::wait_for_copy(const fs::path& copy) {
    std::unique_lock lock(mutex_);
    settled_.wait(lock, [&] {
        return (!writing_ || *writing_ != copy) &&
            std::none_of(pending_.begin(), pending_.end(),
                         [&](const auto& job) { return job.info.copy == copy; });
    });
}

void BackupWriter::finish() {
    if (!worker_.joinable()) return;
    worker_.request_stop();
    worker_.join();
}

void BackupWriter::run(std::stop_token stop, HWND window, UINT message) {
    for (;;) {
        BackupJob job;
        {
            std::unique_lock lock(mutex_);
            changed_.wait(lock, stop, [&] { return !pending_.empty(); });
            if (pending_.empty()) return;
            job = std::move(pending_.front());
            pending_.pop_front();
            writing_ = &job.info.copy;
        }
        bool saved = false;
        bool skipped = false;
        try {
            skipped = job.baseline && fs::exists(job.info.copy);
            if (!skipped) {
                saved = save_backup(job);
                skipped = job.baseline && !saved && fs::exists(job.info.copy);
            }
        } catch (const std::exception&) {
        }
        {
            std::lock_guard lock(mutex_);
            writing_ = nullptr;
            if (!skipped) results_.push_back({std::move(job.info), saved, job.revision});
        }
        settled_.notify_all();
        if (!skipped && !stop.stop_requested()) PostMessageW(window, message, 0, 0);
    }
}

} // namespace docedit
