#pragma once

#include "remote_channel.hpp"

namespace fw3::transfer::remote {

class GameSession;
class GamepadBroker;

// The viewer's exact pixel dimensions determine the extended display mode.
void host_session(Channel& channel, Mode mode, std::wstring_view managedEvent = {});
void host_game_session(Channel& channel, Mode mode, const GameSession& session, GamepadBroker* gamepad);

} // namespace fw3::transfer::remote
