#pragma once

#include "remote_gamepad.hpp"

#include <memory>

namespace fw3::transfer::remote {

class GamepadSource {
public:
    GamepadSource();
    ~GamepadSource();
    [[nodiscard]] GamepadReport read() const noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

class VirtualGamepad {
public:
    VirtualGamepad();
    ~VirtualGamepad();
    [[nodiscard]] bool active() const noexcept;
    [[nodiscard]] bool report(const GamepadReport& state) noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
