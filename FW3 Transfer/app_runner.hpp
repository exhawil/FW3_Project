#pragma once

#include "remote_gamepad.hpp"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include <windows.h>

namespace fw3::transfer::remote {

inline constexpr wchar_t runnerMessageName[] = L"FW3.Transfer.Runner.Input";
inline constexpr wchar_t runnerAttachMessageName[] = L"FW3.Transfer.Runner.Attach";
inline constexpr size_t runnerQueueSize = 1024;
inline constexpr DWORD runnerInputSignature = 0x46573349;

struct alignas(8) AppInputEvent {
    volatile LONG sequence{};
    UINT message{};
    std::uint64_t value{};
    std::int64_t position{};
};

struct AppInputState {
    DWORD signature{};
    volatile LONG inputActive{};
    volatile LONG sequence{};
    volatile LONG buttons{};
    volatile LONG leftAxes{};
    volatile LONG rightAxes{};
    volatile LONG triggers{};
    volatile LONG cursorX{}, cursorY{};
    volatile LONG held[256]{};
    volatile LONG mouseButtons{};
    AppInputEvent events[runnerQueueSize]{};
};
static_assert(sizeof(AppInputEvent) == 24 && offsetof(AppInputEvent, value) == 8);
static_assert(offsetof(AppInputState, events) == 1064 && sizeof(AppInputState) == 25640);

class RunningGame;
struct Mode;
enum class Message : unsigned char;

class AppRunner {
public:
    AppRunner(const std::filesystem::path& executable, RECT bounds, bool forceFullscreen = false);
    ~AppRunner();
    AppRunner(const AppRunner&) = delete;
    AppRunner& operator=(const AppRunner&) = delete;

    [[nodiscard]] bool has_gamepad() const noexcept;
    [[nodiscard]] bool relative_input() const noexcept;
    bool set_relative_input(const RunningGame& game, HWND window, bool enabled);
    [[nodiscard]] bool force_fullscreen() const noexcept;
    void launch(PROCESS_INFORMATION& process);
    void wait_until_ready(HANDLE process) const;
    void report(const GamepadReport& state) noexcept;
    bool select_window(const RunningGame& game, HWND window) noexcept;
    void apply(const RunningGame& game, HWND window, const Mode& mode, Message message, std::span<const char> data);
    std::string open_menu(const RunningGame& game, HWND window);
    void choose_menu(const RunningGame& game, HWND window, std::span<const char> data);
    void release(const RunningGame& game) noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
