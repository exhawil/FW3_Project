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
    template<class Send>
    void drain(Send send) {
        // Return to input and video after at most 40 ms of queued PCM.
        for (int i = 0; i < 2; ++i) {
            const auto samples = take(i == 1);
            if (samples.empty()) break;
            send(samples);
        }
    }
    std::optional<char> state_change();
private:
    std::span<const char> take(bool last);
    struct State;
    std::unique_ptr<State> state_;
    std::array<char, remote::audioPacketBytes> delivery_{};
    std::optional<char> status_;
};

} // namespace fw3::transfer::linux_host
