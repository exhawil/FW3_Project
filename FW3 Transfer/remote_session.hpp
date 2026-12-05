#pragma once

#include "remote_channel.hpp"

namespace fw3::transfer::remote {

// The viewer's exact pixel dimensions determine the extended display mode.
void host_session(Channel& channel, Mode mode);

} // namespace fw3::transfer::remote
