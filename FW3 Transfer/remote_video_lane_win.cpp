#include "remote_video_lane_win.hpp"
#include "wait_stop.hpp"

#include <bcrypt.h>
#include <ws2tcpip.h>
#include <atomic>
#include <utility>

namespace fw3::transfer::remote {
namespace {
namespace wire = video_datagram;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

struct Address {
    sockaddr_storage value{};
    int size{sizeof(value)};

    sockaddr* data() noexcept { return reinterpret_cast<sockaddr*>(&value); }
    const sockaddr* data() const noexcept { return reinterpret_cast<const sockaddr*>(&value); }

    void map_ipv4() noexcept {
        const auto* v6 = reinterpret_cast<const sockaddr_in6*>(&value);
        if (value.ss_family != AF_INET6 || !IN6_IS_ADDR_V4MAPPED(&v6->sin6_addr)) return;
        sockaddr_in v4{};
        v4.sin_family = AF_INET;
        v4.sin_port = v6->sin6_port;
        std::memcpy(&v4.sin_addr, v6->sin6_addr.u.Byte + 12, sizeof(v4.sin_addr));
        std::memcpy(&value, &v4, sizeof(v4));
        size = sizeof(v4);
    }

    std::uint16_t& port() noexcept {
        return value.ss_family == AF_INET ? reinterpret_cast<sockaddr_in*>(&value)->sin_port
                                         : reinterpret_cast<sockaddr_in6*>(&value)->sin6_port;
    }
};

class Cipher {
public:
    explicit Cipher(const wire::Key& key) {
        if (BCryptOpenAlgorithmProvider(&algorithm_, BCRYPT_AES_ALGORITHM, nullptr, 0) < 0) return;
        if (BCryptSetProperty(algorithm_, BCRYPT_CHAINING_MODE,
                              reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                              sizeof(BCRYPT_CHAIN_MODE_GCM), 0) < 0) return;
        BCryptGenerateSymmetricKey(algorithm_, &key_, nullptr, 0,
                                   const_cast<PUCHAR>(key.data()), static_cast<ULONG>(key.size()), 0);
    }

    ~Cipher() {
        if (key_) BCryptDestroyKey(key_);
        if (algorithm_) BCryptCloseAlgorithmProvider(algorithm_, 0);
    }

    [[nodiscard]] bool ready() const noexcept { return key_ != nullptr; }

    bool protect(std::span<const unsigned char> iv, std::span<const char> header, std::span<const char> plain,
                 std::span<char> output, std::span<char> tag) {
        return transform(BCryptEncrypt, iv, header, plain, output, tag);
    }

    bool unprotect(std::span<const unsigned char> iv, std::span<const char> header, std::span<const char> ciphertext,
                   std::span<const char> tag, std::span<char> output) {
        return transform(BCryptDecrypt, iv, header, ciphertext, output, tag);
    }

private:
    template<class Function>
    bool transform(Function operation, std::span<const unsigned char> iv, std::span<const char> header,
                   std::span<const char> input, std::span<char> output, std::span<const char> tag) {
        if (!key_) return false;
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO auth;
        BCRYPT_INIT_AUTH_MODE_INFO(auth);
        auth.pbNonce = const_cast<PUCHAR>(iv.data());
        auth.cbNonce = static_cast<ULONG>(iv.size());
        auth.pbAuthData = reinterpret_cast<PUCHAR>(const_cast<char*>(header.data()));
        auth.cbAuthData = static_cast<ULONG>(header.size());
        auth.pbTag = reinterpret_cast<PUCHAR>(const_cast<char*>(tag.data()));
        auth.cbTag = static_cast<ULONG>(tag.size());
        ULONG written{};
        const auto* source = input.empty() ? nullptr : reinterpret_cast<const unsigned char*>(input.data());
        auto* destination = output.empty() ? nullptr : reinterpret_cast<PUCHAR>(output.data());
        return operation(key_, const_cast<PUCHAR>(source), static_cast<ULONG>(input.size()), &auth,
                         nullptr, 0, destination, static_cast<ULONG>(output.size()), &written, 0) >= 0 &&
               written == output.size();
    }

    BCRYPT_ALG_HANDLE algorithm_{};
    BCRYPT_KEY_HANDLE key_{};
};
} // namespace

struct VideoLane::State {
    explicit State(const wire::Key& key) : transmitter(key), receiver(key) {}
    ~State() {
        if (socket != INVALID_SOCKET) closesocket(socket);
        if (readable != WSA_INVALID_EVENT) WSACloseEvent(readable);
    }

    bool emit(const wire::Header& header, std::span<const char> payload = {}) {
        std::array<char, wire::datagramSize> packet;
        const auto count = transmitter.protect(packet, header, payload);
        return count && send_packet(std::span(packet).first(count));
    }

    bool send_packet(std::span<const char> packet) {
        return ::send(socket, packet.data(), static_cast<int>(packet.size()), 0) == static_cast<int>(packet.size());
    }
    template<class Consume>
    bool drain(Consume&& consume) {
        WSANETWORKEVENTS events{};
        if (WSAEnumNetworkEvents(socket, readable, &events) != 0) return false;
        std::array<char, wire::datagramSize> packet;
        std::array<char, wire::fragmentSize> data;
        for (;;) {
            Address source;
            const auto count = recvfrom(socket, packet.data(), static_cast<int>(packet.size()), 0,
                                        source.data(), &source.size);
            if (count == SOCKET_ERROR) {
                const auto error = WSAGetLastError();
                if (error == WSAEMSGSIZE || error == WSAECONNRESET) continue;
                return error == WSAEWOULDBLOCK;
            }
            const auto header = receiver.unprotect(std::span(packet).first(count), data);
            if (header && !consume(*header, std::span(data).first(count - wire::headerSize - wire::authenticationSize),
                                   source)) return false;
        }
    }

    SOCKET socket{INVALID_SOCKET};
    WSAEVENT readable{WSA_INVALID_EVENT};
    wire::PacketCodec<Cipher> transmitter, receiver;
    std::uint64_t frame{}, recoverySequence{};
    wire::FrameCheckpoint checkpoint;
    std::atomic_bool localLoss{};
    std::atomic<Clock::time_point> protectUntil{};
    std::array<std::atomic<std::shared_ptr<wire::PacketCache>>, 2> cache;
    std::atomic<std::shared_ptr<wire::PacketCache>> keyCache;
};

VideoLane::VideoLane(std::unique_ptr<State> state) : state_(std::move(state)) {}
VideoLane::~VideoLane() = default;

std::unique_ptr<VideoLane> VideoLane::bind_to(SOCKET control, const wire::Key& key, bool host) {
    Address local;
    if (getsockname(control, local.data(), &local.size) != 0) return {};
    local.map_ipv4();
    if (local.value.ss_family != AF_INET && local.value.ss_family != AF_INET6) return {};
    if (!host) local.port() = 0;
    auto state = std::make_unique<State>(key);
    if (!state->transmitter.ready() || !state->receiver.ready()) return {};
    state->socket = socket(local.value.ss_family, SOCK_DGRAM, IPPROTO_UDP);
    if (state->socket == INVALID_SOCKET || bind(state->socket, local.data(), local.size) != 0) return {};
    const int bytes = 1024 * 1024;
    setsockopt(state->socket, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&bytes), sizeof(bytes));
    if (host) setsockopt(state->socket, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&bytes), sizeof(bytes));
    state->readable = WSACreateEvent();
    if (state->readable == WSA_INVALID_EVENT || WSAEventSelect(state->socket, state->readable, FD_READ) != 0) return {};
    return std::unique_ptr<VideoLane>(new VideoLane(std::move(state)));
}

std::uint16_t VideoLane::port() const noexcept {
    Address local;
    return getsockname(state_->socket, local.data(), &local.size) == 0 ? ntohs(local.port()) : 0;
}

void* VideoLane::feedback_event() const noexcept { return state_->readable; }

bool VideoLane::announce(SOCKET control, std::uint16_t hostPort) {
    Address target;
    if (!hostPort || getpeername(control, target.data(), &target.size) != 0) return false;
    target.map_ipv4();
    target.port() = htons(hostPort);
    return ::connect(state_->socket, target.data(), target.size) == 0 &&
           state_->emit(wire::Header{1, 0, 0, wire::Kind::open}, wire::pathProbe);
}

bool VideoLane::accept() {
    const auto limit = Clock::now() + 350ms;
    while (Clock::now() < limit) {
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(limit - Clock::now());
        if (WaitForSingleObject(state_->readable, static_cast<DWORD>(std::max(0ms, remaining).count())) != WAIT_OBJECT_0)
            return false;
        bool accepted{};
        state_->drain([&](const wire::Header& header, auto, const Address& address) {
            if (header.kind != wire::Kind::open) return true;
            accepted = ::connect(state_->socket, address.data(), address.size) == 0;
            return false;
        });
        if (accepted) return state_->emit(wire::Header{1, 0, 0, wire::Kind::opened}, wire::pathProbe);
    }
    return false;
}

bool VideoLane::confirm() {
    const auto limit = Clock::now() + 350ms;
    while (Clock::now() < limit) {
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(limit - Clock::now());
        if (WaitForSingleObject(state_->readable, static_cast<DWORD>(std::max(0ms, remaining).count())) != WAIT_OBJECT_0)
            return false;
        bool confirmed{};
        state_->drain([&](const wire::Header& header, auto, const Address&) {
            confirmed = header.kind == wire::Kind::opened;
            return !confirmed;
        });
        if (confirmed) return true;
    }
    return false;
}

bool VideoLane::send(std::span<const char> payload, const TimedFrameHeader& timing) {
    auto& state = *state_;
    const auto id = ++state.frame;
    const bool keyFrame = wire::is_key_frame(payload);
    auto& slot = keyFrame ? state.keyCache : state.cache[id % state.cache.size()];
    auto cache = slot.exchange({});
    if (!cache || cache.use_count() != 1) cache = std::make_shared<wire::PacketCache>();
    cache->begin(id, sizeof(timing) + payload.size());
    const auto sent = wire::emit_frame(id, timing, payload, keyFrame, Clock::now() < state.protectUntil.load(),
        [&](const auto& header, auto bytes) {
            if (header.kind != wire::Kind::data) return state.emit(header, bytes);
            if (header.index % wire::recoveryGroupSize == 0 && !cache->current()) return false;
            const auto packet = cache->write(header.index);
            const auto count = state.transmitter.protect(packet, header, bytes);
            if (!count || !state.send_packet(packet.first(count))) return false;
            cache->sent(header.index);
            return true;
        });
    slot.store(std::move(cache));
    if (!sent) state.localLoss.store(true);
    return sent;
}

void VideoLane::checkpoint() {
    state_->checkpoint.send(state_->frame, state_->transmitter,
        [&](auto packet) { state_->send_packet(packet); });
}

bool VideoLane::needs_key_frame() {
    bool recovery = state_->localLoss.exchange(false);
    if (WaitForSingleObject(state_->readable, 0) != WAIT_OBJECT_0) return recovery;
    state_->drain([&](const wire::Header& header, auto, const auto&) {
        if (header.kind == wire::Kind::repair) {
            const auto tryRepair = [&](const auto& slot) {
                const auto cache = slot.load();
                if (!cache) return false;
                if (header.index == wire::finalFrameReplayIndex)
                    return cache->replay_final_frame(header.frame, [&](auto packet) {
                        return state_->send_packet(packet);
                    });
                const auto packet = cache->read(header.frame, header.index);
                return !packet.empty() && state_->send_packet(packet);
            };
            if (tryRepair(state_->cache[header.frame % state_->cache.size()]) || tryRepair(state_->keyCache))
                state_->protectUntil.store(Clock::now() + 3s);
        } else if (header.kind == wire::Kind::recover && header.frame > state_->recoverySequence) {
            state_->recoverySequence = header.frame;
            state_->protectUntil.store(Clock::now() + 3s);
            recovery = true;
        }
        return true;
    });
    return recovery;
}

void VideoLane::receive(std::stop_token stop, const std::function<bool(std::vector<char>&&)>& deliver) {
    const StopEvent cancelled(stop);
    if (!cancelled) return;
    wire::Receiver frames;
    auto nextRecovery = Clock::time_point{};
    std::uint64_t request{};
    const HANDLE handles[]{cancelled.get(), state_->readable};
    while (!stop.stop_requested()) {
        auto due = frames.next_expiration();
        if (frames.needs_key_frame_request()) due = std::min(due, nextRecovery);
        const auto wait = due == Clock::time_point::max() ? INFINITE :
            static_cast<DWORD>(std::max(0ms, std::chrono::ceil<std::chrono::milliseconds>(due - Clock::now())).count());
        const auto ready = WaitForMultipleObjects(2, handles, FALSE, wait);
        if (ready == WAIT_OBJECT_0 || ready == WAIT_FAILED) return;
        if (ready == WAIT_OBJECT_0 + 1 && !state_->drain([&](const auto& header, auto payload, const auto&) {
                if (stop.stop_requested()) return false;
                const auto now = Clock::now();
                frames.accept(header, payload, now);
                while (auto frame = frames.take(now)) {
                    if (!deliver(std::move(*frame))) return false;
                }
                return true;
            })) return;
        const auto now = Clock::now();
        while (auto frame = frames.take(now)) {
            if (!deliver(std::move(*frame))) return;
        }
        frames.repair(now, [&](const auto& header) { state_->emit(header); });
        if (frames.needs_key_frame_request() && now >= nextRecovery) {
            state_->emit(wire::Header{++request, 0, 0, wire::Kind::recover});
            nextRecovery = now + 100ms;
        }
    }
}

} // namespace fw3::transfer::remote
