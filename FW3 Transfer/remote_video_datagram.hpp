#pragma once

#include "remote_frame_timing.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace fw3::transfer::remote::video_datagram {

inline constexpr std::size_t headerSize = 16;
inline constexpr std::size_t authenticationSize = 16;
inline constexpr std::size_t fragmentSize = 1152;
inline constexpr std::size_t datagramSize = headerSize + fragmentSize + authenticationSize;
inline constexpr std::size_t recoveryGroupSize = 8;
inline constexpr std::size_t maximumFrameSize = 8 * 1024 * 1024 + sizeof(TimedFrameHeader);
inline constexpr unsigned char keyFrameFlag = 1;

enum class Kind : unsigned char { data, parity, open, opened, recover, repair, checkpoint };
inline constexpr std::array<char, fragmentSize> pathProbe{};
inline constexpr auto repairDelay = std::chrono::milliseconds(7);
inline constexpr auto frameDeadline = std::chrono::milliseconds(25);
inline constexpr auto keyFrameRepairWindow = std::chrono::milliseconds(75);
inline constexpr auto finalFrameReplayWindow = std::chrono::milliseconds(60);
inline constexpr std::uint16_t finalFrameReplayIndex = 0xffff;
inline constexpr std::size_t maximumFinalFrameReplay = 128 * 1024;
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
               (header.index < fragment_count(maximumFrameSize) || header.index == finalFrameReplayIndex);
    if (!header.frame || header.size <= sizeof(TimedFrameHeader) || header.size > maximumFrameSize ||
        (header.flags & ~keyFrameFlag)) return false;
    if (header.kind == Kind::parity)
        return header.index < (fragment_count(header.size) + recoveryGroupSize - 1) / recoveryGroupSize &&
               payloadSize == fragmentSize;
    return header.kind == Kind::data && header.index < fragment_count(header.size) &&
           payloadSize == std::min(fragmentSize, header.size - header.index * fragmentSize);
}

inline bool is_key_frame(std::span<const char> payload) {
    unsigned zeros{};
    for (std::size_t i = 0; i + 1 < payload.size(); ++i) {
        const auto byte = payload[i];
        if (zeros >= 2 && byte == 1) {
            const auto unit = static_cast<unsigned char>(payload[i + 1]) & 0x1f;
            if (unit >= 1 && unit <= 5) return unit == 5;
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
        std::array<char, fragmentSize> parity{};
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

class FrameAssembly {
public:
    using Clock = std::chrono::steady_clock;

    FrameAssembly(const Header& header, Clock::time_point arrived)
        : id(header.frame), keyFrame((header.flags & keyFrameFlag) != 0),
          expires(arrived + frame_window(header.size) + (keyFrame ? keyFrameRepairWindow : std::chrono::milliseconds{})),
          lastProgress(arrived), bytes(header.size),
          received_(fragment_count(header.size)),
          recovery_((received_.size() + recoveryGroupSize - 1) / recoveryGroupSize) {}

    void accept(const Header& header, std::span<const char> payload, Clock::time_point arrived) {
        if (header.frame != id || header.size != bytes.size() ||
            ((header.flags & keyFrameFlag) != 0) != keyFrame || !valid(header, payload.size())) return;
        if (header.kind == Kind::data) {
            if (received_[header.index]) return;
            auto part = fragment(header.index);
            std::memcpy(part.data(), payload.data(), part.size());
            received_[header.index] = true;
            ++count_;
            lastProgress = arrived;
            repair(header.index / recoveryGroupSize);
        } else if (header.kind == Kind::parity) {
            const auto group = header.index;
            if (!recovery_[group]) recovery_[group] = std::make_unique<std::array<char, fragmentSize>>();
            std::memcpy(recovery_[group]->data(), payload.data(), payload.size());
            repair(group);
        }
    }

    [[nodiscard]] bool complete() const noexcept { return count_ == received_.size(); }

    template<class Send>
    void request_missing(Send&& send) {
        repairRequested = true;
        unsigned missing{};
        const auto limit = keyFrame ? 32u : 3u;
        for (std::size_t index = 0; index < received_.size() && missing < limit; ++index) {
            if (received_[index]) continue;
            send(Header{id, 0, static_cast<std::uint16_t>(index), Kind::repair});
            ++missing;
        }
    }

    const std::uint64_t id;
    const bool keyFrame;
    const Clock::time_point expires;
    Clock::time_point lastProgress;
    std::vector<char> bytes;
    bool repairRequested{};

private:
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

    void accept(const Header& header, std::span<const char> payload, Clock::time_point arrived) {
        if (header.kind == Kind::checkpoint) {
            if (valid(header, payload.size()) && header.frame > std::max(delivered_, checkpoint_)) {
                checkpoint_ = header.frame;
                checkpointDue_ = arrived + repairDelay;
            }
            return;
        }
        if (header.frame <= delivered_ ||
            (header.kind != Kind::data && header.kind != Kind::parity) ||
            !valid(header, payload.size())) return;
        auto next = std::ranges::find_if(frames_, [&](const auto& candidate) {
            return candidate && candidate->id == header.frame;
        });
        if (next == frames_.end()) {
            if (header.frame <= expiredThrough_) return;
            next = std::ranges::find_if(frames_, [](const auto& candidate) { return !candidate; });
            if (next == frames_.end()) {
                if (!(header.flags & keyFrameFlag)) return;
                next = std::ranges::min_element(frames_, {}, [](const auto& candidate) { return candidate->id; });
                if (header.frame <= (*next)->id) return;
            }
            next->emplace(header, arrived);
        }
        (*next)->accept(header, payload, arrived);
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
        auto due = Clock::time_point::max();
        for (const auto& candidate : frames_) {
            if (!candidate) continue;
            if (!candidate->complete() || !waits_for_key_frame(candidate->id))
                due = std::min(due, candidate->expires);
            if (!candidate->repairRequested && !candidate->complete() && (!needsRecovery_ || candidate->keyFrame))
                due = std::min(due, candidate->lastProgress + repairDelay);
        }
        if (!needsRecovery_ && checkpoint_ > delivered_ && !checkpoint_is_assembling())
            due = std::min(due, checkpointDue_);
        return due;
    }

    template<class Send>
    void repair(Clock::time_point now, Send&& send) {
        if (can_replay_final_frame() && now >= checkpointDue_ && !checkpoint_is_assembling()) {
            replayed_ = checkpoint_;
            checkpointDue_ = now + finalFrameReplayWindow;
            send(Header{checkpoint_, 0, finalFrameReplayIndex, Kind::repair});
        }
        for (auto& candidate : frames_) {
            if (!candidate || candidate->repairRequested || candidate->complete() ||
                (delivered_ && needsRecovery_ && !candidate->keyFrame)) continue;
            if (now - candidate->lastProgress >= repairDelay && now + repairDelay <= candidate->expires)
                candidate->request_missing(send);
            else if (now + repairDelay > candidate->expires)
                candidate->repairRequested = true;
        }
    }

private:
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
        sent_ = 0;
        replayed_ = false;
        started_ = Clock::now();
        repaired_.assign(fragment_count(size), false);
    }

    std::span<char, datagramSize> write(std::size_t index) {
        return std::span<char, datagramSize>(buffer_.get() + index * datagramSize, datagramSize);
    }

    void sent(std::size_t index) noexcept { sent_ = index + 1; }

    [[nodiscard]] bool current() const noexcept { return Clock::now() - started_ < frame_window(frameSize_); }

    std::span<const char> read(std::uint64_t frame, std::size_t index) {
        if (frame != frame_ || index >= sent_ || repaired_[index] ||
            Clock::now() - started_ >= frame_window(frameSize_) + keyFrameRepairWindow) return {};
        repaired_[index] = true;
        return packet(index);
    }

    template<class Send>
    bool replay_final_frame(std::uint64_t frame, Send&& send) {
        if (frame != frame_ || replayed_ || frameSize_ > maximumFinalFrameReplay ||
            sent_ != fragment_count(frameSize_) || Clock::now() - started_ >= std::chrono::milliseconds(400))
            return false;
        replayed_ = true;
        for (std::size_t index = 0; index < sent_; ++index)
            if (!send(packet(index))) return false;
        return true;
    }

private:
    [[nodiscard]] std::span<const char> packet(std::size_t index) const noexcept {
        const auto size = std::min(fragmentSize, frameSize_ - index * fragmentSize);
        return {buffer_.get() + index * datagramSize, headerSize + size + authenticationSize};
    }

    std::unique_ptr<char[]> buffer_;
    std::vector<bool> repaired_;
    std::size_t capacity_{}, frameSize_{}, sent_{};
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

} // namespace fw3::transfer::remote::video_datagram
