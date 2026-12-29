#pragma once
#include "remote_video_datagram.hpp"
#include <stdexcept>

// Synthetic arrival times, real reassembly and feedback. Each tick represents 100 us.
// Fragment 2 is lost and the repair arrives 2 ms after its request.
inline int repair_timeline() {
    using namespace fw3::transfer::remote::video_datagram;
    using namespace std::chrono_literals;
    using Time = Receiver::Clock::time_point;
    Receiver receiver;
    const Time start{};
    std::vector<char> frame(166667 + sizeof(fw3::transfer::remote::TimedFrameHeader));
    for (std::size_t i = 0; i < frame.size(); ++i) frame[i] = char(i * 31 + i / 91);
    receiver.accept({1, 64, 0, Kind::data, keyFrameFlag}, std::span(frame).first(64), start);
    if (!receiver.take(start)) throw std::runtime_error("Missing key frame");
    int requested = -1;
    for (int tick = 0; tick <= 400; ++tick) {
        const auto now = start + tick * 100us;
        const auto feed = [&](int index) {
            const auto offset = index * fragmentSize;
            receiver.accept({2, static_cast<std::uint32_t>(frame.size()),
                             static_cast<std::uint16_t>(index), Kind::data, 0},
                            std::span(frame).subspan(offset, std::min(fragmentSize, frame.size() - offset)), now);
        };
        if (tick != 2 && std::size_t(tick) < fragment_count(frame.size())) feed(tick);
        if (requested >= 0 && tick == requested + 20) feed(2);
        if (auto result = receiver.take(now)) {
            if (*result != frame || requested < 0) throw std::runtime_error("Invalid frame");
            std::printf("simulated loss: request %d us, frame ready %d us\n", requested*100, tick*100);
            return tick;
        }
        receiver.repair(now, [&](const Header& h) {
            if (h.kind != Kind::repair || h.index != 2 || requested >= 0)
                throw std::runtime_error("Redundant request");
            requested = tick;
        });
    }
    throw std::runtime_error("Frame expired");
}
