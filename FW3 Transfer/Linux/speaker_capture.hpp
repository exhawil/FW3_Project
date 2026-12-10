#pragma once

#include "host.hpp"

namespace fw3::transfer::linux_host {

class SpeakerCapture {
public:
    SpeakerCapture();
    ~SpeakerCapture();
    SpeakerCapture(const SpeakerCapture&) = delete;
    SpeakerCapture& operator=(const SpeakerCapture&) = delete;
    int fd() const noexcept;
    void enable(bool enabled);
    void dispatch();
    std::span<const char> take();
    std::optional<char> state_change();
private:
    struct State;
    std::unique_ptr<State> state_;
    std::array<char, remote::audioPacketBytes> delivery_{};
    std::optional<char> status_;
};

} // namespace fw3::transfer::linux_host
