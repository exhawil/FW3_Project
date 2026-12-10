#pragma once

#include "remote_capture.hpp"
#include "remote_channel.hpp"

#include <optional>

namespace fw3::transfer { class StopEvent; }

namespace fw3::transfer::remote {

class SecureDesktop {
public:
    SecureDesktop(std::wstring_view event, DisplaySize input, DisplaySize encoded, ID3D11Device& device,
                  const StopEvent& cancelled);
    ~SecureDesktop();
    // Returns true while the user desktop is hidden.
    bool read(const std::function<bool(ID3D11Texture2D&)>& consume, bool refresh = false);
    // A value means the secure desktop owns input, including while it cannot accept it yet.
    std::optional<InputStatus> forward(Message message, std::span<const char> payload);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
