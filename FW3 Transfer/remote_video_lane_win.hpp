#pragma once

#include "remote_video_datagram.hpp"

#include <winsock2.h>
#include <functional>
#include <memory>
#include <stop_token>

namespace fw3::transfer::remote {

class VideoLane {
public:
    static std::unique_ptr<VideoLane> bind_to(SOCKET control, const video_datagram::Key& key, bool host);
    ~VideoLane();

    [[nodiscard]] std::uint16_t port() const noexcept;
    [[nodiscard]] void* feedback_event() const noexcept;
    bool announce(SOCKET control, std::uint16_t hostPort);
    bool accept();
    bool confirm();
    bool send(std::span<const char> payload, const TimedFrameHeader& timing);
    void checkpoint();
    bool needs_key_frame();
    void receive(std::stop_token stop, const std::function<bool(std::vector<char>&&)>& deliver,
                 video_datagram::Receiver::Acquire acquire = {});

private:
    struct State;
    explicit VideoLane(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
