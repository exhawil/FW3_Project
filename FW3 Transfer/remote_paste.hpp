#pragma once

#include "remote_input_queue.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <stop_token>

namespace fw3::transfer::remote {

// Keep Ctrl+V / Shift+Insert and subsequent clicks ordered. Only hover can pass
// the shortcut's own key-up messages. Focus loss invalidates the whole shortcut.
inline auto paste_hover(std::deque<Outgoing>& queue) {
    auto it = queue.begin();
    for (; it != queue.end(); ++it) {
        if (it->type == Message::pointer) return it;
        if (it->type != Message::key || it->size != 3 || it->payload[2]) break;
        const auto scan = it->payload[0];
        if (scan != 0x2f && scan != 0x52 && scan != 0x1d && scan != 0x2a && scan != 0x36) break;
    }
    return queue.end();
}

template<class Source, class Sink, class Progress>
void send_viewer_paste(Source& clipboard, Sink& channel, const Outgoing& shortcut,
                       std::mutex& lock, std::condition_variable_any& changed, std::deque<Outgoing>& queue,
                       std::stop_token stop, const std::atomic_uint64_t& generation, Progress progress) {
    using Clock = std::chrono::steady_clock;
    const auto active = [&] { return !stop.stop_requested() && generation.load() == shortcut.inputGeneration; };
    if (!active()) return;
    const auto deadline = Clock::now() + std::chrono::milliseconds(1500);
    clipboard.request_paste();
    bool first = true;
    while (active()) {
        std::optional<Outgoing> hover;
        {
            std::unique_lock hold(lock);
            if (first && !clipboard.paste_result()) {
                changed.wait_until(hold, stop, deadline, [&] {
                    return !active() || clipboard.paste_result().has_value() || paste_hover(queue) != queue.end();
                });
            }
            if (!active()) break;
            if (auto it = paste_hover(queue); it != queue.end()) {
                hover = *it;
                queue.erase(it);
            }
        }
        if (hover && active() && hover->inputGeneration == shortcut.inputGeneration)
            channel.send(hover->type, std::span(hover->payload).first(hover->size));
        if (!active()) break;
        if (first) {
            const auto result = clipboard.paste_result();
            if (!result && Clock::now() < deadline) continue;
            if (!result.value_or(false)) break;
        }
        const auto packet = clipboard.next(first, true);
        first = false;
        if (!packet.empty()) {
            channel.send(Message::clipboard, packet);
            progress(packet);
            if (packet.front() == 'x') return;
        }
        if (packet.empty() || packet.front() == 'e') {
            if (active()) channel.send(shortcut.type, std::span(shortcut.payload).first(shortcut.size));
            return;
        }
    }
    if (clipboard.cancel_paste() && !stop.stop_requested())
        channel.send(Message::clipboard, std::span<const char>("x", 1));
}

} // namespace fw3::transfer::remote
