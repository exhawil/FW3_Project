#pragma once

#include <windows.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace fw3::transfer::remote {

inline constexpr wchar_t app_catalog_changed_message[] = L"FW3.Transfer.AppCatalogChanged";

struct GameEntry {
    std::string id;
    std::wstring title;
    std::filesystem::path executable;
    std::wstring applicationId, applicationImage;
    bool forceFullscreen{};
};

class Channel;
struct AvailableGame {
    std::string id;
    std::wstring title;
};

[[nodiscard]] bool valid_game_id(std::string_view id) noexcept;
[[nodiscard]] std::vector<AvailableGame> read_game_catalog(Channel& channel);
[[nodiscard]] std::vector<GameEntry> game_entries(const std::filesystem::path& data);
void register_game(const std::filesystem::path& data, const GameEntry& entry);
void remove_game(const std::filesystem::path& data, std::string_view id);

class GameSession {
public:
    GameSession();
    [[nodiscard]] bool active() const noexcept;
    [[nodiscard]] bool local() const noexcept { return local_; }
    [[nodiscard]] static GameSession console();
    [[nodiscard]] static GameSession gamepad_worker();

private:
    explicit GameSession(bool requireElevation, bool local = false);
    DWORD session_{};
    bool local_{};
};


class AppRunner;

class RunningGame {
public:
    RunningGame(const GameSession& session, const GameEntry& entry, AppRunner* runner = nullptr);
    ~RunningGame();
    RunningGame(const RunningGame&) = delete;
    RunningGame& operator=(const RunningGame&) = delete;

    [[nodiscard]] HWND window(std::stop_token stop, const std::function<bool(HWND)>& startCapture) const;
    struct Windows { HWND primary{}, active{}; };
    [[nodiscard]] Windows windows(HWND primary, HWND current, bool captureClosed) const;
    [[nodiscard]] bool running() const noexcept;
    [[nodiscard]] bool owns(HWND window) const noexcept;

private:
    struct CaptureWindow { HWND window; long long area; };
    [[nodiscard]] std::vector<CaptureWindow> capture_windows() const;
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
