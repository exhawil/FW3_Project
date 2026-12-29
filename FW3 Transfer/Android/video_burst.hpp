#pragma once

#include "../remote_video_datagram.hpp"
#include <stdexcept>

namespace fw3::android {

struct VideoBurst {
    static constexpr auto stride = transfer::remote::video_datagram::headerSize +
                                   transfer::remote::video_datagram::fragmentSize;
    std::array<char, 8 * stride> bytes;

    template<class Accept>
    void visit(int count, Accept&& accept) const {
        namespace wire = transfer::remote::video_datagram;
        if (static_cast<std::size_t>(count) > bytes.size())
            throw std::runtime_error("Invalid video burst length");
        auto remaining = std::span(bytes).first(count);
        while (!remaining.empty()) {
            auto packet = remaining.first(std::min(stride, remaining.size()));
            if (packet.size() < wire::headerSize)
                throw std::runtime_error("Incomplete video header");
            accept(wire::read_header(packet.first<wire::headerSize>()), packet.subspan(wire::headerSize));
            remaining = remaining.subspan(packet.size());
        }
    }
};

}
