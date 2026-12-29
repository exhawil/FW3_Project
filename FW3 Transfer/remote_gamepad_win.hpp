#pragma once

#include "remote_gamepad.hpp"

#include <memory>
#include <functional>

namespace fw3::transfer::remote {

class GamepadSource {
public:
    using Changed = std::function<void(const GamepadReport&)>;
    explicit GamepadSource(Changed changed);
    ~GamepadSource();
    [[nodiscard]] bool listening() const noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
