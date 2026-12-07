#pragma once

#include "remote_gamepad.hpp"

#include <filesystem>
#include <memory>
#include <vector>
#include <windows.h>

namespace fw3::transfer::remote {

struct PrivatePadState {
    volatile LONG sequence{};
    volatile LONG buttons{};
    volatile LONG leftAxes{};
    volatile LONG rightAxes{};
    volatile LONG triggers{};
};

class PrivateGameInput {
public:
    PrivateGameInput(const std::filesystem::path& executable, RECT bounds);
    ~PrivateGameInput();
    PrivateGameInput(const PrivateGameInput&) = delete;
    PrivateGameInput& operator=(const PrivateGameInput&) = delete;

    [[nodiscard]] const std::filesystem::path& executable() const noexcept;
    void launch(PROCESS_INFORMATION& process);
    void wait_until_ready(HANDLE process) const;
    void report(const GamepadReport& state) noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
