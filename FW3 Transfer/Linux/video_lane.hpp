#pragma once

#include "../remote_video_datagram.hpp"

#include <memory>

namespace fw3::transfer::linux_host {

class VideoLane {
public:
    static std::unique_ptr<VideoLane> bind_to(int control, const remote::video_datagram::Key& key);
    ~VideoLane();
    [[nodiscard]] std::uint16_t port() const noexcept;
    [[nodiscard]] int fd() const noexcept;
    bool accept();
    void send(std::span<const char> payload, const remote::TimedFrameHeader& timing);
    void checkpoint();
    bool needs_key_frame();

private:
    struct State;
    explicit VideoLane(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::linux_host
