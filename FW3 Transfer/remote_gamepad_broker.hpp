#pragma once

#include "remote_gamepad.hpp"

#include <memory>
#include <string_view>
#include <windows.h>

namespace fw3::transfer::remote {

class GameSession;

class GamepadBroker {
public:
    explicit GamepadBroker(const GameSession& session, bool useService = false);
    ~GamepadBroker();
    GamepadBroker(const GamepadBroker&) = delete;
    GamepadBroker& operator=(const GamepadBroker&) = delete;

    void begin();
    void report(const GamepadReport& state);
    void finish() noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

int run_gamepad_worker(DWORD parentId, std::wstring_view tag);
void approve_gamepad_account(std::wstring_view account, bool approved);

} // namespace fw3::transfer::remote
