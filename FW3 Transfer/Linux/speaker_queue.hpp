#pragma once

#include "host.hpp"
#include <algorithm>
#include <cerrno>
#include <sys/eventfd.h>

namespace fw3::transfer::linux_host {

// The capture mutex protects both ends. Only the consumer owns the delivery buffer.
class SpeakerQueue {
public:
    using Packet = std::array<char, remote::audioPacketBytes>;
    Fd ready{eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)};

    void notify() const noexcept {
        while (eventfd_write(ready.get(), 1) < 0 && errno == EINTR) {}
    }

    void append(std::span<const char> source, std::size_t offset, std::size_t length) {
        if (!length || length > source.size() || length % remote::audioFrameBytes) return;
        offset %= source.size();
        const auto first = std::min(length, source.size() - offset);
        const bool wake = !used_;
        put(source.subspan(offset, first));
        put(source.first(length - first));
        if (wake) notify();
    }

    std::span<const char> take(Packet& packet) {
        if (!used_) return {};
        const auto n = std::min(used_, packet.size());
        const auto start = (write_ + ring_.size() - used_) % ring_.size();
        const auto first = std::min(n, ring_.size() - start);
        std::memcpy(packet.data(), ring_.data() + start, first);
        std::memcpy(packet.data() + first, ring_.data(), n - first);
        used_ -= n;
        return std::span(packet).first(n);
    }

    void rearm_if_pending() const { if (used_) notify(); }

private:
    void put(std::span<const char> bytes) {
        if (bytes.empty()) return;
        bytes = bytes.last(std::min(bytes.size(), ring_.size()));
        const auto first = std::min(bytes.size(), ring_.size() - write_);
        std::memcpy(ring_.data() + write_, bytes.data(), first);
        std::memcpy(ring_.data(), bytes.data() + first, bytes.size() - first);
        write_ = (write_ + bytes.size()) % ring_.size();
        used_ = std::min(ring_.size(), used_ + bytes.size());
    }

    std::array<char, 8 * remote::audioPacketBytes> ring_{};
    std::size_t write_{}, used_{};
};

} // namespace fw3::transfer::linux_host
