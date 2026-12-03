#include "playlist_file.hpp"

#include <windows.h>
#include <filesystem>
#include <fstream>
#include <limits>
#include <utility>

namespace fw3::media {
namespace {

constexpr std::wstring_view subtitleTag = L"#FW3-SUBTITLE:";

std::wstring local_path(const std::filesystem::path& folder, std::wstring_view value) {
    if (value.empty() || value.find(L'\0') != value.npos || value.find_first_of(L"\r\n") != value.npos ||
        value.starts_with(LR"(\\.\)") || value.starts_with(LR"(\\?\)")) return {};
    const auto colon = value.find(L':');
    const std::filesystem::path path(value);
    if ((colon != value.npos && (colon != 1 || !path.is_absolute() ||
         value.find(L':', colon + 1) != value.npos)) ||
        (!path.is_absolute() && (path.has_root_name() || path.has_root_directory()))) return {};
    return (folder / path).lexically_normal().native();
}

std::wstring stored_path(const std::filesystem::path& folder, const std::wstring& value) {
    const auto absolute = std::filesystem::absolute(value).lexically_normal();
    auto relative = absolute.lexically_relative(folder);
    if (relative.empty() || *relative.begin() == L"..") return absolute.native();
    if (relative.native().starts_with(L'#')) relative = std::filesystem::path(L".") / relative;
    return relative.native();
}

}

bool is_playlist_file(std::wstring_view path) noexcept {
    constexpr std::wstring_view extension = L".m3u8";
    return path.size() >= extension.size() &&
        CompareStringOrdinal(path.data() + path.size() - extension.size(),
            static_cast<int>(extension.size()), extension.data(), static_cast<int>(extension.size()), TRUE) == CSTR_EQUAL;
}

static std::optional<std::vector<PlaylistEntry>> read_playlist(const wchar_t* path,
    const std::atomic<WPARAM>& generation, WPARAM expected) noexcept {
    try {
        const auto file = std::filesystem::absolute(path);
        std::ifstream stream(file, std::ios::binary | std::ios::ate);
        const auto size = stream.tellg();
        if (size <= 0 || size > (std::numeric_limits<int>::max)()) return {};
        std::string bytes(static_cast<size_t>(size), '\0');
        stream.seekg(0);
        if (!stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) return {};
        if (generation != expected) return {};
        std::string_view text(bytes);
        if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
        const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                              static_cast<int>(text.size()), nullptr, 0);
        if (!count) return {};
        std::wstring contents(static_cast<size_t>(count), L'\0');
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                 static_cast<int>(text.size()), contents.data(), count)) return {};
        std::wstring_view remaining(contents);
        const auto folder = file.parent_path();
        std::vector<PlaylistEntry> result;
        std::wstring subtitle;
        while (!remaining.empty()) {
            if (generation != expected) return {};
            const auto end = remaining.find(L'\n');
            auto line = remaining.substr(0, end);
            remaining.remove_prefix(end == remaining.npos ? remaining.size() : end + 1);
            if (line.ends_with(L'\r')) line.remove_suffix(1);
            if (line.empty()) continue;
            if (line.starts_with(L"#EXT-X-")) return {};
            if (line.starts_with(subtitleTag)) {
                subtitle = local_path(folder, line.substr(subtitleTag.size()));
                if (subtitle.empty()) return {};
            } else if (!line.starts_with(L'#')) {
                auto media = local_path(folder, line);
                if (media.empty() || is_playlist_file(media)) return {};
                result.push_back({std::move(media), std::move(subtitle)});
                subtitle.clear();
            }
        }
        if (result.empty() || !subtitle.empty()) return {};
        return result;
    } catch (...) { return {}; }
}

PlaylistLoader::~PlaylistLoader() {
    if (worker_.joinable()) {
        worker_.request_stop();
        cancel();
    }
}

void PlaylistLoader::start(HWND window, const wchar_t* path, const wchar_t* subtitle, const wchar_t* endpoint, bool append) {
    Request next{window, 0, path, subtitle ? subtitle : L"", endpoint ? endpoint : L"", append};
    std::scoped_lock lock(mutex_);
    if (!worker_.joinable()) worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
    else CancelSynchronousIo(worker_.native_handle());
    next.generation = ++generation_;
    pending_ = std::move(next);
    ready_.reset();
    changed_.notify_one();
}

void PlaylistLoader::cancel() {
    if (!worker_.joinable()) return;
    std::scoped_lock lock(mutex_);
    ++generation_;
    pending_.reset();
    ready_.reset();
    CancelSynchronousIo(worker_.native_handle());
}

std::optional<PlaylistLoader::Result> PlaylistLoader::take(WPARAM generation) {
    std::scoped_lock lock(mutex_);
    if (generation != generation_) return {};
    return std::exchange(ready_, {});
}

void PlaylistLoader::run(std::stop_token stop) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    while (!stop.stop_requested()) {
        std::optional<Request> job;
        {
            std::unique_lock lock(mutex_);
            if (!changed_.wait(lock, stop, [this] { return pending_.has_value(); }) || stop.stop_requested()) break;
            job = std::exchange(pending_, {});
        }
        auto entries = read_playlist(job->path.c_str(), generation_, job->generation);
        if (entries && !job->subtitle.empty()) entries->front().subtitle = std::move(job->subtitle);
        std::scoped_lock lock(mutex_);
        if (job->generation != generation_ || stop.stop_requested()) continue;
        ready_ = Result{std::move(entries), std::move(job->endpoint), job->append};
        if (!PostMessageW(job->window, playlist_loaded, job->generation, 0)) ready_.reset();
    }
}

bool write_playlist(const wchar_t* path, std::span<const PlaylistEntry> entries) noexcept {
    try {
        if (entries.empty()) return false;
        const auto file = std::filesystem::absolute(path).lexically_normal();
        const auto folder = file.parent_path();
        std::wstring contents = L"#EXTM3U\r\n";
        for (const auto& entry : entries) {
            if (!entry.subtitle.empty())
                contents += std::wstring(subtitleTag) + stored_path(folder, entry.subtitle) + L"\r\n";
            contents += stored_path(folder, entry.path) + L"\r\n";
        }
        if (contents.size() > static_cast<size_t>((std::numeric_limits<int>::max)())) return false;
        const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, contents.data(),
                                              static_cast<int>(contents.size()), nullptr, 0, nullptr, nullptr);
        if (!count) return false;
        std::string bytes(static_cast<size_t>(count), '\0');
        if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, contents.data(), static_cast<int>(contents.size()),
                                 bytes.data(), count, nullptr, nullptr)) return false;
        auto temporary = file;
        temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L"." +
                     std::to_wstring(GetTickCount64()) + L".tmp";
        const HANDLE handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                          FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return false;
        DWORD written{};
        const auto size = static_cast<DWORD>(bytes.size());
        const bool ok = WriteFile(handle, bytes.data(), size, &written, nullptr) && written == size;
        CloseHandle(handle);
        if (ok && MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
        DeleteFileW(temporary.c_str());
        return false;
    } catch (...) { return false; }
}

}
