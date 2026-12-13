#pragma once

#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace fw3::media {

struct PlaylistEntry { std::wstring path, subtitle, description{}; };

inline constexpr UINT playlist_loaded = WM_APP + 16;
bool is_playlist_file(std::wstring_view path) noexcept;
bool write_playlist(const wchar_t* path, std::span<const PlaylistEntry> entries) noexcept;

class PlaylistLoader final {
public:
    struct Result {
        std::optional<std::vector<PlaylistEntry>> entries;
        std::wstring endpoint;
        bool append;
    };

    ~PlaylistLoader();
    void start(HWND window, const wchar_t* path, const wchar_t* subtitle, const wchar_t* endpoint, bool append);
    void cancel();
    std::optional<Result> take(WPARAM generation);

private:
    struct Request {
        HWND window;
        WPARAM generation;
        std::wstring path, subtitle, endpoint;
        bool append;
    };

    void run(std::stop_token stop);
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::atomic<WPARAM> generation_{};
    std::optional<Request> pending_;
    std::optional<Result> ready_;
    std::jthread worker_;
};

}
