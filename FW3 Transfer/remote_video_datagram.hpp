#pragma once

#include "remote_frame_timing.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <functional>
#include <utility>
#include <optional>
#include <span>
#include <vector>

namespace fw3::transfer::remote::video_datagram {

inline constexpr std::size_t headerSize = 16;
inline constexpr std::size_t authenticationSize = 16;
inline constexpr std::size_t fragmentSize = 1152;
inline constexpr std::size_t datagramSize = headerSize + fragmentSize + authenticationSize;
inline constexpr std::size_t recoveryGroupSize = 8;
inline constexpr std::size_t dataBatchSize = 32;
static_assert(dataBatchSize * datagramSize <= 65507);
inline constexpr std::size_t maximumFrameSize = 8 * 1024 * 1024 + sizeof(TimedFrameHeader);
inline constexpr unsigned char keyFrameFlag = 1;

enum class Kind : unsigned char { data, parity, open, opened, recover, repair, checkpoint };
inline constexpr std::array<char, fragmentSize> pathProbe{};
inline constexpr auto repairDelay = std::chrono::milliseconds(7);
inline constexpr auto frameDeadline = std::chrono::milliseconds(25);
inline constexpr auto keyFrameRepairWindow = std::chrono::milliseconds(75);
inline constexpr auto finalFrameReplayWindow = std::chrono::milliseconds(60);
inline constexpr std::uint16_t wholeFrameReplayIndex = 0xffff;
inline constexpr std::size_t maximumWholeFrameReplay = 128 * 1024;
constexpr auto frame_window(std::size_t bytes) {
    // Account for serialization at 100 Mbps while keeping unusually large frames bounded.
    return frameDeadline + std::chrono::microseconds(std::min<std::size_t>(150'000, (bytes * 2 + 24) / 25));
}

struct Header {
    std::uint64_t frame{};
    std::uint32_t size{};
    std::uint16_t index{};
    Kind kind{};
    unsigned char flags{};
};

template<class UInt>
void write_le(char* data, UInt value) {
    for (std::size_t i = 0; i < sizeof(value); ++i) data[i] = static_cast<char>(value >> (8 * i));
}

template<class UInt>
UInt read_le(const char* data) {
    UInt value{};
    for (std::size_t i = 0; i < sizeof(value); ++i)
        value |= static_cast<UInt>(static_cast<unsigned char>(data[i])) << (8 * i);
    return value;
}

inline void write_header(std::span<char, headerSize> data, const Header& header) {
    write_le(data.data(), header.frame);
    write_le(data.data() + 8, header.size);
    write_le(data.data() + 12, header.index);
    data[14] = static_cast<char>(header.kind);
    data[15] = static_cast<char>(header.flags);
}

inline Header read_header(std::span<const char, headerSize> data) {
    return {read_le<std::uint64_t>(data.data()), read_le<std::uint32_t>(data.data() + 8),
            read_le<std::uint16_t>(data.data() + 12), static_cast<Kind>(data[14]),
            static_cast<unsigned char>(data[15])};
}

inline std::array<unsigned char, 12> nonce(std::span<const char, headerSize> header) {
    std::array<unsigned char, 12> result{};
    std::memcpy(result.data(), header.data(), 8);
    std::memcpy(result.data() + 8, header.data() + 12, 3);
    return result;
}

constexpr std::size_t fragment_count(std::size_t size) { return (size + fragmentSize - 1) / fragmentSize; }

inline bool valid(const Header& header, std::size_t payloadSize) {
    if (header.kind == Kind::open || header.kind == Kind::opened)
        return header.frame == 1 && payloadSize == pathProbe.size() && !header.size && !header.index && !header.flags;
    if (header.kind == Kind::recover || header.kind == Kind::checkpoint)
        return header.frame != 0 && !payloadSize && !header.size && !header.index && !header.flags;
    if (header.kind == Kind::repair)
        return header.frame != 0 && !payloadSize && !header.size && !header.flags &&
               (header.index < fragment_count(maximumFrameSize) || header.index == wholeFrameReplayIndex);
    if (!header.frame || header.size <= sizeof(TimedFrameHeader) || header.size > maximumFrameSize ||
        (header.flags & ~keyFrameFlag)) return false;
    if (header.kind == Kind::parity)
        return header.index < (fragment_count(header.size) + recoveryGroupSize - 1) / recoveryGroupSize &&
               payloadSize == fragmentSize;
    return header.kind == Kind::data && header.index < fragment_count(header.size) &&
           payloadSize == std::min(fragmentSize, header.size - header.index * fragmentSize);
}

inline bool is_key_frame(std::span<const char> payload, bool requireParameters = false) {
    bool sps = false, pps = false;
    unsigned zeros{};
    for (std::size_t i = 0; i + 1 < payload.size(); ++i) {
        const auto byte = payload[i];
        if (zeros >= 2 && byte == 1) {
            const auto unit = static_cast<unsigned char>(payload[i + 1]) & 0x1f;
            if (unit >= 1 && unit <= 5) return unit == 5 && (!requireParameters || (sps && pps));
            if (unit == 7) sps = true;
            if (unit == 8 && sps) pps = true;
        }
        zeros = byte == 0 ? zeros + 1 : 0;
    }
    return false;
}

template<class Emit>
bool emit_frame(std::uint64_t id, const TimedFrameHeader& timing, std::span<const char> payload,
                bool keyFrame, bool recovery, Emit&& emit) {
    if (!id || payload.empty() || payload.size() > maximumFrameSize - sizeof(timing)) return false;
    const auto size = static_cast<std::uint32_t>(sizeof(timing) + payload.size());
    const auto flags = static_cast<unsigned char>(keyFrame ? keyFrameFlag : 0);
    recovery = recovery || flags;
    std::array<char, fragmentSize> data;
    for (std::size_t first = 0; first < fragment_count(size); first += recoveryGroupSize) {
        std::array<char, fragmentSize> parity;
        if (recovery) parity.fill(0);
        const auto end = std::min(fragment_count(size), first + recoveryGroupSize);
        for (auto index = first; index < end; ++index) {
            const auto offset = index * fragmentSize;
            const auto count = std::min(fragmentSize, size - offset);
            auto part = std::span<const char>(data).first(count);
            if (index == 0) {
                std::memcpy(data.data(), &timing, sizeof(timing));
                std::memcpy(data.data() + sizeof(timing), payload.data(), count - sizeof(timing));
            } else {
                part = payload.subspan(offset - sizeof(timing), count);
            }
            if (recovery) for (std::size_t i = 0; i < part.size(); ++i) parity[i] ^= part[i];
            if (!emit(Header{id, size, static_cast<std::uint16_t>(index), Kind::data, flags}, part)) return false;
        }
        if (recovery && !emit(Header{id, size, static_cast<std::uint16_t>(first / recoveryGroupSize),
                                     Kind::parity, flags}, std::span<const char>(parity))) return false;
    }
    return true;
}

// Feedback has one writer. Windows sends frames on a separate thread.
// Bound each parity burst even if requests keep arriving. Key frames always
// have parity in emit_frame and selective retransmission remains available.
class RepairProtection {
    using Clock = std::chrono::steady_clock;
    static constexpr auto burst = std::chrono::milliseconds(100);
    std::atomic<Clock::time_point> until_{Clock::time_point::min()};
    Clock::time_point next_{Clock::time_point::min()};
public:
    void requested(Clock::time_point now) noexcept {
        if (now < next_) return;
        until_.store(now + burst, std::memory_order_relaxed);
        // At steady frame sizes cap optional parity at 1/5 of frames
        // (roughly 2.5% added traffic for full eight-fragment groups).
        next_ = now + 5 * burst;
    }

    [[nodiscard]] bool active(Clock::time_point now) const noexcept {
        return now < until_.load(std::memory_order_relaxed);
    }
};

class FrameAssembly {
public:
    using Clock = std::chrono::steady_clock;

    FrameAssembly(const Header& header, Clock::time_point arrived, std::vector<char> storage = {})
        : id(header.frame), keyFrame((header.flags & keyFrameFlag) != 0),
          firstArrival(arrived), expires(arrived + frame_window(header.size) + (keyFrame ? keyFrameRepairWindow : std::chrono::milliseconds{})),
          bytes(std::move(storage)), lastProgress_(arrived),
          received_(fragment_count(header.size)),
          recovery_((received_.size() + recoveryGroupSize - 1) / recoveryGroupSize) {
        // Only a complete set of authenticated or parity-recovered parts is delivered.
        bytes.resize(header.size);
    }

    void accept(const Header& header, std::span<const char> payload, Clock::time_point arrived) {
        if (header.frame != id || header.size != bytes.size() ||
            ((header.flags & keyFrameFlag) != 0) != keyFrame || !valid(header, payload.size())) return;
        if (header.kind == Kind::data) {
            if (received_[header.index]) return;
            auto part = fragment(header.index);
            std::memcpy(part.data(), payload.data(), part.size());
            received_[header.index] = true;
            ++count_;
            lastProgress_ = arrived;
            repair(header.index / recoveryGroupSize);
            observed_ = std::max(observed_, std::size_t(header.index) + 1);
        } else if (header.kind == Kind::parity) {
            const auto group = header.index;
            if (recovery_[group]) return;
            const auto first = group * recoveryGroupSize;
            const auto end = std::min(first + recoveryGroupSize, received_.size());
            auto index = first;
            while (index < end && received_[index]) ++index;
            if (index == end) return;
            recovery_[group] = std::make_unique_for_overwrite<std::array<char, fragmentSize>>();
            std::memcpy(recovery_[group]->data(), payload.data(), payload.size());
            repair(group);
            observed_ = std::max(observed_, end);
        }
        track_gap(arrived);
    }

    [[nodiscard]] bool complete() const noexcept { return count_ == received_.size(); }

    [[nodiscard]] Clock::time_point repair_due() const noexcept {
        if (complete() || !budget_ || cursor_ == received_.size()) return Clock::time_point::max();
        const auto due = std::min(gapDue_, lastProgress_ + repairDelay);
        return due <= expires - repairDelay ? due : Clock::time_point::max();
    }

    template<class Send>
    void request_missing(Clock::time_point now, Send&& send) {
        if (now < repair_due()) return;
        if (now > expires - repairDelay) {
            // A late wake cannot meet the repair deadline. Retire this alarm so
            // the viewer sleeps until expiry instead of looping on a past time.
            budget_ = 0;
            return;
        }
        // While bytes are arriving, ask only for holes that existed when the gap opened.
        const auto end = now >= lastProgress_ + repairDelay ? received_.size() : gapEnd_;
        for (; cursor_ < end && budget_; ++cursor_) {
            if (received_[cursor_]) continue;
            --budget_;
            send(Header{id, 0, static_cast<std::uint16_t>(cursor_), Kind::repair});
        }
        track_gap(now);
    }

    const std::uint64_t id;
    const bool keyFrame;
    const Clock::time_point firstArrival, expires;
    std::vector<char> bytes;

private:
    Clock::time_point lastProgress_, gapDue_{Clock::time_point::max()};
    std::size_t cursor_{}, observed_{}, gapEnd_{};
    unsigned budget_{keyFrame ? 32u : 3u};

    void track_gap(Clock::time_point now) {
        // Each index is passed at most once, either received or already requested.
        while (cursor_ < observed_ && received_[cursor_]) ++cursor_;
        if (cursor_ < gapEnd_) return;
        gapEnd_ = observed_;
        gapDue_ = cursor_ < observed_ ? now + repairDelay : Clock::time_point::max();
    }

    std::span<char> fragment(std::size_t index) {
        const auto offset = index * fragmentSize;
        return std::span(bytes).subspan(offset, std::min(fragmentSize, bytes.size() - offset));
    }

    void repair(std::size_t group) {
        auto& parity = recovery_[group];
        if (!parity) return;
        const auto first = group * recoveryGroupSize;
        const auto end = std::min(first + recoveryGroupSize, received_.size());
        auto missing = end;
        for (auto index = first; index < end; ++index) {
            if (received_[index]) continue;
            if (missing != end) return;
            missing = index;
        }
        if (missing != end) {
            for (auto index = first; index < end; ++index) {
                if (index == missing) continue;
                const auto part = fragment(index);
                for (std::size_t i = 0; i < part.size(); ++i) (*parity)[i] ^= part[i];
            }
            const auto part = fragment(missing);
            std::memcpy(part.data(), parity->data(), part.size());
            received_[missing] = true;
            ++count_;
        }
        parity.reset();
    }

    std::vector<bool> received_;
    std::vector<std::unique_ptr<std::array<char, fragmentSize>>> recovery_;
    std::size_t count_{};
};

class Receiver {
public:
    using Clock = FrameAssembly::Clock;
    using Acquire = std::function<std::vector<char>(std::size_t)>;
    explicit Receiver(Acquire acquire = {}) : acquire_(std::move(acquire)) {}

    bool accept(const Header& header, std::span<const char> payload, Clock::time_point arrived) {
        if (header.kind == Kind::checkpoint) {
            if (valid(header, payload.size()) && header.frame > std::max(delivered_, checkpoint_)) {
                checkpoint_ = header.frame;
                checkpointDue_ = arrived + repairDelay;
            }
            return false;
        }
        if (header.frame <= delivered_ ||
            (header.kind != Kind::data && header.kind != Kind::parity) ||
            !valid(header, payload.size())) return false;
        auto next = std::ranges::find_if(frames_, [&](const auto& candidate) {
            return candidate && candidate->id == header.frame;
        });
        if (next == frames_.end()) {
            if (header.frame <= expiredThrough_) return false;
            next = std::ranges::find_if(frames_, [](const auto& candidate) { return !candidate; });
            if (next == frames_.end()) {
                if (!(header.flags & keyFrameFlag)) return false;
                next = std::ranges::min_element(frames_, {}, [](const auto& candidate) { return candidate->id; });
                if (header.frame <= (*next)->id) return false;
            }
            next->emplace(header, arrived, acquire_ ? acquire_(header.size) : std::vector<char>{});
        }
        (*next)->accept(header, payload, arrived);
        return (*next)->complete();
    }

    std::optional<std::vector<char>> take(Clock::time_point now) {
        std::optional<FrameAssembly>* match{};
        for (auto& candidate : frames_) {
            if (!candidate || !candidate->complete()) continue;
            if (delivered_ && !needsRecovery_ && candidate->id == delivered_ + 1) {
                match = &candidate;
                break;
            }
            if (candidate->keyFrame && now < candidate->expires &&
                (!match || candidate->id > (*match)->id)) match = &candidate;
        }
        if (match) {
            delivered_ = (*match)->id;
            needsRecovery_ = delivered_ < expiredThrough_;
            auto bytes = std::move((*match)->bytes);
            for (auto& candidate : frames_)
                if (candidate && candidate->id <= delivered_) candidate.reset();
            return bytes;
        }
        for (auto& candidate : frames_) {
            if (!candidate || now < candidate->expires ||
                (candidate->complete() && waits_for_key_frame(candidate->id))) continue;
            needsRecovery_ = true;
            expiredThrough_ = std::max(expiredThrough_, candidate->id);
            candidate.reset();
        }
        if (checkpoint_ > delivered_ && now >= checkpointDue_ && !checkpoint_is_assembling() &&
            !can_replay_final_frame()) needsRecovery_ = true;
        return std::nullopt;
    }

    [[nodiscard]] bool needs_recovery() const noexcept { return needsRecovery_; }
    [[nodiscard]] bool needs_key_frame_request() const noexcept {
        // Let a keyframe already on the wire finish repair before requesting another encoder reset.
        return needsRecovery_ && std::ranges::none_of(frames_, [](const auto& candidate) {
            return candidate && candidate->keyFrame;
        });
    }

    [[nodiscard]] Clock::time_point next_expiration() const noexcept {
        auto due = missing_frame_due();
        for (const auto& candidate : frames_) {
            if (!candidate) continue;
            if (!candidate->complete() || !waits_for_key_frame(candidate->id))
                due = std::min(due, candidate->expires);
            if (!needsRecovery_ || candidate->keyFrame)
                due = std::min(due, candidate->repair_due());
        }
        if (!needsRecovery_ && checkpoint_ > delivered_ && !checkpoint_is_assembling())
            due = std::min(due, checkpointDue_);
        return due;
    }

    template<class Send>
    void repair(Clock::time_point now, Send&& send) {
        if (now >= missing_frame_due()) {
            replayed_ = delivered_ + 1;
            send(Header{replayed_, 0, wholeFrameReplayIndex, Kind::repair});
        } else if (can_replay_final_frame() && now >= checkpointDue_ && !checkpoint_is_assembling()) {
            replayed_ = checkpoint_;
            checkpointDue_ = now + finalFrameReplayWindow;
            send(Header{checkpoint_, 0, wholeFrameReplayIndex, Kind::repair});
        }
        for (auto& candidate : frames_) {
            if (candidate && (!needsRecovery_ || candidate->keyFrame))
                candidate->request_missing(now, send);
        }
    }

private:
    // The sender retains two delta frames. If the immediate successor arrives
    // alone, allow reordering before asking once for the missing predecessor.
    // Never extend the successor's deadline or compete with a new keyframe.
    [[nodiscard]] Clock::time_point missing_frame_due() const noexcept {
        constexpr auto never = Clock::time_point::max();
        if (!delivered_ || needsRecovery_ || replayed_ == delivered_ + 1) return never;
        auto due = never;
        for (const auto& frame : frames_) {
            if (!frame) continue;
            if (frame->keyFrame || frame->id != delivered_ + 2) return never;
            due = frame->firstArrival + repairDelay;
        }
        return due;
    }

    [[nodiscard]] bool can_replay_final_frame() const noexcept {
        return !needsRecovery_ && delivered_ && checkpoint_ == delivered_ + 1 && replayed_ != checkpoint_;
    }

    [[nodiscard]] bool checkpoint_is_assembling() const noexcept {
        return std::ranges::any_of(frames_, [&](const auto& candidate) {
            return candidate && candidate->id >= checkpoint_ && (!needsRecovery_ || candidate->keyFrame);
        });
    }

    [[nodiscard]] bool waits_for_key_frame(std::uint64_t frame) const noexcept {
        return std::ranges::any_of(frames_, [&](const auto& candidate) {
            return candidate && candidate->keyFrame && candidate->id < frame;
        });
    }

    Acquire acquire_;
    std::array<std::optional<FrameAssembly>, 4> frames_;
    std::uint64_t delivered_{};
    std::uint64_t expiredThrough_{};
    std::uint64_t checkpoint_{};
    std::uint64_t replayed_{};
    Clock::time_point checkpointDue_{};
    bool needsRecovery_{};
};

class FrameCheckpoint {
public:
    template<class Codec, class Send>
    void send(std::uint64_t frame, Codec& codec, Send&& transmit) {
        if (!frame) return;
        if (frame != frame_) {
            size_ = codec.protect(packet_, {frame, 0, 0, Kind::checkpoint}, {});
            frame_ = frame;
        }
        if (size_) transmit(std::span(packet_).first(size_));
    }

private:
    // Retransmit the authenticated bytes without another encryption with the same nonce.
    std::array<char, datagramSize> packet_{};
    std::size_t size_{};
    std::uint64_t frame_{};
};

inline constexpr std::size_t keySize = 32;
inline constexpr std::size_t offerSize = sizeof(std::uint16_t) + keySize;
using Key = std::array<unsigned char, keySize>;
using Offer = std::array<char, offerSize>;

class PacketCache {
public:
    using Clock = std::chrono::steady_clock;

    void begin(std::uint64_t frame, std::size_t size) {
        const auto storage = fragment_count(size) * datagramSize;
        if (capacity_ < storage) {
            buffer_ = std::make_unique_for_overwrite<char[]>(storage);
            capacity_ = storage;
        }
        frame_ = frame;
        frameSize_ = size;
        sent_.store(0, std::memory_order_relaxed);
        replayed_ = false;
        started_ = Clock::now();
        repaired_.assign(fragment_count(size), false);
    }

    std::span<char, datagramSize> write(std::size_t index) {
        return std::span<char, datagramSize>(buffer_.get() + index * datagramSize, datagramSize);
    }

    void sent(std::size_t index) noexcept { sent_.store(index + 1, std::memory_order_release); }

    [[nodiscard]] bool current() const noexcept { return Clock::now() - started_ < frame_window(frameSize_); }

    std::span<const char> read(std::uint64_t frame, std::size_t index) {
        if (frame != frame_ || index >= sent_.load(std::memory_order_acquire) || repaired_[index] ||
            Clock::now() - started_ >= frame_window(frameSize_) + keyFrameRepairWindow) return {};
        repaired_[index] = true;
        return packet(index);
    }

    template<class Send>
    bool handle_replay(std::uint64_t frame, bool& recovery, Send&& send) {
        const auto sent = sent_.load(std::memory_order_acquire);
        if (frame != frame_ || replayed_ ||
            sent != fragment_count(frameSize_) || Clock::now() - started_ >= std::chrono::milliseconds(400))
            return false;
        // Consume the request once, even when replay would exceed the
        // traffic budget. The receiver already signalled a missing frame.
        replayed_ = true;
        if (frameSize_ > maximumWholeFrameReplay) {
            recovery = true;
            return true;
        }
        for (std::size_t index = 0; index < sent; ++index) {
            if (!send(packet(index))) {
                recovery = true;
                break;
            }
        }
        return true;
    }

private:
    [[nodiscard]] std::span<const char> packet(std::size_t index) const noexcept {
        const auto size = std::min(fragmentSize, frameSize_ - index * fragmentSize);
        return {buffer_.get() + index * datagramSize, headerSize + size + authenticationSize};
    }

    std::unique_ptr<char[]> buffer_;
    std::vector<bool> repaired_;
    std::size_t capacity_{}, frameSize_{};
    // A feedback thread may read the immutable prefix while the sender fills the rest.
    std::atomic_size_t sent_{};
    std::uint64_t frame_{};
    bool replayed_{};
    Clock::time_point started_{};
};

inline Offer make_offer(std::uint16_t datagramPort, const Key& key) {
    Offer data{};
    write_le(data.data(), datagramPort);
    if (datagramPort) std::memcpy(data.data() + sizeof(datagramPort), key.data(), key.size());
    return data;
}

template<class Cipher>
class PacketCodec {
public:
    explicit PacketCodec(const Key& key) : cipher_(key) {}
    [[nodiscard]] bool ready() const noexcept { return cipher_.ready(); }

    std::size_t protect(std::span<char, datagramSize> output, const Header& header, std::span<const char> payload) {
        if (!valid(header, payload.size())) return 0;
        const auto prefix = output.template first<headerSize>();
        write_header(prefix, header);
        const auto iv = nonce(prefix);
        auto ciphertext = output.subspan(headerSize, payload.size());
        auto tag = output.subspan(headerSize + payload.size()).template first<authenticationSize>();
        return cipher_.protect(iv, prefix, payload, ciphertext, tag)
            ? headerSize + payload.size() + authenticationSize : 0;
    }

    std::optional<Header> unprotect(std::span<const char> input, std::span<char, fragmentSize> output) {
        if (input.size() < headerSize + authenticationSize || input.size() > datagramSize) return std::nullopt;
        const auto prefix = input.template first<headerSize>();
        const auto header = read_header(prefix);
        const auto payload = input.subspan(headerSize, input.size() - headerSize - authenticationSize);
        if (!valid(header, payload.size())) return std::nullopt;
        const auto iv = nonce(prefix);
        if (!cipher_.unprotect(iv, prefix, payload, input.template last<authenticationSize>(),
                               output.first(payload.size()))) return std::nullopt;
        return header;
    }

private:
    Cipher cipher_;
};

// A lost path probe would divert the entire session to TCP. Send the same
// authenticated bytes twice at setup only, without waiting for a timeout.
template<class Lane, class Codec>
bool send_path_probe(Lane& state, Codec& codec, Kind kind) {
    std::array<char, datagramSize> packet;
    if (codec.protect(packet, Header{1, 0, 0, kind}, pathProbe) != packet.size()) return false;
    const bool first = state.send_packet(packet);
    return state.send_packet(packet) || first;
}

template<class Lane, class Codec>
bool send_cached_frame(Lane& state, Codec& codec, PacketCache& cache, std::uint64_t id,
                       const TimedFrameHeader& timing, std::span<const char> payload,
                       bool keyFrame, bool recovery) {
    // Adjacent cache slots already contain independent authenticated datagrams.
    // Only data-only frames can cross a parity boundary. Never wait for another frame.
    const auto batchSize = keyFrame || recovery ? recoveryGroupSize : dataBatchSize;
    std::size_t first{};
    return emit_frame(id, timing, payload, keyFrame, recovery,
        [&](const auto& header, auto bytes) {
            if (header.kind != Kind::data) return state.emit(header, bytes);
            if (header.index % recoveryGroupSize == 0 && !cache.current()) return false;
            const auto packet = cache.write(header.index);
            const auto count = codec.protect(packet, header, bytes);
            if (!count) return false;
            const auto next = std::size_t(header.index) + 1;
            if (next - first < std::min(batchSize, state.batchLimit) && next < fragment_count(header.size))
                return true;
            while (first < next) {
                const auto end = std::min(next, first + state.batchLimit);
                const auto length = (end - first - 1) * datagramSize + (end == next ? count : datagramSize);
                if (state.send_packet({cache.write(first).data(), length})) {
                    first = end;
                    continue;
                }
                // UDP failure is atomic. Retry the same sealed bytes, keeping
                // smaller batches available when a route rejects a large one.
                // Queue pressure is transient. Never permanently disable segmentation
                // or flood the same full queue with individual retry attempts.
                if (end == first + 1 || !state.batch_rejected()) return false;
                state.batchLimit = end - first > recoveryGroupSize ? recoveryGroupSize : 1;
            }
            cache.sent(header.index);
            return true;
        });
}

} // namespace fw3::transfer::remote::video_datagram
