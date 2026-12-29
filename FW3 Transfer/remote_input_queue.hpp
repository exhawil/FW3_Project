#pragma once

#include "remote_input.hpp"

#include <climits>
#include <deque>
#include <cstring>

namespace fw3::transfer::remote {

struct Outgoing {
    Message type;
    std::array<char, 4> payload{};
    std::size_t size{};
    bool paste{};
    std::uint64_t inputGeneration{};
};

inline bool enqueue_viewer_message(std::deque<Outgoing>& pending, const Outgoing& message) {
    constexpr size_t limit = 256;
    if (message.size > message.payload.size()) return false;
    if (message.type == Message::pointer && !pending.empty() && pending.back().type == Message::pointer) {
        pending.back() = message;
        return true;
    }
    if (message.type == Message::relativePointer && !pending.empty() &&
        pending.back().type == Message::relativePointer) {
        const auto delta = [](const Outgoing& event, unsigned offset) {
            return static_cast<SHORT>(static_cast<unsigned char>(event.payload[offset]) |
                (static_cast<unsigned>(static_cast<unsigned char>(event.payload[offset + 1])) << 8));
        };
        auto& last = pending.back();
        const auto x = delta(last, 0) + delta(message, 0);
        const auto y = delta(last, 2) + delta(message, 2);
        if (x >= SHRT_MIN && x <= SHRT_MAX && y >= SHRT_MIN && y <= SHRT_MAX) {
            last.payload = pointer_event(static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y));
            return true;
        }
    }
    if (message.type == Message::release) {
        // Focus loss supersedes input that has not reached the wire yet.
        std::erase_if(pending, [](const Outgoing& entry) { return is_consent_input(entry.type); });
        pending.push_front(message);
        return true;
    }
    if (pending.size() >= limit) return false;
    pending.push_back(message);
    return true;
}

inline constexpr std::size_t inputBatchLimit = 16;

// Pull only current, adjacent inputs. Paste, release and settings are ordering barriers.
inline std::size_t take_viewer_messages(std::deque<Outgoing>& pending, std::span<Outgoing> result) {
    const auto ordinary = [](const Outgoing& m) {
        return is_consent_input(m.type) && !m.paste && m.type != Message::release;
    };
    std::size_t count{};
    while (!pending.empty() && count < result.size()) {
        const auto& next = pending.front();
        if (count && (!ordinary(next) || next.inputGeneration != result.front().inputGeneration)) break;
        result[count++] = next;
        pending.pop_front();
        if (!ordinary(result.front())) break;
    }
    return count;
}

// Every input retains its existing five-byte wire header inside one TLS write.
struct InputPacket {
    std::array<char, inputBatchLimit * 9> bytes;
    std::size_t used{};

    bool append(const Outgoing& event) noexcept {
        if (event.size > event.payload.size() || used + 5 + event.size > bytes.size()) return false;
        bytes[used++] = static_cast<char>(event.type);
        bytes[used++] = static_cast<char>(event.size);
        bytes[used++] = 0;
        bytes[used++] = 0;
        bytes[used++] = 0;
        std::memcpy(bytes.data() + used, event.payload.data(), event.size);
        used += event.size;
        return true;
    }
};

} // namespace fw3::transfer::remote
